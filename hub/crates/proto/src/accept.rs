use serde::de::DeserializeOwned;
use serde_json::Value;

use crate::envelope::{Decoded, Envelope};
use crate::messages::{
    Ack, Alert, Assistant, CalendarFeed, Command, Config, EntityState, ErrorBody, ErrorCode,
    Forecast, Hello, Message, Pair, PanelEvent, Theme, CALL_SERVICE,
};
use crate::PROTOCOL_VERSION;

/// Text of the hub's `version_mismatch` reply. The golden fixture uses this sentence.
pub const VERSION_MISMATCH_TEXT: &str = "unsupported protocol version";

const INCONSISTENT_VERSION_TEXT: &str = "hello protocol_version does not match envelope v";
const RESERVED_SEQ_TEXT: &str = "seq 0 is reserved";
const WRONG_DIRECTION_TEXT: &str = "message type is not allowed on this socket";

/// What the hub does with one inbound text frame. No socket is opened here.
#[derive(Debug, Clone, PartialEq)]
#[must_use]
pub enum Accept {
    /// The message is v1 and well formed. The hub may apply it.
    Message(Decoded),
    /// Do not apply the input. Send this envelope instead.
    Reject(Envelope),
}

struct Reason {
    code: ErrorCode,
    text: String,
    peer_v: Option<u32>,
}

impl Reason {
    fn malformed(text: impl Into<String>) -> Self {
        Self {
            code: ErrorCode::Malformed,
            text: text.into(),
            peer_v: None,
        }
    }
}

/// Parse one frame-to-hub message.
///
/// Hub-to-frame types are [`ErrorCode::WrongDirection`] even when the body is
/// junk. `outbound_seq` is the hub's next sequence number, used only when the
/// result is [`Accept::Reject`]. It starts at 1. `0` is a programming error.
/// Sequence gaps are a session concern ([`crate::SeqGate`]), not this function.
pub fn accept_inbound(raw: &str, outbound_seq: u64) -> Accept {
    assert!(outbound_seq >= 1, "outbound seq starts at 1");
    match prepare(raw) {
        Ok(envelope) => accept_envelope(envelope, outbound_seq),
        Err(reason) => reject(outbound_seq, reason),
    }
}

/// Structural decode of either direction. Fixture round-trips use this.
pub fn decode_message(raw: &str) -> Result<Decoded, String> {
    let envelope = prepare(raw).map_err(|reason| reason.text)?;
    if envelope.seq == 0 {
        return Err(RESERVED_SEQ_TEXT.to_string());
    }
    decode(envelope).map_err(|reason| reason.text)
}

fn accept_envelope(envelope: Envelope, outbound_seq: u64) -> Accept {
    if is_hub_to_frame(envelope.t.as_str()) {
        return reject(
            outbound_seq,
            Reason {
                code: ErrorCode::WrongDirection,
                text: WRONG_DIRECTION_TEXT.to_string(),
                peer_v: None,
            },
        );
    }
    if envelope.seq == 0 {
        return reject(
            outbound_seq,
            Reason {
                code: ErrorCode::ReservedSeq,
                text: RESERVED_SEQ_TEXT.to_string(),
                peer_v: None,
            },
        );
    }
    match decode(envelope) {
        Ok(decoded) => Accept::Message(decoded),
        Err(reason) => reject(outbound_seq, reason),
    }
}

fn prepare(raw: &str) -> Result<Envelope, Reason> {
    let value: Value = match serde_json::from_str(raw) {
        Ok(value) => value,
        Err(err) => return Err(Reason::malformed(err.to_string())),
    };
    if let Some(reason) = version_problem(&value) {
        return Err(reason);
    }
    serde_json::from_value(value).map_err(|err| Reason::malformed(err.to_string()))
}

fn is_hub_to_frame(message_type: &str) -> bool {
    matches!(
        message_type,
        "snapshot"
            | "entity_delta"
            | "ack"
            | "alert"
            | "config"
            | "theme"
            | "forecast"
            | "calendar"
            | "assistant"
            | "message_show"
            | "message_clear"
            | "play_sound"
            | "speak_start"
            | "speak_done"
            | "pairing_pending"
            | "pairing_failed"
            | "paired"
            | "pairing_expired"
            | "error"
    )
}

