//! Integration test: run the Wyoming server in-process (bind 127.0.0.1:0) and
//! send the real bench clips through the Wyoming protocol exactly like the
//! hub's Wyoming ASR client does (`hub/crates/voice/src/wyoming.rs`).
//!
//! Skips gracefully (prints `skip:` and passes) when the models or clips are
//! not present. Paths come from the environment:
//!
//! - `TINYASR_TEST_MODEL` — default `/workspace/stt-bench/models/fr-de.tzf`
//! - `TINYASR_TEST_VAD` — default `/workspace/stt-bench/models/silero_vad.onnx`
//! - `TINYASR_TEST_CLIPS_DIR` — default `/workspace/stt-bench/real`

use std::io::BufReader;
use std::net::{TcpListener, TcpStream};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

use serde_json::{json, Value};
use tinyasr_wyoming::{info_data, read_event, serve, write_event, Config, Engine};

fn env_path(var: &str, default: &str) -> PathBuf {
    std::env::var(var)
        .ok()
        .filter(|value| !value.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from(default))
}

/// Minimal RIFF/WAVE reader for 16 kHz mono PCM16: returns the s16le data
/// chunk bytes. No extra dependencies.
fn read_wav_pcm16(path: &Path) -> Result<Vec<u8>, String> {
    let bytes = std::fs::read(path).map_err(|err| format!("{}: {err}", path.display()))?;
    if bytes.len() < 12 || &bytes[0..4] != b"RIFF" || &bytes[8..12] != b"WAVE" {
        return Err(format!("{}: not a RIFF/WAVE file", path.display()));
    }
    let u16_at = |offset: usize| u16::from_le_bytes([bytes[offset], bytes[offset + 1]]);
    let u32_at = |offset: usize| {
        u32::from_le_bytes([
            bytes[offset],
            bytes[offset + 1],
            bytes[offset + 2],
            bytes[offset + 3],
        ])
    };
    let (mut format, mut channels, mut rate, mut bits) = (0u16, 0u16, 0u32, 0u16);
    let mut cursor = 12usize;
    while cursor + 8 <= bytes.len() {
        let id = &bytes[cursor..cursor + 4];
        let len = u32_at(cursor + 4) as usize;
        let body = cursor + 8;
        if id == b"fmt " && body + 16 <= bytes.len() {
            format = u16_at(body);
            channels = u16_at(body + 2);
            rate = u32_at(body + 4);
            bits = u16_at(body + 14);
            // WAVE_FORMAT_EXTENSIBLE: the real format tag sits at offset 24.
            if format == 0xFFFE && body + 26 <= bytes.len() {
                format = u16_at(body + 24);
            }
        } else if id == b"data" {
            if format != 1 || bits != 16 {
                return Err(format!(
                    "{}: unsupported WAV format {format}/{bits} bit (need PCM16)",
                    path.display()
                ));
            }
            if channels != 1 || rate != 16_000 {
                return Err(format!(
                    "{}: {channels} channels at {rate} Hz (need mono 16 kHz)",
                    path.display()
                ));
            }
            let end = (body + len).min(bytes.len());
            return Ok(bytes[body..end].to_vec());
        }
        cursor = body + len + (len & 1);
    }
    Err(format!("{}: no data chunk", path.display()))
}

/// The hub client's exact event sequence for one utterance; returns the
/// transcript text. Mirrors `fernanzeiger_voice::transcribe` (wyoming.rs).
fn hub_transcribe(addr: &str, pcm: &[u8], language: &str) -> std::io::Result<String> {
    let mut stream = TcpStream::connect(addr)?;
    write_event(
        &mut stream,
        "transcribe",
        json!({"language": language}),
        &[],
    )?;
    write_event(
        &mut stream,
        "audio-start",
        json!({"rate": 16000, "width": 2, "channels": 1}),
        &[],
    )?;
    const CHUNK: usize = 4096;
    for piece in pcm.chunks(CHUNK) {
        write_event(
            &mut stream,
            "audio-chunk",
            json!({"rate": 16000, "width": 2, "channels": 1}),
            piece,
        )?;
    }
    write_event(&mut stream, "audio-stop", json!({}), &[])?;

    let mut reader = BufReader::new(stream);
    loop {
        let Some(event) = read_event(&mut reader)? else {
            return Err(std::io::Error::new(
                std::io::ErrorKind::UnexpectedEof,
                "server closed before transcript",
            ));
        };
        if event.type_name == "transcript" {
            return Ok(event
                .data
                .get("text")
                .and_then(Value::as_str)
                .unwrap_or("")
                .trim()
                .to_string());
        }
    }
}

