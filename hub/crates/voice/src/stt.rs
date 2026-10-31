//! `SttEngine` port: free local speech-to-text (Whistle) with optional Wyoming STP fallback.
//!
//! See `docs/voice-plan.md` Schritt 2.

use std::fmt;

/// One utterance handed to an [`SttEngine`].
#[derive(Debug, Clone, Copy)]
pub struct SttRequest<'a> {
    /// 16 kHz mono PCM s16le (panel wire format).
    pub pcm_s16le: &'a [u8],
    /// BCP-47 / ISO 639-1 language hint (Whistle: `"de"`, …).
    pub language: &'a str,
    /// Keyword bias list (newline-safe words/phrases; typically HA names).
    pub keywords: &'a [String],
}

/// Recognised text from one STT pass.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SttResult {
    pub text: String,
    pub language: Option<String>,
}

/// Failure from an [`SttEngine`].
#[derive(Debug)]
pub enum SttError {
    /// No usable speech after VAD / silence trim.
    NoSpeech,
    /// Clip longer than the engine accepts after the 30 s cap should not happen;
    /// surfaces engine rejection or misconfiguration.
    Audio(String),
    /// Engine / FFI / I/O failure.
    Engine(String),
    /// Wyoming or other remote protocol failure.
    Protocol(String),
}

impl fmt::Display for SttError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::NoSpeech => write!(f, "stt: no speech"),
            Self::Audio(text) => write!(f, "stt audio: {text}"),
            Self::Engine(text) => write!(f, "stt engine: {text}"),
            Self::Protocol(text) => write!(f, "stt protocol: {text}"),
        }
    }
}

impl std::error::Error for SttError {}

/// Swap-out local STT (Whistle FFI, later Wyoming STP, …).
///
/// Engines may be process-global and non-thread-safe underneath; callers should
/// serialise access (mutex / dedicated worker) as `docs/voice-plan.md` requires.
pub trait SttEngine: Send {
    fn name(&self) -> &'static str;

    /// Transcribe one clip. Implementations run VAD / length caps as needed.
    fn transcribe(&mut self, request: SttRequest<'_>) -> Result<SttResult, SttError>;
}
