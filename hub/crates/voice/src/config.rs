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
    /// Correct transcripts against known HA names before intent handling.
    pub stt_correction: bool,
    /// Outside LLM (OpenAI-compatible). Optional — chat keyword / `ask_chat` need it.
    pub chat: Option<ChatConfig>,
    /// Session quiet hours (chat follow-ups blocked; house still ok).
    pub quiet: QuietHours,
    /// Chat follow-up window after a ChatBrain answer.
    pub chat_followup: Duration,
}

impl VoiceConfig {
    /// Read from the environment. Returns `None` when any required value is missing.
    ///
    /// - `FERNANZEIGER_AUDIO_TOKEN` — shared secret for `/audio` (query `token=`)
    /// - `FERNANZEIGER_WYOMING_TTS` — e.g. `tcp://127.0.0.1:10200`
    /// - `FERNANZEIGER_WYOMING_ASR` — e.g. `tcp://127.0.0.1:10300` (optional if Whistle set)
    /// - `FERNANZEIGER_WHISTLE_WEIGHTS` — path to `whistle.cact` (optional if Wyoming ASR set)
    /// - `FERNANZEIGER_NEEDLE_WEIGHTS` — path to `needle3.cact` (optional Router)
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
        let asr = env::var("FERNANZEIGER_WYOMING_ASR")
            .ok()
            .filter(|value| !value.is_empty())
            .and_then(|uri| parse_tcp(&uri));
        let (asr_host, asr_port) = match (&whistle_weights, asr) {
            (_, Some(pair)) => pair,
            (Some(_), None) => ("127.0.0.1".to_string(), 0),
            (None, None) => return None,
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
        let stt_correction = env::var("FERNANZEIGER_STT_CORRECTION")
            .map(|value| correction_enabled(&value))
            .unwrap_or(true);
        Some(Self {
            asr_host,
            asr_port,
            tts_host,
            tts_port,
            audio_token,
            language,
            whistle_weights,
            needle_weights,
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
    fn correction_flag_defaults_on() {
        assert!(correction_enabled("on"));
        assert!(correction_enabled(""));
        assert!(correction_enabled("yes"));
        assert!(!correction_enabled("off"));
        assert!(!correction_enabled(" OFF "));
    }
}
