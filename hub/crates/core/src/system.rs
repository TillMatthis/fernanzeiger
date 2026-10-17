//! Shared checks for the HTTP API and the later MCP tools.

use serde_json::Value;

/// Where an assistant cue is sent.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum FrameTarget {
    All,
    One(String),
}

/// Normalized pair position, 0–1, matching the rig's `pairX` / `pairY`.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct LookAt {
    pub x: f64,
    pub y: f64,
}

/// Template and runtime clock choice. `auto` follows the preset.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ClockChoice {
    Auto,
    Large,
    Small,
    Hidden,
}

impl ClockChoice {
    pub fn as_wire(self) -> &'static str {
        match self {
            Self::Auto => "auto",
            Self::Large => "large",
            Self::Small => "small",
            Self::Hidden => "hidden",
        }
    }

    fn parse(value: &str) -> Option<Self> {
        match value {
            "auto" => Some(Self::Auto),
            "large" => Some(Self::Large),
            "small" => Some(Self::Small),
            "hidden" => Some(Self::Hidden),
            _ => None,
        }
    }
}

/// One assistant call after the JSON checks.
#[derive(Debug, Clone, PartialEq)]
pub struct AssistantRequest {
    pub target: FrameTarget,
    pub preset: Option<String>,
    pub sequence: Option<String>,
    pub look: Option<LookAt>,
    pub clock: Option<ClockChoice>,
}

/// `Authorization: Bearer <token>`. Empty expected tokens never match.
pub fn bearer_matches(expected: &str, authorization: Option<&str>) -> bool {
    if expected.is_empty() {
        return false;
    }
    let Some(header) = authorization else {
        return false;
    };
    let Some(presented) = header.strip_prefix("Bearer ") else {
        return false;
    };
    if presented.len() != expected.len() {
        return false;
    }
    let mut diff = 0u8;
    for (left, right) in expected.bytes().zip(presented.bytes()) {
        diff |= left ^ right;
    }
    diff == 0
}

/// Parse `POST /api/v1/assistant`. Unknown fields are rejected.
pub fn parse_assistant_request(value: &Value) -> Result<AssistantRequest, String> {
    let obj = value
        .as_object()
        .ok_or_else(|| "body must be an object".to_string())?;
    for key in obj.keys() {
        if !matches!(
            key.as_str(),
            "frame" | "preset" | "sequence" | "look" | "clock"
        ) {
            return Err(format!("unknown field {key}"));
        }
    }
    let target = match obj.get("frame") {
        None => FrameTarget::All,
        Some(Value::String(frame)) if frame == "all" => FrameTarget::All,
        Some(Value::String(frame)) if !frame.is_empty() => FrameTarget::One(frame.clone()),
        Some(Value::String(_)) => return Err("frame is empty".to_string()),
        Some(_) => return Err("frame must be a string".to_string()),
    };
    let preset = optional_text(obj.get("preset"), "preset")?;
    let sequence = optional_text(obj.get("sequence"), "sequence")?;
    let look = optional_look(obj.get("look"))?;
    let clock = match obj.get("clock") {
        None => None,
        Some(Value::String(value)) => {
            Some(ClockChoice::parse(value).ok_or_else(|| format!("unknown clock {value}"))?)
        }
        Some(_) => return Err("clock must be a string".to_string()),
    };
    if preset.is_none() && sequence.is_none() && look.is_none() && clock.is_none() {
        return Err("assistant needs preset, sequence, look, or clock".to_string());
    }
    Ok(AssistantRequest {
        target,
        preset,
        sequence,
        look,
        clock,
    })
}

fn optional_text(value: Option<&Value>, field: &str) -> Result<Option<String>, String> {
    match value {
        None => Ok(None),
        Some(Value::String(text)) if !text.is_empty() => Ok(Some(text.clone())),
        Some(Value::String(_)) => Err(format!("{field} is empty")),
        Some(_) => Err(format!("{field} must be a string")),
    }
}

fn optional_look(value: Option<&Value>) -> Result<Option<LookAt>, String> {
    let Some(value) = value else {
        return Ok(None);
    };
    let obj = value
        .as_object()
        .ok_or_else(|| "look must be an object".to_string())?;
    for key in obj.keys() {
        if key != "x" && key != "y" {
            return Err(format!("unknown look field {key}"));
        }
    }
    let x = unit(obj.get("x"), "look.x")?;
    let y = unit(obj.get("y"), "look.y")?;
    Ok(Some(LookAt { x, y }))
}

fn unit(value: Option<&Value>, field: &str) -> Result<f64, String> {
    let number = value
        .and_then(Value::as_f64)
        .ok_or_else(|| format!("{field} must be a number"))?;
    if number.is_finite() && (0.0..=1.0).contains(&number) {
        Ok(number)
    } else {
        Err(format!("{field} must be between 0 and 1"))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn bearer_requires_the_exact_token() {
        assert!(bearer_matches("secret", Some("Bearer secret")));
        assert!(!bearer_matches("secret", Some("Bearer secreT")));
        assert!(!bearer_matches("secret", Some("secret")));
        assert!(!bearer_matches("secret", None));
        assert!(!bearer_matches("", Some("Bearer ")));
        assert!(!bearer_matches("secret", Some("Bearer secret-extra")));
    }

    #[test]
    fn assistant_request_defaults_to_every_frame() {
        let request = parse_assistant_request(&json!({"preset": "freut_sich"})).unwrap();
        assert_eq!(request.target, FrameTarget::All);
        assert_eq!(request.preset.as_deref(), Some("freut_sich"));
        assert!(request.look.is_none());
    }

    #[test]
    fn assistant_request_rejects_an_empty_body_and_a_bad_look() {
        assert!(parse_assistant_request(&json!({})).is_err());
        assert!(parse_assistant_request(&json!({"look": {"x": 1.2, "y": 0.2}})).is_err());
        assert!(parse_assistant_request(&json!({"clock": "dim"})).is_err());
        let request = parse_assistant_request(&json!({
            "frame": "kueche-flur",
            "look": {"x": 0.5, "y": 0.25},
            "clock": "small"
        }))
        .unwrap();
        assert_eq!(request.target, FrameTarget::One("kueche-flur".to_string()));
        assert_eq!(request.clock, Some(ClockChoice::Small));
        assert_eq!(request.look.unwrap().y, 0.25);
    }
}