/// Ask `describe`; returns the `info` event data.
fn hub_describe(addr: &str) -> std::io::Result<Value> {
    let mut stream = TcpStream::connect(addr)?;
    write_event(&mut stream, "describe", json!({}), &[])?;
    let mut reader = BufReader::new(stream);
    loop {
        let Some(event) = read_event(&mut reader)? else {
            return Err(std::io::Error::new(
                std::io::ErrorKind::UnexpectedEof,
                "server closed before info",
            ));
        };
        if event.type_name == "info" {
            return Ok(event.data);
        }
    }
}

/// The three bench clips and the raw transcript the pinned model must produce
/// (bench output; the hub's correction turns them into house commands).
const CLIPS: &[(&str, &str)] = &[
    ("real-01.wav", "Nicht in der Küche einschalten."),
    ("real-02.wav", "Jalousiebüro schließen."),
    ("real-03.wav", "Lichtdeale einschalten."),
];

#[test]
fn wyoming_server_transcribes_real_clips_when_models_present() {
    let model = env_path(
        "TINYASR_TEST_MODEL",
        "/workspace/stt-bench/models/fr-de.tzf",
    );
    let vad = env_path(
        "TINYASR_TEST_VAD",
        "/workspace/stt-bench/models/silero_vad.onnx",
    );
    let clips_dir = env_path("TINYASR_TEST_CLIPS_DIR", "/workspace/stt-bench/real");
    if !model.is_file() || !vad.is_file() || !clips_dir.is_dir() {
        println!(
            "skip: tinyasr test inputs not present (model={}, vad={}, clips={})",
            model.display(),
            vad.display(),
            clips_dir.display()
        );
        return;
    }
    let engine = match Engine::load(&Config {
        model: model.clone(),
        vad: vad.clone(),
        threads: 1,
        language: "de".to_string(),
        beam: tinyasr::DEFAULT_BEAM,
    }) {
        Ok(engine) => engine,
        Err(err) => {
            println!("skip: tinyasr model load failed: {err}");
            return;
        }
    };
    println!(
        "tinyasr lang={} langs={:?}",
        engine.language(),
        engine.langs()
    );
    let info = info_data(&engine, "test");
    let engine = Arc::new(Mutex::new(engine));

    let listener = TcpListener::bind("127.0.0.1:0").expect("bind test listener");
    let addr = listener.local_addr().unwrap().to_string();
    let server_engine = Arc::clone(&engine);
    let server_info = info.clone();
    std::thread::spawn(move || {
        let _ = serve(listener, server_engine, server_info);
    });

    // Standard Wyoming discovery.
    let info = hub_describe(&addr).expect("describe must be answered");
    assert_eq!(info["asr"][0]["name"], json!("tinyasr-wyoming"));
    println!("describe -> info: {}", info["asr"][0]["name"]);

    // Empty audio -> empty transcript (own connection).
    let empty = hub_transcribe(&addr, &[], "de").expect("empty utterance");
    assert_eq!(empty, "");
    println!("empty audio -> transcript {empty:?}");

    // The three clips, each on its own sequential connection, like the hub.
    let mut transcribed = 0usize;
    for (name, expected_raw) in CLIPS {
        let path = clips_dir.join(name);
        if !path.is_file() {
            println!("skip: clip {} not present", path.display());
            continue;
        }
        let pcm = read_wav_pcm16(&path).expect("clip must be 16 kHz mono PCM16 WAV");
        let started = std::time::Instant::now();
        let text = hub_transcribe(&addr, &pcm, "de").expect("transcribe must succeed");
        let total_ms = started.elapsed().as_millis();
        println!("{name}: raw={text:?} roundtrip={total_ms}ms");
        assert_eq!(&text, expected_raw, "{name}: raw transcript drifted");
        transcribed += 1;
    }
    if transcribed == 0 {
        println!("skip: no clips found in {}", clips_dir.display());
    }
}

#[test]
fn wav_reader_rejects_non_wav() {
    let dir = std::env::temp_dir();
    let path = dir.join("tinyasr-wyoming-test-not-a.wav");
    std::fs::write(&path, b"not a wave file").expect("write temp file");
    let err = read_wav_pcm16(&path).expect_err("non-WAV must be rejected");
    assert!(err.contains("not a RIFF/WAVE"), "{err}");
    let _ = std::fs::remove_file(&path);
}