fn version_problem(value: &Value) -> Option<Reason> {
    let obj = value.as_object()?;
    let peer = obj.get("v")?;
    let mismatch = Reason {
        code: ErrorCode::VersionMismatch,
        text: VERSION_MISMATCH_TEXT.to_string(),
        peer_v: None,
    };
    match peer {
        Value::Number(number) => match number.as_u64() {
            Some(version) if version == u64::from(PROTOCOL_VERSION) => None,
            Some(version) => Some(Reason {
                peer_v: u32::try_from(version).ok(),
                ..mismatch
            }),
            None => Some(mismatch),
        },
        _ => Some(mismatch),
    }
}

fn reject(outbound_seq: u64, reason: Reason) -> Accept {
    let decoded = Decoded::error(
        outbound_seq,
        ErrorBody {
            code: reason.code,
            text: reason.text,
            peer_v: reason.peer_v,
        },
    );
    Accept::Reject(decoded.to_envelope())
}

fn decode(envelope: Envelope) -> Result<Decoded, Reason> {
    let Some(body) = envelope.body else {
        return Err(Reason::malformed(format!(
            "missing body for {}",
            envelope.t
        )));
    };
    deny_null_field(&body, null_fields(envelope.t.as_str()))?;
    if matches!(envelope.t.as_str(), "snapshot" | "entity_delta") {
        deny_nested_null(&body, "entities", "brightness")?;
        deny_nested_null(&body, "entities", "current_temperature")?;
        deny_nested_null(&body, "entities", "target_temperature")?;
        deny_nested_null(&body, "entities", "hvac_action")?;
        deny_nested_null(&body, "entities", "unit")?;
        deny_nested_null(&body, "entities", "device_class")?;
    }
    let message = match envelope.t.as_str() {
        "hello" => Message::Hello(parse(body)?),
        "command" => Message::Command(parse(body)?),
        "pair" => Message::Pair(parse(body)?),
        "pairing_pending" => Message::PairingPending(parse(body)?),
        "pairing_failed" => Message::PairingFailed(parse(body)?),
        "paired" => Message::Paired(parse(body)?),
        "pairing_expired" => Message::PairingExpired(parse(body)?),
        "snapshot" => Message::Snapshot(parse(body)?),
        "entity_delta" => Message::EntityDelta(parse(body)?),
        "ack" => Message::Ack(parse(body)?),
        "alert" => Message::Alert(parse(body)?),
        "config" => Message::Config(parse(body)?),
        "theme" => Message::Theme(parse(body)?),
        "forecast" => Message::Forecast(parse(body)?),
        "calendar" => Message::Calendar(parse(body)?),
        "assistant" => Message::Assistant(parse(body)?),
        "event" => Message::Event(parse(body)?),
        "message_show" => Message::MessageShow(parse(body)?),
        "message_clear" => Message::MessageClear(parse(body)?),
        "message_ack" => Message::MessageAck(parse(body)?),
        "play_sound" => Message::PlaySound(parse(body)?),
        "speak_start" => Message::SpeakStart(parse(body)?),
        "speak_done" => Message::SpeakDone(parse(body)?),
        "error" => Message::Error(parse(body)?),
        other => {
            return Err(Reason {
                code: ErrorCode::UnknownType,
                text: format!("unknown message type {other}"),
                peer_v: None,
            });
        }
    };
    validate(&message, envelope.v)?;
    Ok(Decoded {
        v: envelope.v,
        seq: envelope.seq,
        message,
    })
}

fn null_fields(message_type: &str) -> &'static [&'static str] {
    match message_type {
        "ack" => &["error"],
        "alert" => &["ttl_ms"],
        "assistant" => &["preset", "sequence", "look", "clock"],
        "message_show" => &["title", "show_ms", "eyes"],
        "config" => &["template", "profile"],
        "play_sound" => &["priority"],
        "speak_start" => &["text"],
        "hello" => &["features", "token"],
        "command" => &["confirm"],
        "error" => &["peer_v"],
        _ => &[],
    }
}

fn deny_nested_null(body: &Value, array: &str, field: &str) -> Result<(), Reason> {
    let Some(items) = body.get(array).and_then(Value::as_array) else {
        return Ok(());
    };
    for item in items {
        if matches!(item.get(field), Some(Value::Null)) {
            return Err(Reason::malformed(format!(
                "{field} must be omitted, not null"
            )));
        }
    }
    Ok(())
}

