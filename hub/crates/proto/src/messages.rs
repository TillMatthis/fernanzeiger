use serde::de::{self, Deserializer};
use serde::{Deserialize, Serialize, Serializer};
use serde_json::Value;

use crate::template::FrameTemplate;

/// Temperature in tenths of a degree. `206` is 20.6°. The wire form is a JSON number.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Deci(pub i32);

impl Deci {
    pub fn from_x10(value: i32) -> Self {
        Self(value)
    }

    pub fn x10(self) -> i32 {
        self.0
    }

    pub fn from_f64(value: f64) -> Option<Self> {
        if !value.is_finite() {
            return None;
        }
        Some(Self((value * 10.0).round() as i32))
    }
}

impl Serialize for Deci {
    fn serialize<S: Serializer>(&self, serializer: S) -> Result<S::Ok, S::Error> {
        let text = if self.0 % 10 == 0 {
            format!("{}", self.0 / 10)
        } else {
            let sign = if self.0 < 0 { "-" } else { "" };
            let value = self.0.abs();
            format!("{sign}{}.{}", value / 10, value % 10)
        };
        let number: serde_json::Number = text.parse().map_err(serde::ser::Error::custom)?;
        number.serialize(serializer)
    }
}

impl<'de> Deserialize<'de> for Deci {
    fn deserialize<D: Deserializer<'de>>(deserializer: D) -> Result<Self, D::Error> {
        let value = Value::deserialize(deserializer)?;
        let number = value
            .as_f64()
            .ok_or_else(|| de::Error::custom("temperature must be a number"))?;
        Self::from_f64(number).ok_or_else(|| de::Error::custom("temperature is not finite"))
    }
}

/// v1 command name. Further commands can be added without a new envelope.
pub const CALL_SERVICE: &str = "call_service";

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum EntityKind {
    Light,
    Switch,
    Sensor,
    BinarySensor,
    Climate,
    Scene,
    Cover,
    Fan,
    Todo,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct EntityState {
    pub id: String,
    pub kind: EntityKind,
    pub name: String,
    pub state: String,
    /// Home Assistant brightness, 0–255. Omitted when the device has none.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub brightness: Option<u8>,
    /// Cover `current_position`, 0 (closed) to 100 (open). Omitted when absent.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub position: Option<u8>,
    /// Climate `current_temperature`. Omitted for other domains.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub current_temperature: Option<Deci>,
    /// Climate setpoint. Omitted when the device has none.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub target_temperature: Option<Deci>,
    /// Climate `hvac_action` (`heating`, `idle`, …). Omitted when absent.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub hvac_action: Option<String>,
    /// A sensor's `unit_of_measurement` (`°C`, `%`, `W`). Sent only to a frame that listed
    /// `entity_units`; omitted when the sensor has none.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub unit: Option<String>,
    /// A sensor's `device_class` (`temperature`, `door`, …). Sent only to a frame that listed
    /// `entity_units`; omitted when absent.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub device_class: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Screen {
    pub width: u32,
    pub height: u32,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Hello {
    pub frame_id: String,
    pub app_version: String,
    pub protocol_version: u32,
    pub screen: Screen,
    /// What this client can do beyond the v1 baseline (see [`FEATURE_LAYOUT_PROFILE`]).
    /// The hub sends a feature's message or field only to a client that lists it.
    /// Omitted when empty; unknown names are accepted and ignored.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub features: Vec<String>,
    /// The per-frame token the hub issued after pairing. Omitted by a frame
    /// that has none yet; the hub then treats the `hello` as a pairing request
    /// when `pair` is set, or rejects it when pairing is required.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub token: Option<String>,
    /// Ask the hub to start pairing: the frame wants to join and is waiting
    /// for the user to approve it in the hub admin frontend.
    #[serde(default, skip_serializing_if = "std::ops::Not::not")]
    pub pair: bool,
}

/// The client reads `config.profile`, the id of the screen profile the hub chose for it.
pub const FEATURE_LAYOUT_PROFILE: &str = "layout_profile";

/// The client reads `unit` and `device_class` of sensor and binary sensor entities.
pub const FEATURE_ENTITY_UNITS: &str = "entity_units";

/// The client reads `template.night.quiet`, `.brightness`, `.wake_brightness` and
/// `template.idle.doze_s`, and rests the panel (doze, sleep, night face) by them.
pub const FEATURE_REST: &str = "rest";

/// The client streams the microphone to the hub on `/audio`.
pub const FEATURE_AUDIO_IN: &str = "audio_in";

/// The client plays announcements and TTS from the hub on `/audio`.
pub const FEATURE_AUDIO_OUT: &str = "audio_out";

/// The client accepts asset bundle updates (motion file, fonts, icons, per-frame template)
/// into its `assets` partition, so new content needs no firmware flash.
// Not consumed by the hub yet (nothing gates on it server-side); the frame announces it in hello.
#[allow(dead_code)]
pub const FEATURE_ASSETS: &str = "assets";

impl Hello {
    pub fn has_feature(&self, name: &str) -> bool {
        self.features.iter().any(|feature| feature == name)
    }
}

#[derive(Debug, Clone, PartialEq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Command {
    pub request_id: String,
    pub name: String,
    pub entity_id: String,
    pub service: String,
    pub data: Value,
    /// The user explicitly confirmed this call on the frame. Required for
    /// critical services (locks, alarms, garage, vehicles); omitted otherwise.
    #[serde(default, skip_serializing_if = "std::ops::Not::not")]
    pub confirm: bool,
}

/// Frame → hub. Answer to a `pairing_pending`: the one-time code the hub's
/// admin frontend showed to the user, typed on the frame's keypad.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Pair {
    pub code: String,
}

