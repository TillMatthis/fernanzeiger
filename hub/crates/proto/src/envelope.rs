use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::messages::Message;
use crate::PROTOCOL_VERSION;

/// One JSON object on the frame socket.
///
/// `body` is omitted only when a message has no payload. Every v1 type has one.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Envelope {
    pub t: String,
    pub v: u32,
    pub seq: u64,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub body: Option<Value>,
}

/// A v1 message after the envelope checks have passed.
#[derive(Debug, Clone, PartialEq)]
pub struct Decoded {
    pub v: u32,
    pub seq: u64,
    pub message: Message,
}

impl Decoded {
    pub fn to_envelope(&self) -> Envelope {
        Envelope {
            t: self.message.type_name().to_string(),
            v: self.v,
            seq: self.seq,
            body: Some(self.message.body_value()),
        }
    }

    pub(crate) fn error(seq: u64, body: crate::messages::ErrorBody) -> Self {
        Self {
            v: PROTOCOL_VERSION,
            seq,
            message: Message::Error(body),
        }
    }
}