fn deny_null_field(body: &Value, fields: &[&str]) -> Result<(), Reason> {
    for field in fields {
        if matches!(body.get(*field), Some(Value::Null)) {
            return Err(Reason::malformed(format!(
                "{field} must be omitted, not null"
            )));
        }
    }
    Ok(())
}

fn parse<T: DeserializeOwned>(body: Value) -> Result<T, Reason> {
    serde_json::from_value(body).map_err(|err| Reason::malformed(err.to_string()))
}

fn validate(message: &Message, version: u32) -> Result<(), Reason> {
    match message {
        Message::Hello(hello) => validate_hello(hello, version),
        Message::Command(command) => validate_command(command),
        Message::Pair(pair) => validate_pair(pair),
        Message::PairingPending(pending) => {
            if pending.expires_in_s == 0 {
                return Err(Reason::malformed("expires_in_s must be positive"));
            }
            Ok(())
        }
        Message::PairingFailed(failed) => {
            nonempty("reason", &failed.reason)?;
            Ok(())
        }
        Message::Paired(paired) => nonempty("token", &paired.token),
        Message::PairingExpired(_) => Ok(()),
        Message::Snapshot(snapshot) => {
            validate_entities(&snapshot.entities)?;
            nonempty("layout.id", &snapshot.layout.id)
        }
        Message::EntityDelta(delta) => validate_entities(&delta.entities),
        Message::Ack(ack) => validate_ack(ack),
        Message::Alert(alert) => validate_alert(alert),
        Message::Config(config) => validate_config(config),
        Message::Theme(theme) => validate_theme(theme),
        Message::Forecast(forecast) => validate_forecast(forecast),
        Message::Calendar(calendar) => validate_calendar(calendar),
        Message::Assistant(assistant) => validate_assistant(assistant),
        Message::Event(event) => validate_event(event),
        Message::MessageShow(show) => validate_message_show(show),
        Message::MessageClear(clear) => nonempty("id", &clear.id),
        Message::MessageAck(ack) => nonempty("id", &ack.id),
        Message::PlaySound(sound) => {
            nonempty("sound", &sound.sound)?;
            if sound.sound.chars().count() > 64 {
                return Err(Reason::malformed("sound id is too long"));
            }
            Ok(())
        }
        Message::SpeakStart(start) => {
            if let Some(text) = &start.text {
                if text.chars().count() > 4096 {
                    return Err(Reason::malformed("text is too long"));
                }
            }
            Ok(())
        }
        Message::SpeakDone(_) => Ok(()),
        Message::Error(error) => nonempty("text", &error.text),
    }
}

fn validate_hello(hello: &Hello, version: u32) -> Result<(), Reason> {
    nonempty("frame_id", &hello.frame_id)?;
    if hello.frame_id.chars().count() > 64 {
        return Err(Reason::malformed("frame_id is too long"));
    }
    nonempty("app_version", &hello.app_version)?;
    if hello.screen.width == 0 || hello.screen.height == 0 {
        return Err(Reason::malformed("screen size must be positive"));
    }
    validate_features(&hello.features)?;
    if let Some(token) = &hello.token {
        if token.is_empty() || token.chars().count() > 128 {
            return Err(Reason::malformed("token must be 1..=128 characters"));
        }
    }
    if hello.protocol_version != version {
        return Err(Reason {
            code: ErrorCode::InconsistentVersion,
            text: INCONSISTENT_VERSION_TEXT.to_string(),
            peer_v: Some(hello.protocol_version),
        });
    }
    Ok(())
}

const MAX_FEATURES: usize = 32;

fn validate_features(features: &[String]) -> Result<(), Reason> {
    if features.len() > MAX_FEATURES {
        return Err(Reason::malformed("too many features"));
    }
    for (index, feature) in features.iter().enumerate() {
        nonempty("features", feature)?;
        if features[..index].contains(feature) {
            return Err(Reason::malformed(format!(
                "feature {feature} is listed twice"
            )));
        }
    }
    Ok(())
}

fn validate_command(command: &Command) -> Result<(), Reason> {
    nonempty("request_id", &command.request_id)?;
    nonempty("entity_id", &command.entity_id)?;
    nonempty("service", &command.service)?;
    if command.name != CALL_SERVICE {
        return Err(Reason {
            code: ErrorCode::UnknownCommand,
            text: format!("unknown command {}", command.name),
            peer_v: None,
        });
    }
    if !command.data.is_object() {
        return Err(Reason::malformed("command data must be an object"));
    }
    Ok(())
}

