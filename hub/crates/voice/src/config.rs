//! Environment for the voice engines.
//!
//! Unset addresses leave voice off. The hub mounts `/audio` when a token, TTS,
//! and either Wyoming ASR or Whistle weights are set (see `docs/voice-plan.md`).

use std::env;
use std::path::PathBuf;
use std::time::Duration;

use crate::chat::{ChatConfig, DEFAULT_CHAT_KEYWORD};
use crate::session::{QuietHours, DEFAULT_CHAT_FOLLOWUP};

/// Wyoming ASR/TTS addresses, optional Whistle/Needle weights, ChatBrain, Session.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct VoiceConfig {
    pub asr_host: String,
    pub asr_port: u16,
    pub tts_host: String,
    pub tts_port: u16,
    pub audio_token: String,
    pub language: String,
    /// Path to `whistle.cact`. When set, hub STT prefers Whistle FFI over Wyoming ASR.
    pub whistle_weights: Option<PathBuf>,
    /// Path to `needle3.cact` for the Router (Step 5). Optional.
    pub needle_weights: Option<PathBuf>,
    /// Which STT backend to prefer (`FERNANZEIGER_STT_BACKEND`).
    pub stt_backend: SttBackend,
    /// Path to the tinyasr recognizer (`fr-de.tzf`, uncompressed).
    pub tinyasr_model: Option<PathBuf>,
    /// Path to `silero_vad.onnx`; default: `silero_vad.onnx` next to the model.
    pub tinyasr_vad: Option<PathBuf>,
    /// tinyasr decode threads (default 1).
    pub tinyasr_threads: usize,
    /// Correct transcripts against known HA names before intent handling.
    pub stt_correction: bool,
    /// Outside LLM (OpenAI-compatible). Optional — chat keyword / `ask_chat` need it.
    pub chat: Option<ChatConfig>,
    /// Session quiet hours (chat follow-ups blocked; house still ok).
    pub quiet: QuietHours,
    /// Chat follow-up window after a ChatBrain answer.
    pub chat_followup: Duration,
}

/// Selectable local STT backend (`FERNANZEIGER_STT_BACKEND`).
///
/// `Parakeet` is the pre-existing path (Whistle FFI when loaded, else Wyoming
/// ASR); the name stays for config compatibility, there is no Parakeet code.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum SttBackend {
    /// tinyasr (pure Rust, offline file mode) — the default.
    #[default]
    Tinyasr,
    /// The existing path: Whistle if loaded, else Wyoming ASR.
    Parakeet,
}

impl SttBackend {
    /// Parse the env value (`tinyasr` | `parakeet`, case-insensitive).
    pub fn from_env_value(value: &str) -> Option<Self> {
        match value.trim().to_ascii_lowercase().as_str() {
            "tinyasr" => Some(Self::Tinyasr),
            "parakeet" => Some(Self::Parakeet),
            _ => None,
        }
    }

    pub fn as_str(&self) -> &'static str {
        match self {
            Self::Tinyasr => "tinyasr",
            Self::Parakeet => "parakeet",
        }
    }
}

