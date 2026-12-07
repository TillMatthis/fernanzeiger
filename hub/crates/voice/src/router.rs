//! `Router` port: Needle suggestions + confidence gate + critical-action confirm.
//!
//! See `docs/voice-plan.md` Schritt 5. Needle never calls HA; the hub executes
//! after this gate (HouseBrain / ChatBrain).

use std::fmt;

use crate::tools::ToolCall;

/// Spoken when Needle returns nothing usable.
pub const CANNOT_DE: &str = "Das kann ich nicht";

/// Confidence ≥ this → execute (unless critical / ungrounded).
pub const CONFIDENCE_HIGH: f32 = 0.70;
/// Confidence ≥ this (and &lt; high) → ask once.
pub const CONFIDENCE_MEDIUM: f32 = 0.35;

/// One utterance handed to a [`RouterEngine`].
#[derive(Debug, Clone, Copy)]
pub struct RouterRequest<'a> {
    pub text: &'a str,
}

/// Tool-call proposal from the router (Needle).
#[derive(Debug, Clone, PartialEq)]
pub struct RouterSuggestion {
    pub calls: Vec<ToolCall>,
    pub confidence: f32,
    /// Engine grounding check passed (no invented args / negation).
    pub grounded: bool,
    pub reasoning: Option<String>,
}

impl RouterSuggestion {
    pub fn primary_call(&self) -> Option<&ToolCall> {
        self.calls.first()
    }

    pub fn empty() -> Self {
        Self {
            calls: Vec::new(),
            confidence: 0.0,
            grounded: true,
            reasoning: None,
        }
    }
}

/// Failure from a [`RouterEngine`].
#[derive(Debug)]
pub enum RouterError {
    Engine(String),
    Unavailable(String),
}

impl fmt::Display for RouterError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Engine(text) => write!(f, "router engine: {text}"),
            Self::Unavailable(text) => write!(f, "router unavailable: {text}"),
        }
    }
}

impl std::error::Error for RouterError {}

/// Swap-out local router (Needle FFI today).
///
/// Engines may be process-global and non-thread-safe; serialise access like STT.
pub trait RouterEngine: Send {
    fn name(&self) -> &'static str;

    /// Propose tool calls for one house utterance (after HA miss).
    fn route(&mut self, request: RouterRequest<'_>) -> Result<RouterSuggestion, RouterError>;
}

/// Placeholder when Needle weights are unset (type parameter for `Option<&mut _>`).
#[derive(Debug, Default)]
pub struct NullRouter;

impl RouterEngine for NullRouter {
    fn name(&self) -> &'static str {
        "null"
    }

    fn route(&mut self, _: RouterRequest<'_>) -> Result<RouterSuggestion, RouterError> {
        Err(RouterError::Unavailable("needle not configured".into()))
    }
}

/// Confidence band from the plan (hoch / mittel / leer).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ConfidenceBand {
    High,
    Medium,
    Empty,
}

pub fn confidence_band(confidence: f32) -> ConfidenceBand {
    if confidence >= CONFIDENCE_HIGH {
        ConfidenceBand::High
    } else if confidence >= CONFIDENCE_MEDIUM {
        ConfidenceBand::Medium
    } else {
        ConfidenceBand::Empty
    }
}

/// Gate decision before the hub executes anything.
#[derive(Debug, Clone, PartialEq)]
pub enum GateDecision {
    /// Run the tool now (HouseBrain / ChatBrain).
    Execute(ToolCall),
    /// Speak `prompt` and wait for a yes/no turn (Session holds the call).
    Confirm { call: ToolCall, prompt: String },
    /// Speak `speech` and do nothing.
    Reject { speech: String },
}

/// Critical domains / tools always need a confirm, regardless of confidence.
pub fn is_critical_call(call: &ToolCall) -> bool {
    if matches!(
        call.name.as_str(),
        "lock_set" | "garage_set" | "alarm_set" | "vehicle_set"
    ) {
        return true;
    }
    if let Some(entity_id) = call.entity_id() {
        if is_critical_entity_id(entity_id) {
            return true;
        }
    }
    // Cover named like a garage, or explicit garage flag.
    if call.name == "cover_set" {
        let blob = format!(
            "{} {}",
            call.entity_id().unwrap_or(""),
            call.room().unwrap_or("")
        )
        .to_lowercase();
        if blob.contains("garage") || blob.contains("tor") {
            return true;
        }
        if call
            .arguments
            .get("device_class")
            .and_then(|v| v.as_str())
            .is_some_and(|c| c.eq_ignore_ascii_case("garage"))
        {
            return true;
        }
    }
    false
}