fn validate_pair(pair: &Pair) -> Result<(), Reason> {
    if pair.code.is_empty()
        || pair.code.chars().count() > 8
        || !pair.code.chars().all(|c| c.is_ascii_digit())
    {
        return Err(Reason::malformed(
            "code must be 1..=8 ASCII digits (the hub issues 6)",
        ));
    }
    Ok(())
}

fn validate_entities(entities: &[EntityState]) -> Result<(), Reason> {
    for entity in entities {
        nonempty("id", &entity.id)?;
        nonempty("name", &entity.name)?;
    }
    Ok(())
}

fn validate_ack(ack: &Ack) -> Result<(), Reason> {
    nonempty("request_id", &ack.request_id)?;
    match (ack.ok, ack.error.as_deref()) {
        (true, None) => Ok(()),
        (false, Some(text)) if !text.is_empty() => Ok(()),
        (true, Some(_)) => Err(Reason::malformed(
            "ack error must be omitted when ok is true",
        )),
        (false, _) => Err(Reason::malformed("ack error is required when ok is false")),
    }
}

fn validate_alert(alert: &Alert) -> Result<(), Reason> {
    nonempty("title", &alert.title)?;
    nonempty("text", &alert.text)
}

fn validate_config(config: &Config) -> Result<(), Reason> {
    if let Some(profile) = &config.profile {
        nonempty("profile", profile)?;
    }
    if let Some(template) = &config.template {
        template.validate().map_err(Reason::malformed)?;
    }
    Ok(())
}

fn validate_forecast(forecast: &Forecast) -> Result<(), Reason> {
    for report in &forecast.reports {
        nonempty("entity_id", &report.entity_id)?;
        for slot in report.daily.iter().chain(report.hourly.iter()) {
            nonempty("at", &slot.at)?;
        }
    }
    Ok(())
}

fn validate_calendar(calendar: &CalendarFeed) -> Result<(), Reason> {
    for event in &calendar.events {
        nonempty("entity_id", &event.entity_id)?;
        nonempty("summary", &event.summary)?;
        if event.end_ms < event.start_ms {
            return Err(Reason::malformed("calendar event ends before it starts"));
        }
    }
    Ok(())
}

fn validate_assistant(assistant: &Assistant) -> Result<(), Reason> {
    if let Some(preset) = &assistant.preset {
        nonempty("preset", preset)?;
    }
    if let Some(sequence) = &assistant.sequence {
        nonempty("sequence", sequence)?;
    }
    if let Some(look) = &assistant.look {
        unit_coord("look.x", look.x)?;
        unit_coord("look.y", look.y)?;
    }
    if assistant.preset.is_none()
        && assistant.sequence.is_none()
        && assistant.look.is_none()
        && assistant.clock.is_none()
    {
        return Err(Reason::malformed(
            "assistant needs preset, sequence, look, or clock",
        ));
    }
    Ok(())
}

fn validate_message_show(show: &crate::messages::MessageShow) -> Result<(), Reason> {
    nonempty("id", &show.id)?;
    nonempty("text", &show.text)?;
    nonempty("sender", &show.sender)?;
    if let Some(title) = &show.title {
        nonempty("title", title)?;
    }
    if let Some(eyes) = &show.eyes {
        nonempty("eyes", eyes)?;
    }
    Ok(())
}

fn validate_event(event: &PanelEvent) -> Result<(), Reason> {
    if event.name != "tap" {
        return Err(Reason::malformed(format!(
            "unknown event name {}",
            event.name
        )));
    }
    nonempty("widget_id", &event.widget_id)
}

fn unit_coord(field: &str, value: f64) -> Result<(), Reason> {
    if value.is_finite() && (0.0..=1.0).contains(&value) {
        Ok(())
    } else {
        Err(Reason::malformed(format!(
            "{field} must be between 0 and 1"
        )))
    }
}

fn validate_theme(theme: &Theme) -> Result<(), Reason> {
    nonempty("id", &theme.id)?;
    hex_color("background", &theme.background)?;
    hex_color("foreground", &theme.foreground)?;
    hex_color("accent", &theme.accent)
}

fn nonempty(field: &str, value: &str) -> Result<(), Reason> {
    if value.is_empty() {
        Err(Reason::malformed(format!("{field} is empty")))
    } else {
        Ok(())
    }
}

