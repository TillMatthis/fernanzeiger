//! Integration test: transcribe the real bench clips with tinyasr and correct
//! the transcripts against a demo-house vocabulary.
//!
//! Skips gracefully (prints `skip:` and passes) when the models or clips are
//! not present. Paths come from the environment:
//!
//! - `TINYASR_TEST_MODEL` — default `/workspace/stt-bench/models/fr-de.tzf`
//! - `TINYASR_TEST_VAD` — default `/workspace/stt-bench/models/silero_vad.onnx`
//! - `TINYASR_TEST_CLIPS_DIR` — default `/workspace/stt-bench/real`
//!
//! Model download: see `docs/hub.md` (Voice).

#![cfg(feature = "tinyasr")]

use std::path::{Path, PathBuf};
use std::time::Instant;

use fernanzeiger_voice::{
    correct_transcript, CorrectionVocabulary, SttEngine, SttRequest, TinyAsrStt,
};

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

/// The three bench clips and the correction they must produce with a
/// vocabulary of the areas Küche, Büro, Diele, Wohnzimmer (bench output of
/// the pinned model, `docs/hub.md` Voice).
const CLIPS: &[(&str, &str, &str)] = &[
    (
        "real-01.wav",
        "Nicht in der Küche einschalten.",
        "Licht in der Küche einschalten.",
    ),
    (
        "real-02.wav",
        "Jalousiebüro schließen.",
        "Jalousie Büro schließen.",
    ),
    (
        "real-03.wav",
        "Lichtdeale einschalten.",
        "Licht Diele einschalten.",
    ),
];

#[test]
fn transcribes_and_corrects_real_clips_when_models_present() {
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
    let mut engine = match TinyAsrStt::open(&model, &vad, 1, "de") {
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
    // Demo house without a HA catalog: the four areas of the required examples.
    let vocab = CorrectionVocabulary::from_names(["Küche", "Büro", "Diele", "Wohnzimmer"]);

    let mut transcribed = 0usize;
    for (name, expected_raw, expected_corrected) in CLIPS {
        let path = clips_dir.join(name);
        if !path.is_file() {
            println!("skip: clip {} not present", path.display());
            continue;
        }
        let pcm = read_wav_pcm16(&path).expect("clip must be 16 kHz mono PCM16 WAV");
        let started = Instant::now();
        let result = engine
            .transcribe(SttRequest {
                pcm_s16le: &pcm,
                language: "de",
                keywords: &[],
            })
            .expect("transcribe must succeed");
        let decode_ms = started.elapsed().as_millis();
        let corrected = correct_transcript(&vocab, &result.text);
        println!(
            "{name}: raw={:?} corrected={:?} decode={decode_ms}ms",
            result.text, corrected
        );
        assert_eq!(result.text, *expected_raw, "{name}: raw transcript drifted");
        assert_eq!(
            corrected, *expected_corrected,
            "{name}: correction mismatch"
        );
        transcribed += 1;
    }
    if transcribed == 0 {
        println!("skip: no clips found in {}", clips_dir.display());
    }
}

#[test]
fn wav_reader_rejects_non_wav() {
    let dir = std::env::temp_dir();
    let path = dir.join("fernanzeiger-tinyasr-test-not-a.wav");
    std::fs::write(&path, b"not a wave file").expect("write temp file");
    let err = read_wav_pcm16(&path).expect_err("non-WAV must be rejected");
    assert!(err.contains("not a RIFF/WAVE"), "{err}");
    let _ = std::fs::remove_file(&path);
}
