//! tinyasr-wyoming: a small [Wyoming](https://github.com/rhasspy/wyoming) ASR
//! server around the [tinyasr](https://github.com/dkaraush/tinyasr) engine.
//!
//! The server speaks the Wyoming TCP protocol (one JSON header line per event,
//! optional `data_length` extra-data JSON and `payload_length` binary payload)
//! and decodes each utterance offline (file mode) with tinyasr. It exists as a
//! **separate process** so the proprietary Fernanzeiger hub never links the
//! GPL-3.0-or-later tinyasr code: the hub is a plain Wyoming ASR *client*.
//!
//! Event flow per utterance (exactly what the hub's Wyoming client sends):
//!
//! ```text
//! client → {"type":"transcribe","data":{"language":"de"}}
//! client → {"type":"audio-start","data":{"rate":16000,"width":2,"channels":1}}
//! client → {"type":"audio-chunk","data":{...},"payload_length":N}\n<N bytes s16le>
//! client → {"type":"audio-stop","data":{}}
//! server → {"type":"transcript","data":{"text":"…"}}
//! ```
//!
//! `describe` is answered with an `info` event (standard Wyoming discovery).
//! Empty audio yields an empty transcript. One thread per connection; decodes
//! are serialised through a mutex, like the hub's in-process engines.

use std::io::{BufRead, BufReader, Write};
use std::net::{TcpListener, TcpStream};
use std::path::PathBuf;
use std::sync::{Arc, Mutex};
use std::time::Instant;

use serde_json::{json, Value};

/// Log one line to stderr. Unlike `eprintln!` this never panics: a closed log
/// pipe (EPIPE) must not take down a connection thread or the server.
#[doc(hidden)]
pub fn log_stderr(args: std::fmt::Arguments<'_>) {
    let stderr = std::io::stderr();
    let mut handle = stderr.lock();
    let _ = handle.write_fmt(args);
    let _ = handle.write_all(b"\n");
    let _ = handle.flush();
}

/// Log to stderr via [`log_stderr`]; never panics on a closed log pipe.
#[macro_export]
macro_rules! log {
    ($($arg:tt)*) => {
        $crate::log_stderr(format_args!($($arg)*))
    };
}

/// Sample rate tinyasr expects (16 kHz mono).
pub const SAMPLE_RATE: u32 = 16_000;
/// Utterance cap: 30 s at 16 kHz mono s16le (the hub caps its captures the
/// same way). Longer audio is truncated.
pub const MAX_SAMPLES: usize = SAMPLE_RATE as usize * 30;

/// One Wyoming event: header `type` + `data`, plus the binary payload.
#[derive(Debug, Clone, PartialEq)]
pub struct Event {
    pub type_name: String,
    pub data: Value,
    pub payload: Vec<u8>,
}

/// Read one event: a JSON header line, then `data_length` bytes of extra data
/// JSON (merged into `data`) and `payload_length` bytes of payload.
/// Returns `Ok(None)` on a clean EOF before any header byte.
pub fn read_event(reader: &mut impl BufRead) -> std::io::Result<Option<Event>> {
    let mut line = String::new();
    let n = reader.read_line(&mut line)?;
    if n == 0 {
        return Ok(None);
    }
    let header: Value = serde_json::from_str(line.trim_end()).map_err(|err| {
        std::io::Error::new(
            std::io::ErrorKind::InvalidData,
            format!("bad header json: {err}"),
        )
    })?;
    let type_name = header
        .get("type")
        .and_then(Value::as_str)
        .ok_or_else(|| std::io::Error::new(std::io::ErrorKind::InvalidData, "missing type"))?
        .to_string();
    let mut data = header.get("data").cloned().unwrap_or_else(|| json!({}));
    let data_length = header
        .get("data_length")
        .and_then(Value::as_u64)
        .unwrap_or(0) as usize;
    let payload_length = header
        .get("payload_length")
        .and_then(Value::as_u64)
        .unwrap_or(0) as usize;

    if data_length > 0 {
        let mut extra = vec![0_u8; data_length];
        reader.read_exact(&mut extra)?;
        let extra_json: Value = serde_json::from_slice(&extra).map_err(|err| {
            std::io::Error::new(
                std::io::ErrorKind::InvalidData,
                format!("bad data json: {err}"),
            )
        })?;
        match (&mut data, extra_json) {
            (Value::Object(base), Value::Object(more)) => {
                for (k, v) in more {
                    base.insert(k, v);
                }
            }
            (_, other) => data = other,
        }
    }

    let mut payload = vec![0_u8; payload_length];
    if payload_length > 0 {
        reader.read_exact(&mut payload)?;
    }

    Ok(Some(Event {
        type_name,
        data,
        payload,
    }))
}