fn hex_color(field: &str, value: &str) -> Result<(), Reason> {
    let Some(hex) = value.strip_prefix('#') else {
        return Err(Reason::malformed(format!(
            "{field} must be a #rrggbb color"
        )));
    };
    if hex.len() == 6 && hex.chars().all(|c| c.is_ascii_hexdigit()) {
        Ok(())
    } else {
        Err(Reason::malformed(format!(
            "{field} must be a #rrggbb color"
        )))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn hello(version: u32, seq: u64, protocol_version: u32) -> String {
        json!({
            "t": "hello",
            "v": version,
            "seq": seq,
            "body": {
                "frame_id": "panel-kitchen",
                "app_version": "0.1.0",
                "protocol_version": protocol_version,
                "screen": { "width": 1280, "height": 800 }
            }
        })
        .to_string()
    }

    fn reject_body(accept: Accept) -> Value {
        match accept {
            Accept::Reject(envelope) => envelope.body.expect("error body"),
            Accept::Message(_) => panic!("expected a reject"),
        }
    }

    #[test]
    fn version_mismatch_ignores_the_body() {
        let accept = accept_inbound(r#"{"t":"hello","v":2,"seq":1}"#, 1);
        let body = reject_body(accept);
        assert_eq!(body["code"], "version_mismatch");
        assert_eq!(body["text"], VERSION_MISMATCH_TEXT);
        assert_eq!(body["peer_v"], 2);
    }

    #[test]
    fn fractional_version_has_no_peer_v() {
        let body = reject_body(accept_inbound(r#"{"v":1.5}"#, 1));
        assert_eq!(body["code"], "version_mismatch");
        assert!(body.get("peer_v").is_none());
    }

    #[test]
    fn reserved_seq_is_rejected() {
        let body = reject_body(accept_inbound(&hello(1, 0, 1), 4));
        assert_eq!(body["code"], "reserved_seq");
    }

    #[test]
    fn hello_body_version_must_match_the_envelope() {
        let body = reject_body(accept_inbound(&hello(1, 1, 2), 1));
        assert_eq!(body["code"], "inconsistent_version");
        assert_eq!(body["peer_v"], 2);
    }

    fn hello_with_features(features: &str) -> String {
        format!(
            r#"{{"t":"hello","v":1,"seq":1,"body":{{"frame_id":"a","app_version":"1","protocol_version":1,"screen":{{"width":1,"height":1}},"features":{features}}}}}"#
        )
    }

    #[test]
    fn hello_features_are_optional_unique_and_nonempty() {
        let Accept::Message(decoded) =
            accept_inbound(&hello_with_features(r#"["layout_profile","sparkles"]"#), 1)
        else {
            panic!("rejected");
        };
        let Message::Hello(hello) = decoded.message else {
            panic!("not a hello");
        };
        assert!(hello.has_feature("layout_profile"));
        assert!(!hello.has_feature("audio_in"));
        for bad in [r#"["a","a"]"#, r#"[""]"#, r#""layout_profile""#, "null"] {
            let body = reject_body(accept_inbound(&hello_with_features(bad), 1));
            assert_eq!(body["code"], "malformed", "{bad}");
        }
        let many = format!(
            "[{}]",
            (0..33)
                .map(|n| format!("\"f{n}\""))
                .collect::<Vec<_>>()
                .join(",")
        );
        let body = reject_body(accept_inbound(&hello_with_features(&many), 1));
        assert_eq!(body["code"], "malformed");
    }

    #[test]
    fn hub_to_frame_is_wrong_direction_before_the_body() {
        let raw = r#"{"t":"snapshot","v":1,"seq":1,"body":"nope"}"#;
        let body = reject_body(accept_inbound(raw, 1));
        assert_eq!(body["code"], "wrong_direction");
        assert_eq!(body["text"], WRONG_DIRECTION_TEXT);
    }

    #[test]
    fn direction_is_checked_before_reserved_seq() {
        let raw = r#"{"t":"ack","v":1,"seq":0}"#;
        let body = reject_body(accept_inbound(raw, 1));
        assert_eq!(body["code"], "wrong_direction");
    }

    #[test]
    fn unknown_command_is_rejected() {
        let raw = r#"{"t":"command","v":1,"seq":1,"body":{"request_id":"req-1","name":"explode","entity_id":"light.kitchen","service":"light.turn_on","data":{}}}"#;
        let body = reject_body(accept_inbound(raw, 1));
        assert_eq!(body["code"], "unknown_command");
    }
}
