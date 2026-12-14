//! Protocol v1. Behavior and field rules live in `protocol/README.md`.
//! Golden messages live in `protocol/fixtures/`.

#![forbid(unsafe_code)]

mod accept;
mod envelope;
mod messages;
mod profile;
mod seq;
mod template;

pub use accept::{accept_inbound, decode_message, Accept, VERSION_MISMATCH_TEXT};
pub use envelope::{Decoded, Envelope};
pub use messages::{
    Ack, Alert, AlertLevel, Assistant, CalendarEvent, CalendarFeed, ClearReason, ClockMode,
    Command, Config, Deci, EntityDelta, EntityKind, EntityState, ErrorBody, ErrorCode, Forecast,
    ForecastReport, ForecastSlot, Hello, Layout, Look, Message, MessageAck, MessageClear,
    MessagePriority, MessageShow, MessageSurface, NightMode, Paired, PairingExpired,
    PairingFailed, PairingPending, Pair, PanelEvent, PlaySound, Screen, Snapshot, SpeakDone,
    SpeakStart, Theme, CALL_SERVICE, FEATURE_AUDIO_IN, FEATURE_AUDIO_OUT, FEATURE_ENTITY_UNITS,
    FEATURE_LAYOUT_PROFILE, FEATURE_REST,
};
pub use profile::{
    Grid, Margin, Profile, Profiles, Rail, RailPosition, TypeScale, DEFAULT_PROFILE, UNIT,
};
pub use seq::{SeqGate, SEQ_GAP_TEXT};
pub use template::{
    CalendarSource, EntityRef, FrameTemplate, Idle, Night, Page, PageType, RailItem, Widget,
    OVERVIEW_PAGE,
};

/// The only protocol version this crate speaks.
pub const PROTOCOL_VERSION: u32 = 1;