/// Hub → frame. A `hello` with `pair` was received; the frame is now pending
/// approval. The user approves it in the hub admin frontend and types the
/// shown code on the frame, which then sends `pair`.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PairingPending {
    /// Seconds until the pending entry expires.
    pub expires_in_s: u64,
}

/// Hub → frame. A `pair` code was wrong or the entry is gone; `attempts_left`
/// reaches 0 when the entry is dropped.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PairingFailed {
    pub reason: String,
    pub attempts_left: u32,
}

/// Hub → frame. Pairing succeeded; `token` is the per-frame token to present
/// in every future `hello` and on `/audio`. Sent exactly once.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Paired {
    pub token: String,
}

/// Hub → frame. The pending entry expired or ran out of attempts. The frame
/// is unpaired again and must start joining from a fresh `hello` with `pair`.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PairingExpired {}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Layout {
    pub id: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Snapshot {
    pub entities: Vec<EntityState>,
    pub layout: Layout,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct EntityDelta {
    pub entities: Vec<EntityState>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Ack {
    pub request_id: String,
    pub ok: bool,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub error: Option<String>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AlertLevel {
    Info,
    Nudge,
    Urgent,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Alert {
    pub level: AlertLevel,
    pub title: String,
    pub text: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub ttl_ms: Option<u64>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum ClockMode {
    Auto,
    Large,
    Small,
    Hidden,
}

#[derive(Debug, Clone, PartialEq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Look {
    pub x: f64,
    pub y: f64,
}

/// Hub → frame. Omitted fields stay as they are. Unknown preset names are ignored by the frame.
#[derive(Debug, Clone, PartialEq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Assistant {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub preset: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub sequence: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub look: Option<Look>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub clock: Option<ClockMode>,
}

/// Frame → hub. v1 accepts `tap` only.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PanelEvent {
    pub name: String,
    pub widget_id: String,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum NightMode {
    Auto,
    On,
    Off,
}

#[derive(Debug, Clone, PartialEq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Config {
    pub night_mode: NightMode,
    /// The screen profile the hub chose from `hello.screen`. Sent only to a frame
    /// that listed `layout_profile`, because a frame parser rejects unknown fields.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub profile: Option<String>,
    /// Omitted when the hub has no template file. The frame then keeps its cache.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub template: Option<FrameTemplate>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Theme {
    pub id: String,
    pub background: String,
    pub foreground: String,
    pub accent: String,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum ErrorCode {
    VersionMismatch,
    InconsistentVersion,
    ReservedSeq,
    Malformed,
    UnknownType,
    UnknownCommand,
    WrongDirection,
    SeqGap,
    NotPaired,
}

impl ErrorCode {
    /// The hub closes the frame socket after sending these.
    ///
    /// `malformed`, `unknown_type`, `unknown_command`, and `reserved_seq` stay open.
    pub fn closes_session(self) -> bool {
        matches!(
            self,
            Self::VersionMismatch
                | Self::InconsistentVersion
                | Self::WrongDirection
                | Self::SeqGap
                | Self::NotPaired
        )
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ErrorBody {
    pub code: ErrorCode,
    pub text: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub peer_v: Option<u32>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ForecastSlot {
    pub at: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub temperature: Option<Deci>,
    /// Daily low (`templow`). Omitted on hourly slots.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub low: Option<Deci>,
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub condition: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub precipitation: Option<u8>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ForecastReport {
    pub entity_id: String,
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub condition: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub temperature: Option<Deci>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub unit: Option<String>,
    #[serde(default)]
    pub daily: Vec<ForecastSlot>,
    #[serde(default)]
    pub hourly: Vec<ForecastSlot>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Forecast {
    pub reports: Vec<ForecastReport>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CalendarEvent {
    pub entity_id: String,
    pub summary: String,
    pub start_ms: i64,
    pub end_ms: i64,
    pub all_day: bool,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CalendarFeed {
    pub events: Vec<CalendarEvent>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum MessagePriority {
    Info,
    Normal,
    Important,
    Critical,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum MessageSurface {
    Badge,
    Bubble,
    Takeover,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum ClearReason {
    Ack,
    Expired,
    Deleted,
    Replaced,
}

/// Hub → frame. One visible message on that frame.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct MessageShow {
    pub id: String,
    pub text: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub title: Option<String>,
    pub priority: MessagePriority,
    pub surface: MessageSurface,
    pub sender: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub show_ms: Option<u64>,
    pub unread: u32,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub eyes: Option<String>,
    #[serde(default, skip_serializing_if = "std::ops::Not::not")]
    pub coalesced: bool,
}

/// Hub → frame. Remove the message if it is the one on screen.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct MessageClear {
    pub id: String,
    pub reason: ClearReason,
}

/// Frame → hub. A tap on the badge, bubble, or takeover.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct MessageAck {
    pub id: String,
    /// Which action was tapped, when the message had actions.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub action: Option<String>,
}

/// Hub → frame. Play a built-in sound on the frame's speaker (`design/sounds/`).
#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PlaySound {
    /// Sound id from the catalog, for example `tick`, `soft`, `chime`, `alarm`.
    pub sound: String,
    /// Message priority. Quiet hours mute everything except `critical` (`alarm`).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub priority: Option<MessagePriority>,
}

/// Hub → frame. Start a spoken announcement: binary PCM frames (s16le, 16 kHz
/// mono) follow on the socket until `speak_done`. Only sent to frames that
/// listed `audio_out`.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SpeakStart {
    /// What is being said, for logging; the audio itself is the binary frames.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub text: Option<String>,
}

/// Hub → frame. The last binary PCM frame of a `speak_start` was sent.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SpeakDone {}

#[derive(Debug, Clone, PartialEq)]
pub enum Message {
    Hello(Hello),
    Command(Command),
    Pair(Pair),
    PairingPending(PairingPending),
    PairingFailed(PairingFailed),
    Paired(Paired),
    PairingExpired(PairingExpired),
    Snapshot(Snapshot),
    EntityDelta(EntityDelta),
    Ack(Ack),
    Alert(Alert),
    Config(Config),
    Theme(Theme),
    Forecast(Forecast),
    Calendar(CalendarFeed),
    Assistant(Assistant),
    Event(PanelEvent),
    MessageShow(MessageShow),
    MessageClear(MessageClear),
    MessageAck(MessageAck),
    PlaySound(PlaySound),
    SpeakStart(SpeakStart),
    SpeakDone(SpeakDone),
    Error(ErrorBody),
}

impl Message {
    pub fn type_name(&self) -> &'static str {
        match self {
            Self::Hello(_) => "hello",
            Self::Command(_) => "command",
            Self::Pair(_) => "pair",
            Self::PairingPending(_) => "pairing_pending",
            Self::PairingFailed(_) => "pairing_failed",
            Self::Paired(_) => "paired",
            Self::PairingExpired(_) => "pairing_expired",
            Self::Snapshot(_) => "snapshot",
            Self::EntityDelta(_) => "entity_delta",
            Self::Ack(_) => "ack",
            Self::Alert(_) => "alert",
            Self::Config(_) => "config",
            Self::Theme(_) => "theme",
            Self::Forecast(_) => "forecast",
            Self::Calendar(_) => "calendar",
            Self::Assistant(_) => "assistant",
            Self::Event(_) => "event",
            Self::MessageShow(_) => "message_show",
            Self::MessageClear(_) => "message_clear",
            Self::MessageAck(_) => "message_ack",
            Self::PlaySound(_) => "play_sound",
            Self::SpeakStart(_) => "speak_start",
            Self::SpeakDone(_) => "speak_done",
            Self::Error(_) => "error",
        }
    }

    pub(crate) fn body_value(&self) -> Value {
        match self {
            Self::Hello(body) => as_json(body),
            Self::Command(body) => as_json(body),
            Self::Pair(body) => as_json(body),
            Self::PairingPending(body) => as_json(body),
            Self::PairingFailed(body) => as_json(body),
            Self::Paired(body) => as_json(body),
            Self::PairingExpired(body) => as_json(body),
            Self::Snapshot(body) => as_json(body),
            Self::EntityDelta(body) => as_json(body),
            Self::Ack(body) => as_json(body),
            Self::Alert(body) => as_json(body),
            Self::Config(body) => as_json(body),
            Self::Theme(body) => as_json(body),
            Self::Forecast(body) => as_json(body),
            Self::Calendar(body) => as_json(body),
            Self::Assistant(body) => as_json(body),
            Self::Event(body) => as_json(body),
            Self::MessageShow(body) => as_json(body),
            Self::MessageClear(body) => as_json(body),
            Self::MessageAck(body) => as_json(body),
            Self::PlaySound(body) => as_json(body),
            Self::SpeakStart(body) => as_json(body),
            Self::SpeakDone(body) => as_json(body),
            Self::Error(body) => as_json(body),
        }
    }
}

fn as_json<T: Serialize>(value: &T) -> Value {
    serde_json::to_value(value).expect("protocol value is json")
}

#[cfg(test)]
mod tests {
    use super::ErrorCode;

    #[test]
    fn only_five_codes_close_the_session() {
        assert!(ErrorCode::VersionMismatch.closes_session());
        assert!(ErrorCode::InconsistentVersion.closes_session());
        assert!(ErrorCode::WrongDirection.closes_session());
        assert!(ErrorCode::SeqGap.closes_session());
        assert!(ErrorCode::NotPaired.closes_session());
        assert!(!ErrorCode::Malformed.closes_session());
        assert!(!ErrorCode::ReservedSeq.closes_session());
        assert!(!ErrorCode::UnknownType.closes_session());
        assert!(!ErrorCode::UnknownCommand.closes_session());
    }
}
