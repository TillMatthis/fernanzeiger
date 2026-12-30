//! Voice engines over Wyoming / Cactus and the house-command pipeline.
//!
//! Speech-to-Phrase (STT) and Piper (TTS) speak Wyoming over TCP. Whistle STT
//! and Needle router (plan Steps 2+5) use Cactus FFI (`libneedle.a`) when the
//! `whistle` feature is on. HouseBrain classifies HA Assist; ChatBrain is
//! OpenAI-compatible; Session tracks listen / quiet / follow-ups. See
//! `docs/voice-plan.md`.

#![forbid(unsafe_code)]

mod asr_pcm;
mod chat;
mod config;
mod correction;
mod house;
mod keywords;
mod pipeline;
mod piper;
mod resample;
mod route;
mod router;
mod session;
mod stt;
mod tools;
mod tts;
mod vad;
mod wyoming;

#[cfg(feature = "whistle")]
mod needle;
#[cfg(feature = "tinyasr")]
mod tinyasr;
#[cfg(feature = "whistle")]
mod whistle;

pub use asr_pcm::{peak_mean_abs, prepare_for_asr};
pub use chat::{
    strip_chat_keyword, ChatBrain, ChatConfig, ChatError, ChatMessage, ChatReply, ChatRequest,
    OpenAiCompatibleChat, DEFAULT_CHAT_BASE_URL, DEFAULT_CHAT_KEYWORD, DEFAULT_CHAT_MODEL,
};
pub use config::{SttBackend, VoiceConfig};
pub use correction::{
    correct_transcript, edit_distance, is_function_word, is_protected_word, normalize_word,
    normalized_distance, CorrectionBag, CorrectionVocabulary, CORRECTION_DE_WORDS,
    DE_FUNCTION_WORDS, DE_PROTECTED_WORDS, MAX_SHORT_WORD_DISTANCE, MAX_SPLIT_DISTANCE,
    MAX_WORD_DISTANCE, MIN_SPLIT_PART_LEN, MIN_WINNER_MARGIN, SHORT_WORD_LEN,
};
pub use house::{
    classify_conversation_response, speech_from_response, HouseBrain, HouseError, HouseMissCode,
    HouseOutcome,
};
pub use keywords::{
    area_labels_from_names, format_keyword_sample, keywords_from_ha_names,
    stt_keywords_from_ha_catalog, stt_keywords_from_ha_names, HaCatalogLabels, KeywordBag,
    CORE_DE_KEYWORDS, KEYWORD_BAG_CAP, KEYWORD_LOG_SAMPLE,
};
pub use pipeline::{
    finish_house_turn, is_no_match_reply, run_house_turn, HouseTurn, HouseTurnError,
    HouseTurnResult, NO_MATCH_DE, SAMPLE_RATE,
};
pub use piper::PiperTts;
pub use resample::{resample_s16le_mono, StreamingResampler};
pub use route::{finish_routed_turn, HaToolExec, RouteDeps, RoutePath, RoutedTurnResult};
pub use router::{
    apply_gate, confidence_band, is_affirmative, is_critical_call, is_negative, ConfidenceBand,
    GateDecision, NullRouter, RouterEngine, RouterError, RouterRequest, RouterSuggestion,
    CANNOT_DE, CONFIDENCE_HIGH, CONFIDENCE_MEDIUM,
};
pub use session::{
    minutes_from_hms, ListenState, QuietHours, VoiceSession, CHAT_PROMPT_DE, DEFAULT_CHAT_FOLLOWUP,
    DEFAULT_QUIET_FROM_MINUTES, DEFAULT_QUIET_TO_MINUTES,
};
pub use stt::{SttEngine, SttError, SttRequest, SttResult};
pub use tools::{
    map_tool_to_ha_service, resolve_entity_id, tool_schema_fingerprint, tools_from_ha_entities,
    HaToolEntity, ToolBag, ToolCall, ToolSpec,
};
pub use tts::{TtsEngine, TtsError, TtsRequest, TtsResult};
pub use vad::{
    is_near_silence, prepare_speech_for_stt, PreparedSpeech, MAX_STT_SAMPLES, MAX_STT_SECONDS,
    SPEECH_MEAN_MIN, SPEECH_PEAK_MIN,
};
pub use wyoming::{synthesize, transcribe, WyomingError};

#[cfg(feature = "whistle")]
pub use needle::NeedleRouter;
#[cfg(feature = "tinyasr")]
pub use tinyasr::TinyAsrStt;
#[cfg(feature = "whistle")]
pub use whistle::WhistleStt;
