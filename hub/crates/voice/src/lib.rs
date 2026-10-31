//! Voice engines over Wyoming and the house-command pipeline.
//!
//! Speech-to-Phrase (STT) and Piper (TTS) speak Wyoming over TCP. The hub keeps
//! routing here; Home Assistant only sees text via `conversation/process`.
//! See `docs/voice-concept.md` (V1).

#![forbid(unsafe_code)]

mod asr_pcm;
mod config;
mod pipeline;
mod resample;
mod wyoming;

pub use asr_pcm::{peak_mean_abs, prepare_for_asr};
pub use config::VoiceConfig;
pub use pipeline::{
    is_no_match_reply, run_house_turn, HouseTurn, HouseTurnResult, NO_MATCH_DE, SAMPLE_RATE,
};
pub use resample::{resample_s16le_mono, StreamingResampler};
pub use wyoming::{synthesize, transcribe, WyomingError};
