//! `HouseBrain` port: Home Assistant Assist via `conversation/process`.
//!
//! Step 3 of `docs/voice-plan.md`: distinguish HA **success** from Assist **miss**
//! (`no_intent_match`, `no_valid_targets`) so later routing can send misses to Needle.
//!
//! The hub never sends audio to HA — only text. Concrete transport lives in
//! `fernanzeiger-ha` (`HaHandle::conversation_response`); this module owns the
//! outcome types and response classification.

use std::fmt;

use serde_json::Value;

/// Assist miss codes that mean "HA did not handle this; try Needle next".
///
/// From Home Assistant `IntentResponseErrorCode` / Conversation API.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum HouseMissCode {
    /// Input matched no intent.
    NoIntentMatch,
    /// Intent matched, but no valid area / device / entity.
    NoValidTargets,
}

impl HouseMissCode {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::NoIntentMatch => "no_intent_match",
            Self::NoValidTargets => "no_valid_targets",
        }
    }

    pub fn parse(code: &str) -> Option<Self> {
        match code {
            "no_intent_match" => Some(Self::NoIntentMatch),
            "no_valid_targets" => Some(Self::NoValidTargets),
            _ => None,
        }
    }
}

impl fmt::Display for HouseMissCode {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.as_str())
    }
}

/// Outcome of one [`HouseBrain`] turn against HA Assist.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum HouseOutcome {
    /// `response_type` was `action_done` or `query_answer`.
    Success { speech: String },
    /// Explicit Assist miss — eligible for Needle (Step 5).
    Miss {
        code: HouseMissCode,
        speech: String,
    },
    /// Assist error that is **not** a routing miss (`failed_to_handle`, `unknown`, …).
    Failed { code: String, speech: String },
}

impl HouseOutcome {
    pub fn speech(&self) -> &str {
        match self {
            Self::Success { speech } | Self::Miss { speech, .. } | Self::Failed { speech, .. } => {
                speech
            }
        }
    }

    /// HA understood and answered or acted.
    pub fn is_success(&self) -> bool {
        matches!(self, Self::Success { .. })
    }

    /// HA miss codes from the plan (`no_intent_match` / `no_valid_targets`).
    pub fn is_miss(&self) -> bool {
        matches!(self, Self::Miss { .. })
    }
}

/// Transport / shape failures outside a classified Assist response.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum HouseError {
    /// Socket down, timeout, auth, or HA `success: false`.
    Transport(String),
    /// Response JSON missing or unexpected `response_type`.
    InvalidResponse(String),
}

impl fmt::Display for HouseError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Transport(text) => write!(f, "house transport: {text}"),
            Self::InvalidResponse(text) => write!(f, "house response: {text}"),
        }
    }
}

impl std::error::Error for HouseError {}

/// Port name for logs / diagnostics (HA Assist today; tool paths later).
pub trait HouseBrain: Send {
    fn name(&self) -> &'static str;
}

/// Classify a HA `conversation/process` `result.response` object.
///
/// Expects the object that contains `response_type`, `speech`, and `data` — not
/// the outer websocket `result` envelope.
pub fn classify_conversation_response(response: &Value) -> Result<HouseOutcome, HouseError> {
    let speech = speech_from_response(response);
    let response_type = response
        .get("response_type")
        .and_then(Value::as_str)
        .unwrap_or("");

    match response_type {
        "action_done" | "query_answer" => Ok(HouseOutcome::Success { speech }),
        "error" => {
            let code = response
                .get("data")
                .and_then(|data| data.get("code"))
                .and_then(Value::as_str)
                .unwrap_or("unknown");
            if let Some(miss) = HouseMissCode::parse(code) {
                Ok(HouseOutcome::Miss {
                    code: miss,
                    speech,
                })
            } else {
                Ok(HouseOutcome::Failed {
                    code: code.to_string(),
                    speech,
                })
            }
        }
        "" => Err(HouseError::InvalidResponse(
            "missing response_type".into(),
        )),
        other => Err(HouseError::InvalidResponse(format!(
            "unknown response_type `{other}`"
        ))),
    }
}

/// Plain speech from a conversation `response` object.
pub fn speech_from_response(response: &Value) -> String {
    response
        .get("speech")
        .and_then(|speech| speech.get("plain"))
        .and_then(|plain| plain.get("speech"))
        .and_then(Value::as_str)
        .map(str::trim)
        .filter(|text| !text.is_empty())
        .unwrap_or("")
        .to_string()
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn action_done_is_success() {
        let response = json!({
            "response_type": "action_done",
            "speech": { "plain": { "speech": " Okay, Licht ist aus " } },
            "data": { "success": [], "failed": [] }
        });
        assert_eq!(
            classify_conversation_response(&response).unwrap(),
            HouseOutcome::Success {
                speech: "Okay, Licht ist aus".into()
            }
        );
    }

    #[test]
    fn query_answer_is_success() {
        let response = json!({
            "response_type": "query_answer",
            "speech": { "plain": { "speech": "Die Küche ist warm" } },
            "data": { "success": [], "failed": [] }
        });
        let outcome = classify_conversation_response(&response).unwrap();
        assert!(outcome.is_success());
        assert!(!outcome.is_miss());
        assert_eq!(outcome.speech(), "Die Küche ist warm");
    }

    #[test]
    fn no_intent_match_is_miss() {
        let response = json!({
            "response_type": "error",
            "data": { "code": "no_intent_match" },
            "speech": { "plain": { "speech": "Entschuldigung, das habe ich nicht verstanden" } }
        });
        assert_eq!(
            classify_conversation_response(&response).unwrap(),
            HouseOutcome::Miss {
                code: HouseMissCode::NoIntentMatch,
                speech: "Entschuldigung, das habe ich nicht verstanden".into()
            }
        );
    }

    #[test]
    fn no_valid_targets_is_miss() {
        let response = json!({
            "response_type": "error",
            "data": { "code": "no_valid_targets" },
            "speech": { "plain": { "speech": "Kein Gerät gefunden" } }
        });
        let outcome = classify_conversation_response(&response).unwrap();
        assert!(outcome.is_miss());
        assert!(!outcome.is_success());
        assert_eq!(
            outcome,
            HouseOutcome::Miss {
                code: HouseMissCode::NoValidTargets,
                speech: "Kein Gerät gefunden".into()
            }
        );
    }

    #[test]
    fn failed_to_handle_is_failed_not_miss() {
        let response = json!({
            "response_type": "error",
            "data": { "code": "failed_to_handle" },
            "speech": { "plain": { "speech": "Das hat nicht geklappt" } }
        });
        assert_eq!(
            classify_conversation_response(&response).unwrap(),
            HouseOutcome::Failed {
                code: "failed_to_handle".into(),
                speech: "Das hat nicht geklappt".into()
            }
        );
    }

    #[test]
    fn missing_response_type_is_error() {
        let err = classify_conversation_response(&json!({})).unwrap_err();
        assert!(matches!(err, HouseError::InvalidResponse(_)));
    }
}