impl VoiceConfig {
    /// Read from the environment. Returns `None` when any required value is missing.
    ///
    /// - `FERNANZEIGER_AUDIO_TOKEN` — shared secret for `/audio` (query `token=`)
    /// - `FERNANZEIGER_WYOMING_TTS` — e.g. `tcp://127.0.0.1:10200`
    /// - `FERNANZEIGER_WYOMING_ASR` — e.g. `tcp://127.0.0.1:10300` (optional if Whistle or tinyasr set)
    /// - `FERNANZEIGER_WHISTLE_WEIGHTS` — path to `whistle.cact` (optional if Wyoming ASR set)
    /// - `FERNANZEIGER_NEEDLE_WEIGHTS` — path to `needle3.cact` (optional Router)
    /// - `FERNANZEIGER_STT_BACKEND` — `tinyasr` (default) or `parakeet` (Whistle/Wyoming path)
    /// - `FERNANZEIGER_TINYASR_MODEL` — path to `fr-de.tzf` (enables voice without Wyoming ASR/Whistle)
    /// - `FERNANZEIGER_TINYASR_VAD` — path to `silero_vad.onnx` (default: next to the model)
    /// - `FERNANZEIGER_TINYASR_THREADS` — decode threads (default `1`)
    /// - `FERNANZEIGER_STT_CORRECTION` — `off` disables transcript correction (default on)
    /// - `FERNANZEIGER_VOICE_LANGUAGE` — default `de`
    /// - ChatBrain: see [`ChatConfig::from_env`]
    /// - `FERNANZEIGER_VOICE_QUIET_FROM` / `_TO` — `HH:MM` (default 22:00 / 07:00)
    /// - `FERNANZEIGER_CHAT_FOLLOWUP_SECS` — default `20`
    pub fn from_env() -> Option<Self> {
        let audio_token = env::var("FERNANZEIGER_AUDIO_TOKEN")
            .ok()
            .filter(|value| !value.is_empty())?;
        let (tts_host, tts_port) = parse_tcp(
            &env::var("FERNANZEIGER_WYOMING_TTS")
                .ok()
                .filter(|value| !value.is_empty())?,
        )?;
        let whistle_weights = env::var("FERNANZEIGER_WHISTLE_WEIGHTS")
            .ok()
            .filter(|value| !value.is_empty())
            .map(PathBuf::from);
        let needle_weights = env::var("FERNANZEIGER_NEEDLE_WEIGHTS")
            .ok()
            .filter(|value| !value.is_empty())
            .map(PathBuf::from);
        let stt_backend = match env::var("FERNANZEIGER_STT_BACKEND") {
            Ok(value) if !value.trim().is_empty() => {
                SttBackend::from_env_value(&value).unwrap_or_else(|| {
                    eprintln!(
                        "FERNANZEIGER_STT_BACKEND={value} is not known (tinyasr | parakeet); using tinyasr"
                    );
                    SttBackend::Tinyasr
                })
            }
            _ => SttBackend::Tinyasr,
        };
        let tinyasr_model = env::var("FERNANZEIGER_TINYASR_MODEL")
            .ok()
            .filter(|value| !value.is_empty())
            .map(PathBuf::from);
        let tinyasr_vad = env::var("FERNANZEIGER_TINYASR_VAD")
            .ok()
            .filter(|value| !value.is_empty())
            .map(PathBuf::from);
        let tinyasr_threads = env::var("FERNANZEIGER_TINYASR_THREADS")
            .ok()
            .and_then(|value| parse_threads(&value))
            .unwrap_or(1);
        let stt_correction = env::var("FERNANZEIGER_STT_CORRECTION")
            .map(|value| correction_enabled(&value))
            .unwrap_or(true);
        let asr = env::var("FERNANZEIGER_WYOMING_ASR")
            .ok()
            .filter(|value| !value.is_empty())
            .and_then(|uri| parse_tcp(&uri));
        // tinyasr with a model path is a complete STT config on its own.
        let tinyasr_ready = stt_backend == SttBackend::Tinyasr && tinyasr_model.is_some();
        let (asr_host, asr_port) = match (&whistle_weights, asr, tinyasr_ready) {
            (_, Some(pair), _) => pair,
            (Some(_), None, _) => ("127.0.0.1".to_string(), 0),
            (None, None, true) => ("127.0.0.1".to_string(), 0),
            (None, None, false) => return None,
        };
        let language = env::var("FERNANZEIGER_VOICE_LANGUAGE")
            .ok()
            .filter(|value| !value.is_empty())
            .unwrap_or_else(|| "de".to_string());
        let quiet = QuietHours::from_hm(
            &env::var("FERNANZEIGER_VOICE_QUIET_FROM").unwrap_or_else(|_| "22:00".into()),
            &env::var("FERNANZEIGER_VOICE_QUIET_TO").unwrap_or_else(|_| "07:00".into()),
        );
        let chat_followup = env::var("FERNANZEIGER_CHAT_FOLLOWUP_SECS")
            .ok()
            .and_then(|v| v.parse().ok())
            .map(Duration::from_secs)
            .unwrap_or(DEFAULT_CHAT_FOLLOWUP);
        Some(Self {
            asr_host,
            asr_port,
            tts_host,
            tts_port,
            audio_token,
            language,
            whistle_weights,
            needle_weights,
            stt_backend,
            tinyasr_model,
            tinyasr_vad,
            tinyasr_threads,
            stt_correction,
            chat: ChatConfig::from_env(),
            quiet,
            chat_followup,
        })
    }

    pub fn asr_addr(&self) -> (&str, u16) {
        (&self.asr_host, self.asr_port)
    }

    pub fn tts_addr(&self) -> (&str, u16) {
        (&self.tts_host, self.tts_port)
    }

    /// Prefer Whistle when weights are configured.
    pub fn uses_whistle(&self) -> bool {
        self.whistle_weights.is_some()
    }

    /// True when tinyasr is the selected backend and a model path is set.
    ///
    /// The engine can still fail to load at startup; the server then falls
    /// back to the existing path (Whistle / Wyoming ASR).
    pub fn prefers_tinyasr(&self) -> bool {
        self.stt_backend == SttBackend::Tinyasr && self.tinyasr_model.is_some()
    }