/// Write one event: the JSON header line (with `payload_length` when a payload
/// is present), then the payload bytes.
pub fn write_event(
    writer: &mut impl Write,
    type_name: &str,
    data: Value,
    payload: &[u8],
) -> std::io::Result<()> {
    let mut header = json!({ "type": type_name, "data": data });
    if !payload.is_empty() {
        header["payload_length"] = json!(payload.len());
    }
    let mut line = header.to_string();
    line.push('\n');
    writer.write_all(line.as_bytes())?;
    if !payload.is_empty() {
        writer.write_all(payload)?;
    }
    writer.flush()
}

/// Server configuration (see `main.rs` for CLI/env parsing).
#[derive(Debug, Clone)]
pub struct Config {
    /// Path to the tinyasr recognizer (e.g. `fr-de.tzf`, uncompressed).
    pub model: PathBuf,
    /// Path to the Silero VAD (`silero_vad.onnx`).
    pub vad: PathBuf,
    /// Decode threads (default 1).
    pub threads: usize,
    /// Default language when a request does not name one (default `de`).
    pub language: String,
    /// Beam width (default `tinyasr::DEFAULT_BEAM`).
    pub beam: usize,
}

/// The loaded tinyasr models plus the resolved default language.
pub struct Engine {
    models: tinyasr::Models,
    /// The model's language codes.
    langs: Vec<String>,
    /// Language used when a request language does not resolve.
    language: String,
    beam: usize,
}

impl Engine {
    /// Load the recognizer + VAD models from disk.
    pub fn load(config: &Config) -> Result<Self, String> {
        let mut models = tinyasr::Models::load_file(&config.model, &config.vad)
            .map_err(|err| format!("tinyasr model load: {err}"))?;
        models.set_threads(config.threads.max(1));
        let langs: Vec<String> = models
            .langs()
            .iter()
            .map(|code| (*code).to_string())
            .collect();
        if langs.is_empty() {
            return Err("tinyasr model has no languages".to_string());
        }
        let language =
            resolve_language(&langs, &config.language).unwrap_or_else(|| langs[0].clone());
        Ok(Self {
            models,
            langs,
            language,
            beam: config.beam.max(1),
        })
    }

    /// The language actually used by default (after model resolution).
    pub fn language(&self) -> &str {
        &self.language
    }

    /// The model's language codes.
    pub fn langs(&self) -> &[String] {
        &self.langs
    }

    /// Decode one utterance of 16 kHz mono s16le PCM (offline file mode).
    /// Empty audio yields an empty transcript. Returns the text and the
    /// decode time in milliseconds.
    pub fn transcribe(&self, pcm_s16le: &[u8], language: &str) -> Result<(String, u128), String> {
        let (pcm_f32, truncated) = s16le_to_f32_capped(pcm_s16le, MAX_SAMPLES);
        if truncated {
            crate::log!(
                "tinyasr-wyoming: utterance truncated to {} samples",
                MAX_SAMPLES
            );
        }
        if pcm_f32.is_empty() {
            return Ok((String::new(), 0));
        }
        let language =
            resolve_language(&self.langs, language).unwrap_or_else(|| self.language.clone());
        let started = Instant::now();
        let mut transcription = tinyasr::Transcription::new(&self.models, &language, self.beam)?;
        transcription.push(&pcm_f32);
        transcription.finish();
        let mut words: Vec<tinyasr::Word> = Vec::new();
        for piece in &mut transcription {
            words.extend(piece);
        }
        let decode_ms = started.elapsed().as_millis();
        Ok((join_words(&words), decode_ms))
    }
}

/// Convert little-endian s16 mono to `f32` in `[-1, 1]`, keeping at most
/// `max_samples`. Same scaling as the hub's voice pipeline (`/ i16::MAX`).
fn s16le_to_f32_capped(pcm_s16le: &[u8], max_samples: usize) -> (Vec<f32>, bool) {
    let available = pcm_s16le.len() / 2;
    let take = available.min(max_samples);
    let truncated = available > max_samples;
    let mut out = Vec::with_capacity(take);
    for i in 0..take {
        let s = i16::from_le_bytes([pcm_s16le[i * 2], pcm_s16le[i * 2 + 1]]);
        out.push(f32::from(s) / f32::from(i16::MAX));
    }
    (out, truncated)
}

/// Join recognised words: a space before each word unless `Word.join` says it
/// is written without one (Khmer syllables, Chinese characters). Trimmed.
fn join_words(words: &[tinyasr::Word]) -> String {
    let mut out = String::new();
    for word in words {
        if !out.is_empty() && !word.join {
            out.push(' ');
        }
        out.push_str(word.text.trim());
    }
    out.trim().to_string()
}

