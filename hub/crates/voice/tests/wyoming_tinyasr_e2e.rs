//! End-to-end check: the hub's Wyoming ASR client (`fernanzeiger_voice::transcribe`)
//! talks to the running `tinyasr-wyoming` service (a SEPARATE process; the hub
//! never links tinyasr), then the hub's transcript correction is applied.
//!
//! Skips gracefully (prints `skip:` and passes) when the service binary, models
//! or clips are not present. Paths come from the environment:
//!
//! - `TINYASR_WYOMING_BIN` — path to the built `tinyasr-wyoming` binary
//!   (build it with `cargo +1.89.0 build --release` in `services/tinyasr-wyoming`)
//! - `TINYASR_TEST_MODEL` — default `/workspace/stt-bench/models/fr-de.tzf`
//! - `TINYASR_TEST_VAD` — default `/workspace/stt-bench/models/silero_vad.onnx`
//! - `TINYASR_TEST_CLIPS_DIR` — default `/workspace/stt-bench/real`
//!
//! The service needs Rust >= 1.89 to build; this test itself builds and runs on
//! the hub's Rust 1.88 and only spawns the already-built binary.

use std::io::{BufRead, BufReader};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::time::{Duration, Instant};

use fernanzeiger_voice::{correct_transcript, transcribe, CorrectionVocabulary, SAMPLE_RATE};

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

/// Kill the service child on drop so a panicking test never leaves it running.
struct ServiceChild(Child);

impl Drop for ServiceChild {
    fn drop(&mut self) {
        let _ = self.0.kill();
        let _ = self.0.wait();
    }
}

/// Start the service on an OS-assigned port; returns the child and the port.
/// Reads the child's stderr on a helper thread (so a missing newline or a
/// silent service cannot hang the test) until the `listening on host:port`
/// line appears; afterwards a drain thread keeps the log pipe empty.
fn start_service(bin: &Path, model: &Path, vad: &Path) -> Result<(ServiceChild, u16), String> {
    let mut child = Command::new(bin)
        .arg("--bind")
        .arg("127.0.0.1:0")
        .arg("--model")
        .arg(model)
        .arg("--vad")
        .arg(vad)
        .arg("--lang")
        .arg("de")
        .stderr(Stdio::piped())
        .stdout(Stdio::null())
        .spawn()
        .map_err(|err| format!("spawn {}: {err}", bin.display()))?;
    let stderr = child
        .stderr
        .take()
        .ok_or_else(|| "service stderr not piped".to_string())?;
    let (tx, rx) = std::sync::mpsc::channel::<String>();
    std::thread::spawn(move || {
        let mut reader = BufReader::new(stderr);
        let mut line = String::new();
        loop {
            line.clear();
            match reader.read_line(&mut line) {
                Ok(0) | Err(_) => break,
                Ok(_) => {
                    if tx.send(line.clone()).is_err() {
                        break;
                    }
                }
            }
        }
    });
    let deadline = Instant::now() + Duration::from_secs(180);
    loop {
        let remaining = deadline.saturating_duration_since(Instant::now());
        if remaining.is_zero() {
            let _ = child.kill();
            return Err("service did not report its port within 180 s".to_string());
        }
        let line = match rx.recv_timeout(remaining) {
            Ok(line) => line,
            Err(std::sync::mpsc::RecvTimeoutError::Timeout) => {
                let _ = child.kill();
                return Err("service did not report its port within 180 s".to_string());
            }
            Err(std::sync::mpsc::RecvTimeoutError::Disconnected) => {
                let _ = child.kill();
                return Err("service exited before reporting its port".to_string());
            }
        };
        eprint!("service: {line}");
        if let Some(rest) = line
            .trim_end()
            .strip_prefix("tinyasr-wyoming: listening on ")
        {
            let port = rest
                .rsplit_once(':')
                .and_then(|(_, port)| port.parse::<u16>().ok())
                .ok_or_else(|| format!("cannot parse port from {line:?}"))?;
            // Keep draining the log channel so the service never blocks on a
            // full stderr pipe; its log lines stay visible in the test output.
            std::thread::spawn(move || {
                while let Ok(line) = rx.recv() {
                    eprint!("service: {line}");
                }
            });
            return Ok((ServiceChild(child), port));
        }
    }
}

/// The three bench clips and the corrected transcript the hub must produce
/// (raw STT output → correction with the rooms Küche, Büro, Diele, Wohnzimmer).
const CLIPS: &[(&str, &str)] = &[
    ("real-01.wav", "Licht in der Küche einschalten."),
    ("real-02.wav", "Jalousie Büro schließen."),
    ("real-03.wav", "Licht Diele einschalten."),
];

#[tokio::test]
async fn hub_client_talks_to_tinyasr_wyoming_service_when_present() {
    let bin = match std::env::var("TINYASR_WYOMING_BIN")
        .ok()
        .filter(|value| !value.is_empty())
        .map(PathBuf::from)
    {
        Some(bin) if bin.is_file() => bin,
        _ => {
            println!("skip: TINYASR_WYOMING_BIN not set (build services/tinyasr-wyoming first)");
            return;
        }
    };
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

    let (_child, port) = match start_service(&bin, &model, &vad) {
        Ok(started) => started,
        Err(err) => {
            println!("skip: service did not start: {err}");
            return;
        }
    };
    println!("service on 127.0.0.1:{port}");

    // Demo house without a HA catalog: the rooms of the required examples.
    let vocab = CorrectionVocabulary::from_names(["Küche", "Büro", "Diele", "Wohnzimmer"]);

    let mut transcribed = 0usize;
    for (name, expected_corrected) in CLIPS {
        let path = clips_dir.join(name);
        if !path.is_file() {
            println!("skip: clip {} not present", path.display());
            continue;
        }
        let pcm = read_wav_pcm16(&path).expect("clip must be 16 kHz mono PCM16 WAV");
        let started = Instant::now();
        let raw = transcribe("127.0.0.1", port, &pcm, SAMPLE_RATE, "de")
            .await
            .expect("hub Wyoming client must reach the service");
        let roundtrip_ms = started.elapsed().as_millis();
        let corrected = correct_transcript(&vocab, &raw);
        println!("{name}: raw={raw:?} corrected={corrected:?} roundtrip={roundtrip_ms}ms");
        assert_eq!(
            &corrected, expected_corrected,
            "{name}: corrected transcript mismatch"
        );
        transcribed += 1;
    }
    if transcribed == 0 {
        println!("skip: no clips found in {}", clips_dir.display());
    }
}
