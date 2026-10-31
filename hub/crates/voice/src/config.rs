//! Environment for the voice engines.
//!
//! Unset addresses leave voice off. The hub mounts `/audio` when a token, TTS,
//! and either Wyoming ASR or Whistle weights are set (see `docs/voice-plan.md`).

use std::env;
use std::path::PathBuf;

/// Wyoming ASR/TTS addresses, optional Whistle weights, and the shared `/audio` token.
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
}

impl VoiceConfig {
    /// Read from the environment. Returns `None` when any required value is missing.
    ///
    /// - `FERNANZEIGER_AUDIO_TOKEN` — shared secret for `/audio` (query `token=`)
    /// - `FERNANZEIGER_WYOMING_TTS` — e.g. `tcp://127.0.0.1:10200`
    /// - `FERNANZEIGER_WYOMING_ASR` — e.g. `tcp://127.0.0.1:10300` (optional if Whistle set)
    /// - `FERNANZEIGER_WHISTLE_WEIGHTS` — path to `whistle.cact` (optional if Wyoming ASR set)
    /// - `FERNANZEIGER_VOICE_LANGUAGE` — default `de`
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
        Some(Self {
            asr_host,
            asr_port,
            tts_host,
            tts_port,
            audio_token,
            language,
            whistle_weights,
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
            parse_tcp("192.168.1.2:10200"),
            Some(("192.168.1.2".to_string(), 10200))
        );
        assert!(parse_tcp("not-a-uri").is_none());
        assert!(parse_tcp("tcp://host").is_none());
    }
}