/// Resolve a requested language against the model's codes: exact code (any
/// case, `-`/`_`), else the plain base language of a variant (`de` for
/// `de-DE`). `None` when nothing matches.
fn resolve_language(langs: &[String], wanted: &str) -> Option<String> {
    let wanted = wanted.trim();
    if wanted.is_empty() || wanted.contains([',', ';', ' ', '|', '+']) {
        return None;
    }
    let same = |a: &str, b: &str| {
        a.len() == b.len()
            && a.bytes().zip(b.bytes()).all(|(a, b)| {
                a.eq_ignore_ascii_case(&b) || (matches!(a, b'-' | b'_') && matches!(b, b'-' | b'_'))
            })
    };
    langs
        .iter()
        .find(|code| same(code, wanted))
        .or_else(|| {
            langs.iter().find(|code| {
                code.split(['-', '_'])
                    .next()
                    .is_some_and(|base| same(base, wanted))
            })
        })
        .cloned()
}

/// The `info` event data answered to `describe` (standard Wyoming discovery).
pub fn info_data(engine: &Engine, version: &str) -> Value {
    json!({
        "asr": [{
            "name": "tinyasr-wyoming",
            "description": "tinyasr offline speech recognition (Wyoming ASR server)",
            "version": version,
            "languages": engine.langs(),
        }]
    })
}

/// Serve one connection until the peer closes it or a protocol error occurs.
///
/// State per connection: the requested language, the accumulated PCM of the
/// current utterance, and whether the last `audio-start` announced a supported
/// format (16 kHz, s16le, mono).
pub fn handle_connection(
    stream: TcpStream,
    engine: &Arc<Mutex<Engine>>,
    info: &Value,
) -> std::io::Result<()> {
    let mut reader = BufReader::new(stream.try_clone()?);
    let mut writer = stream;
    let mut pcm: Vec<u8> = Vec::new();
    let mut language: Option<String> = None;
    let mut format_ok = true;
    loop {
        let Some(event) = read_event(&mut reader)? else {
            return Ok(());
        };
        match event.type_name.as_str() {
            "describe" => {
                write_event(&mut writer, "info", info.clone(), &[])?;
            }
            "transcribe" => {
                language = event
                    .data
                    .get("language")
                    .and_then(Value::as_str)
                    .map(str::to_string);
            }
            "audio-start" => {
                pcm.clear();
                let rate = event.data.get("rate").and_then(Value::as_u64).unwrap_or(0);
                let width = event.data.get("width").and_then(Value::as_u64).unwrap_or(0);
                let channels = event
                    .data
                    .get("channels")
                    .and_then(Value::as_u64)
                    .unwrap_or(0);
                format_ok = rate == u64::from(SAMPLE_RATE) && width == 2 && channels == 1;
                if !format_ok {
                    crate::log!(
                        "tinyasr-wyoming: unsupported audio format rate={rate} width={width} channels={channels} (need 16000/2/1)"
                    );
                    write_event(
                        &mut writer,
                        "error",
                        json!({"text": "unsupported audio format (need 16000 Hz s16le mono)"}),
                        &[],
                    )?;
                }
            }
            "audio-chunk" => {
                if format_ok {
                    pcm.extend_from_slice(&event.payload);
                }
            }
            "audio-stop" => {
                let text = if !format_ok || pcm.is_empty() {
                    String::new()
                } else {
                    let requested = language.clone().unwrap_or_default();
                    let result = {
                        let engine = engine
                            .lock()
                            .map_err(|_| std::io::Error::other("tinyasr engine lock poisoned"))?;
                        engine.transcribe(&pcm, &requested)
                    };
                    match result {
                        Ok((text, decode_ms)) => {
                            crate::log!(
                                "tinyasr-wyoming: decode={decode_ms}ms bytes={} transcript={text:?}",
                                pcm.len()
                            );
                            text
                        }
                        Err(err) => {
                            crate::log!("tinyasr-wyoming: decode failed: {err}");
                            write_event(&mut writer, "error", json!({"text": err}), &[])?;
                            pcm.clear();
                            continue;
                        }
                    }
                };
                write_event(&mut writer, "transcript", json!({"text": text}), &[])?;
                pcm.clear();
                format_ok = true;
            }
            _ => {}
        }
    }
}