    /// VAD model path for tinyasr: the configured one, else `silero_vad.onnx`
    /// next to the recognizer model.
    pub fn tinyasr_vad_path(&self) -> Option<PathBuf> {
        let model = self.tinyasr_model.as_ref()?;
        Some(
            self.tinyasr_vad
                .clone()
                .unwrap_or_else(|| model.with_file_name("silero_vad.onnx")),
        )
    }

    pub fn uses_needle(&self) -> bool {
        self.needle_weights.is_some()
    }

    pub fn chat_keyword(&self) -> &str {
        self.chat
            .as_ref()
            .map(|c| c.keyword.as_str())
            .unwrap_or(DEFAULT_CHAT_KEYWORD)
    }
}

fn parse_tcp(uri: &str) -> Option<(String, u16)> {
    let trimmed = uri.trim();
    let without = trimmed
        .strip_prefix("tcp://")
        .or_else(|| trimmed.strip_prefix("TCP://"))
        .unwrap_or(trimmed);
    let (host, port) = without.rsplit_once(':')?;
    let host = host.trim().trim_start_matches('[').trim_end_matches(']');
    if host.is_empty() {
        return None;
    }
    let port: u16 = port.trim().parse().ok()?;
    Some((host.to_string(), port))
}

/// `FERNANZEIGER_TINYASR_THREADS`: a positive thread count, else None.
fn parse_threads(value: &str) -> Option<usize> {
    value.trim().parse().ok().filter(|threads| *threads > 0)
}

/// `FERNANZEIGER_STT_CORRECTION`: only `off` (any case) disables correction.
fn correction_enabled(value: &str) -> bool {
    !value.trim().eq_ignore_ascii_case("off")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_tcp_uris() {
        assert_eq!(
            parse_tcp("tcp://127.0.0.1:10300"),
            Some(("127.0.0.1".to_string(), 10300))
        );
        assert_eq!(
            parse_tcp("192.0.2.2:10200"),
            Some(("192.0.2.2".to_string(), 10200))
        );
        assert!(parse_tcp("not-a-uri").is_none());
        assert!(parse_tcp("tcp://host").is_none());
    }

    #[test]
    fn parses_stt_backend_values() {
        assert_eq!(
            SttBackend::from_env_value("tinyasr"),
            Some(SttBackend::Tinyasr)
        );
        assert_eq!(
            SttBackend::from_env_value(" Parakeet "),
            Some(SttBackend::Parakeet)
        );
        assert_eq!(
            SttBackend::from_env_value("TINYASR"),
            Some(SttBackend::Tinyasr)
        );
        assert_eq!(SttBackend::from_env_value("whistle"), None);
        assert_eq!(SttBackend::from_env_value(""), None);
        assert_eq!(SttBackend::Tinyasr.as_str(), "tinyasr");
        assert_eq!(SttBackend::Parakeet.as_str(), "parakeet");
    }

    #[test]
    fn parses_tinyasr_threads() {
        assert_eq!(parse_threads("4"), Some(4));
        assert_eq!(parse_threads(" 2 "), Some(2));
        assert_eq!(parse_threads("0"), None);
        assert_eq!(parse_threads("-1"), None);
        assert_eq!(parse_threads("many"), None);
    }

    #[test]
    fn correction_flag_defaults_on() {
        assert!(correction_enabled("on"));
        assert!(correction_enabled(""));
        assert!(correction_enabled("yes"));
        assert!(!correction_enabled("off"));
        assert!(!correction_enabled(" OFF "));
    }

    #[test]
    fn tinyasr_vad_defaults_next_to_the_model() {
        let config = VoiceConfig {
            asr_host: "127.0.0.1".into(),
            asr_port: 0,
            tts_host: "127.0.0.1".into(),
            tts_port: 10200,
            audio_token: "t".into(),
            language: "de".into(),
            whistle_weights: None,
            needle_weights: None,
            stt_backend: SttBackend::Tinyasr,
            tinyasr_model: Some(PathBuf::from("/models/fr-de.tzf")),
            tinyasr_vad: None,
            tinyasr_threads: 1,
            stt_correction: true,
            chat: None,
            quiet: QuietHours::default(),
            chat_followup: DEFAULT_CHAT_FOLLOWUP,
        };
        assert!(config.prefers_tinyasr());
        assert_eq!(
            config.tinyasr_vad_path(),
            Some(PathBuf::from("/models/silero_vad.onnx"))
        );
        let without_model = VoiceConfig {
            tinyasr_model: None,
            ..config.clone()
        };
        assert!(!without_model.prefers_tinyasr());
        assert_eq!(without_model.tinyasr_vad_path(), None);
    }
}
