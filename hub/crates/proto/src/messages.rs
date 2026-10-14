use serde::Serialize;
use serde_json::Value;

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
}

#[derive(Debug, Clone, PartialEq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Command {
    pub request_id: String,
    pub name: String,
    pub entity_id: String,
    pub service: String,
    pub data: Value,
}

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
pub enum NightMode {
    Auto,
    On,
    Off,
}

/// What the frame draws for one entity. `light` toggles. `dimmer` also slides.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum TileKind {
    Light,
    Dimmer,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Tile {
    pub entity_id: String,
    pub label: String,
    pub kind: TileKind,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Config {
    pub night_mode: NightMode,
    #[serde(default)]
    pub tiles: Vec<Tile>,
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
}

impl ErrorCode {
    /// The hub closes the frame socket after sending these.
    ///
    /// `malformed`, `unknown_type`, `unknown_command`, and `reserved_seq` stay open.
    pub fn closes_session(self) -> bool {
        matches!(
            self,
            Self::VersionMismatch | Self::InconsistentVersion | Self::WrongDirection | Self::SeqGap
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

#[derive(Debug, Clone, PartialEq)]
pub enum Message {
    Hello(Hello),
    Command(Command),
    Snapshot(Snapshot),
    EntityDelta(EntityDelta),
    Ack(Ack),
    Alert(Alert),
    Config(Config),
    Theme(Theme),
    Error(ErrorBody),
}

impl Message {
    pub fn type_name(&self) -> &'static str {
        match self {
            Self::Hello(_) => "hello",
            Self::Command(_) => "command",
            Self::Snapshot(_) => "snapshot",
            Self::EntityDelta(_) => "entity_delta",
            Self::Ack(_) => "ack",
            Self::Alert(_) => "alert",
            Self::Config(_) => "config",
            Self::Theme(_) => "theme",
            Self::Error(_) => "error",
        }
    }

    pub(crate) fn body_value(&self) -> Value {
        match self {
            Self::Hello(body) => as_json(body),
            Self::Command(body) => as_json(body),
            Self::Snapshot(body) => as_json(body),
            Self::EntityDelta(body) => as_json(body),
            Self::Ack(body) => as_json(body),
            Self::Alert(body) => as_json(body),
            Self::Config(body) => as_json(body),
            Self::Theme(body) => as_json(body),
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
    fn only_four_codes_close_the_session() {
        assert!(ErrorCode::VersionMismatch.closes_session());
        assert!(ErrorCode::InconsistentVersion.closes_session());
        assert!(ErrorCode::WrongDirection.closes_session());
        assert!(ErrorCode::SeqGap.closes_session());
        assert!(!ErrorCode::Malformed.closes_session());
        assert!(!ErrorCode::ReservedSeq.closes_session());
        assert!(!ErrorCode::UnknownType.closes_session());
        assert!(!ErrorCode::UnknownCommand.closes_session());
    }
}