/// Accept loop: one thread per connection, sequential and concurrent
/// connections both work. Runs until the listener fails.
pub fn serve(
    listener: TcpListener,
    engine: Arc<Mutex<Engine>>,
    info: Value,
) -> std::io::Result<()> {
    for stream in listener.incoming() {
        match stream {
            Ok(stream) => {
                let engine = Arc::clone(&engine);
                let info = info.clone();
                std::thread::spawn(move || {
                    let peer = stream
                        .peer_addr()
                        .map(|addr| addr.to_string())
                        .unwrap_or_else(|_| "?".to_string());
                    if let Err(err) = handle_connection(stream, &engine, &info) {
                        crate::log!("tinyasr-wyoming: connection {peer} closed with error: {err}");
                    }
                });
            }
            Err(err) => crate::log!("tinyasr-wyoming: accept error: {err}"),
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Cursor;

    #[test]
    fn event_roundtrip_with_payload() {
        let mut buf: Vec<u8> = Vec::new();
        write_event(
            &mut buf,
            "audio-chunk",
            json!({"rate": 16000}),
            &[1, 2, 3, 4],
        )
        .unwrap();
        let mut reader = BufReader::new(Cursor::new(buf));
        let event = read_event(&mut reader).unwrap().unwrap();
        assert_eq!(event.type_name, "audio-chunk");
        assert_eq!(event.data["rate"], json!(16000));
        assert_eq!(event.payload, vec![1, 2, 3, 4]);
        // Clean EOF afterwards.
        assert!(read_event(&mut reader).unwrap().is_none());
    }

    #[test]
    fn reads_data_length_extra_data() {
        // Header carries data_length; the extra JSON follows the header line.
        let extra = br#"{"language":"de"}"#;
        let mut buf: Vec<u8> = Vec::new();
        buf.extend_from_slice(
            format!(
                "{{\"type\":\"transcribe\",\"data\":{{\"x\":1}},\"data_length\":{}}}\n",
                extra.len()
            )
            .as_bytes(),
        );
        buf.extend_from_slice(extra);
        let mut reader = BufReader::new(Cursor::new(buf));
        let event = read_event(&mut reader).unwrap().unwrap();
        assert_eq!(event.type_name, "transcribe");
        assert_eq!(event.data["x"], json!(1));
        assert_eq!(event.data["language"], json!("de"));
        assert!(event.payload.is_empty());
    }

    #[test]
    fn eof_before_header_is_none() {
        let mut reader = BufReader::new(Cursor::new(Vec::<u8>::new()));
        assert!(read_event(&mut reader).unwrap().is_none());
    }

    #[test]
    fn s16le_conversion_scales_and_caps() {
        let pcm: Vec<u8> = vec![0, 0, 255, 127, 0, 128, 1, 0, 2, 0]; // 0, 32767, -32768, 1, 2
        let (f32s, truncated) = s16le_to_f32_capped(&pcm, 3);
        assert!(truncated);
        assert_eq!(f32s.len(), 3);
        assert_eq!(f32s[0], 0.0);
        assert_eq!(f32s[1], 1.0);
        assert!((f32s[2] - -32768.0 / 32767.0).abs() < 1e-6);
        let (_, truncated) = s16le_to_f32_capped(&pcm, 100);
        assert!(!truncated);
        // Odd trailing byte is ignored.
        let (f32s, _) = s16le_to_f32_capped(&[1, 0, 2], 100);
        assert_eq!(f32s.len(), 1);
    }

    #[test]
    fn joins_words_respecting_join_flag() {
        let words = vec![
            tinyasr::Word {
                text: "Licht".to_string(),
                start: 0.0,
                end: 0.5,
                join: false,
            },
            tinyasr::Word {
                text: "an".to_string(),
                start: 0.5,
                end: 0.8,
                join: false,
            },
            tinyasr::Word {
                text: ".".to_string(),
                start: 0.8,
                end: 0.9,
                join: true,
            },
        ];
        assert_eq!(join_words(&words), "Licht an.");
        assert_eq!(join_words(&[]), "");
    }

    #[test]
    fn resolves_languages_like_the_model() {
        let langs = vec!["fr".to_string(), "de".to_string()];
        assert_eq!(resolve_language(&langs, "de"), Some("de".to_string()));
        assert_eq!(resolve_language(&langs, " DE "), Some("de".to_string()));
        assert_eq!(resolve_language(&langs, "fr"), Some("fr".to_string()));
        assert_eq!(resolve_language(&langs, "en"), None);
        assert_eq!(resolve_language(&langs, ""), None);
        assert_eq!(resolve_language(&langs, "de,fr"), None);
        let variants = vec!["uz-Latn".to_string(), "uz-Cyrl".to_string()];
        assert_eq!(
            resolve_language(&variants, "uz"),
            Some("uz-Latn".to_string())
        );
        assert_eq!(
            resolve_language(&variants, "uz_Cyrl"),
            Some("uz-Cyrl".to_string())
        );
    }
}
