//! Voice engines over Wyoming / Cactus and the house-command pipeline.
//!
//! Speech-to-Phrase (STT) and Piper (TTS) speak Wyoming over TCP. Whistle STT
//! (plan Step 2) uses Cactus FFI (`libneedle.a`) when the `whistle` feature is
//! on. HouseBrain (Step 3) classifies HA `conversation/process` success vs miss.
//! TTS goes through [`TtsEngine`] with a Piper Wyoming adapter (Step 4).
//! The hub keeps routing here; Home Assistant only sees text. See
//! `docs/voice-plan.md`.

#![forbid(unsafe_code)]

mod asr_pcm;
mod config;
mod house;
mod keywords;
mod piper;
mod pipeline;
mod resample;
mod stt;
mod tts;
mod vad;
mod wyoming;

#[cfg(feature = "whistle")]
mod whistle;

pub use asr_pcm::{peak_mean_abs, prepare_for_asr};
pub use config::VoiceConfig;
pub use house::{
    classify_conversation_response, speech_from_response, HouseBrain, HouseError, HouseMissCode,
    HouseOutcome,
};
pub use keywords::{keywords_from_ha_names, normalize_keywords, KeywordBag};
pub use piper::PiperTts;
pub use pipeline::{
    finish_house_turn, is_no_match_reply, run_house_turn, HouseTurn, HouseTurnError, HouseTurnResult,
    NO_MATCH_DE, SAMPLE_RATE,
};
pub use resample::{resample_s16le_mono, StreamingResampler};
pub use stt::{SttEngine, SttError, SttRequest, SttResult};
pub use tts::{TtsEngine, TtsError, TtsRequest, TtsResult};
pub use vad::{prepare_speech_for_stt, PreparedSpeech, MAX_STT_SAMPLES, MAX_STT_SECONDS};
pub use wyoming::{synthesize, transcribe, WyomingError};

#[cfg(feature = "whistle")]
pub use whistle::WhistleStt;