pub fn is_critical_entity_id(entity_id: &str) -> bool {
    let id = entity_id.trim().to_ascii_lowercase();
    id.starts_with("lock.")
        || id.starts_with("alarm_control_panel.")
        || id.contains("garage")
        || id.starts_with("cover.garage")
        || id.contains("auto.")
        || id.contains("fahrzeug")
}

/// Apply confidence + critical-action safety rule.
pub fn apply_gate(suggestion: &RouterSuggestion) -> GateDecision {
    let Some(call) = suggestion.primary_call().cloned() else {
        return GateDecision::Reject {
            speech: CANNOT_DE.to_string(),
        };
    };
    let band = confidence_band(suggestion.confidence);
    if band == ConfidenceBand::Empty {
        return GateDecision::Reject {
            speech: CANNOT_DE.to_string(),
        };
    }
    let critical = is_critical_call(&call);
    if critical {
        return GateDecision::Confirm {
            prompt: format!("Sicher? Soll ich {}?", call.confirm_label()),
            call,
        };
    }
    if band == ConfidenceBand::High && suggestion.grounded {
        return GateDecision::Execute(call);
    }
    // Medium confidence, or high but ungrounded → ask once.
    GateDecision::Confirm {
        prompt: format!("Meinst du {}?", call.confirm_label()),
        call,
    }
}

/// Affirmative German replies to a confirmation prompt.
pub fn is_affirmative(text: &str) -> bool {
    let t = normalize_reply(text);
    matches!(
        t.as_str(),
        "ja" | "ja bitte"
            | "jap"
            | "jo"
            | "genau"
            | "stimmt"
            | "richtig"
            | "mach"
            | "mach das"
            | "ja mach"
            | "bitte"
            | "ok"
            | "okay"
            | "sicher"
            | "ja sicher"
    ) || t.starts_with("ja ")
        || t.starts_with("ja,")
}

/// Negative German replies.
pub fn is_negative(text: &str) -> bool {
    let t = normalize_reply(text);
    matches!(
        t.as_str(),
        "nein"
            | "nö"
            | "nee"
            | "abbrechen"
            | "stopp"
            | "stop"
            | "doch nicht"
            | "lieber nicht"
            | "ne"
    ) || t.starts_with("nein ")
        || t.starts_with("nein,")
}

fn normalize_reply(text: &str) -> String {
    text.trim().trim_end_matches(['.', '!', '?']).to_lowercase()
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn light_call() -> ToolCall {
        ToolCall::new(
            "light_set",
            json!({"entity_id": "light.kueche", "room": "Küche", "on": true}),
        )
    }

    #[test]
    fn high_grounded_executes() {
        let decision = apply_gate(&RouterSuggestion {
            calls: vec![light_call()],
            confidence: 0.95,
            grounded: true,
            reasoning: None,
        });
        assert!(matches!(decision, GateDecision::Execute(_)));
    }

    #[test]
    fn medium_asks() {
        let decision = apply_gate(&RouterSuggestion {
            calls: vec![light_call()],
            confidence: 0.5,
            grounded: true,
            reasoning: None,
        });
        match decision {
            GateDecision::Confirm { prompt, .. } => {
                assert!(prompt.contains("Meinst du"));
                assert!(prompt.contains("Küche") || prompt.contains("Licht"));
            }
            other => panic!("expected confirm, got {other:?}"),
        }
    }

    #[test]
    fn empty_rejects() {
        let decision = apply_gate(&RouterSuggestion::empty());
        assert_eq!(
            decision,
            GateDecision::Reject {
                speech: CANNOT_DE.into()
            }
        );
    }

    #[test]
    fn critical_lock_always_confirms() {
        let decision = apply_gate(&RouterSuggestion {
            calls: vec![ToolCall::new(
                "lock_set",
                json!({"entity_id": "lock.haustuer", "locked": false}),
            )],
            confidence: 1.0,
            grounded: true,
            reasoning: None,
        });
        match decision {
            GateDecision::Confirm { prompt, .. } => assert!(prompt.starts_with("Sicher?")),
            other => panic!("expected critical confirm, got {other:?}"),
        }
    }

    #[test]
    fn garage_cover_is_critical() {
        let call = ToolCall::new(
            "cover_set",
            json!({"entity_id": "cover.garage", "action": "open"}),
        );
        assert!(is_critical_call(&call));
    }

    #[test]
    fn yes_no_helpers() {
        assert!(is_affirmative("Ja!"));
        assert!(is_affirmative("genau"));
        assert!(is_negative("Nein"));
        assert!(is_negative("doch nicht"));
        assert!(!is_affirmative("vielleicht"));
    }
}
