//! `TtsEngine` port: text-to-speech for panel playback (Piper today; bake-off later).
//!
//! See `docs/voice-plan.md` Schritt 4. Engines may speak at a native rate other than
//! the 16 kHz wire; the house pipeline resamples once before the panel.

use std::fmt;
use std::future::Future;

/// One utterance handed to a [`TtsEngine`].
#[derive(Debug, Clone, Copy)]
pub struct TtsRequest<'a> {
    /// Plain text to speak (German house replies, fallbacks, …).
    pub text: &'a str,
}

/// PCM from one synthesis pass (engine-native sample rate).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct TtsResult {
    /// Little-endian signed 16-bit mono samples.
    pub pcm_s16le: Vec<u8>,
    /// Sample rate of [`Self::pcm_s16le`] (Piper often 22_050).
    pub sample_rate: u32,
}

/// Failure from a [`TtsEngine`].
#[derive(Debug)]
pub enum TtsError {
    /// Could not open a connection to the engine.
    Connect(String),
    /// Byte stream / socket I/O failed mid-turn.
    Io(String),
    /// Engine did not answer in time.
    TimedOut,
    /// Protocol or payload shape unexpected.
    Protocol(String),
    /// Engine-local failure (missing voice, reject, …).
    Engine(String),
}

impl fmt::Display for TtsError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Connect(text) => write!(f, "tts connect: {text}"),
            Self::Io(text) => write!(f, "tts io: {text}"),
            Self::TimedOut => write!(f, "tts timed out"),
            Self::Protocol(text) => write!(f, "tts protocol: {text}"),
            Self::Engine(text) => write!(f, "tts engine: {text}"),
        }
    }
}

impl std::error::Error for TtsError {}

impl From<crate::wyoming::WyomingError> for TtsError {
    fn from(err: crate::wyoming::WyomingError) -> Self {
        use crate::wyoming::WyomingError;
        match err {
            WyomingError::Connect(err) => Self::Connect(err.to_string()),
            WyomingError::Io(err) => Self::Io(err.to_string()),
            WyomingError::TimedOut => Self::TimedOut,
            WyomingError::Protocol(text) => Self::Protocol(text),
        }
    }
}

/// Swap-out TTS (Piper Wyoming today; Pocket / Kokoro later).
pub trait TtsEngine: Send + Sync {
    fn name(&self) -> &'static str;

    /// Synthesize one reply. Returns engine-native PCM; caller owns wire resample.
    fn synthesize(
        &self,
        request: TtsRequest<'_>,
    ) -> impl Future<Output = Result<TtsResult, TtsError>> + Send;
}
