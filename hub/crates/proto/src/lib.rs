//! Wire envelopes. See `protocol/README.md` for the field rules.

#![forbid(unsafe_code)]

use serde::{Deserialize, Serialize};
use serde_json::Value;

/// Only version the scaffold defines.
pub const PROTOCOL_VERSION: u32 = 1;

/// One JSON message on the frame WebSocket.
///
/// `t` is the type, `v` is the protocol version, `seq` is the sender-local
/// counter. `body` is omitted when the message carries no payload.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct Envelope {
    pub t: String,
    pub v: u32,
    pub seq: u64,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub body: Option<Value>,
}

impl Envelope {
    pub fn new(t: impl Into<String>, seq: u64) -> Self {
        Self {
            t: t.into(),
            v: PROTOCOL_VERSION,
            seq,
            body: None,
        }
    }

    pub fn with_body(mut self, body: Value) -> Self {
        self.body = Some(body);
        self
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn roundtrip_keeps_type_version_and_seq() {
        let message = Envelope::new("hello", 1).with_body(serde_json::json!({ "from": "frame" }));
        let json = serde_json::to_string(&message).unwrap();
        let parsed: Envelope = serde_json::from_str(&json).unwrap();

        assert_eq!(parsed, message);
        assert!(json.contains(r#""t":"hello""#));
        assert!(json.contains(r#""v":1"#));
        assert!(json.contains(r#""seq":1"#));
    }

    #[test]
    fn rejects_a_message_without_seq() {
        let parsed = serde_json::from_str::<Envelope>(r#"{"t":"hello","v":1}"#);
        assert!(parsed.is_err());
    }
}
