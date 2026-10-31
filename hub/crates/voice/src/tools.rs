//! Needle tool schema from Home Assistant entities, with auto-refresh.
//!
//! Plan tools: `light_set`, `cover_set`, `climate_set`, `scene_activate`, `ask_chat`
//! (plus `lock_set` when locks exist). Devices/rooms become enum values in the schema.

use std::collections::BTreeSet;
use std::sync::{Arc, RwLock};

use serde_json::{json, Value};

/// One tool call the router proposed (or Session is holding for confirmation).
#[derive(Debug, Clone, PartialEq)]
pub struct ToolCall {
    pub name: String,
    pub arguments: Value,
}

impl ToolCall {
    pub fn new(name: impl Into<String>, arguments: Value) -> Self {
        Self {
            name: name.into(),
            arguments,
        }
    }

    pub fn entity_id(&self) -> Option<&str> {
        self.arguments
            .get("entity_id")
            .and_then(Value::as_str)
            .or_else(|| self.arguments.get("entity").and_then(Value::as_str))
    }

    pub fn room(&self) -> Option<&str> {
        self.arguments.get("room").and_then(Value::as_str)
    }

    /// Short German description for confirmation prompts.
    pub fn confirm_label(&self) -> String {
        match self.name.as_str() {
            "light_set" => format!(
                "das Licht {}",
                self.room()
                    .or(self.entity_id())
                    .unwrap_or("einschalten oder ausschalten")
            ),
            "cover_set" => format!(
                "den Rollo/Cover {}",
                self.room()
                    .or(self.entity_id())
                    .unwrap_or("bewegen")
            ),
            "climate_set" => format!(
                "die Heizung {}",
                self.room()
                    .or(self.entity_id())
                    .unwrap_or("stellen")
            ),
            "scene_activate" => format!(
                "die Szene {}",
                self.arguments
                    .get("scene")
                    .or_else(|| self.arguments.get("entity_id"))
                    .and_then(Value::as_str)
                    .unwrap_or("aktivieren")
            ),
            "lock_set" => format!(
                "das Schloss {}",
                self.entity_id().unwrap_or("bedienen")
            ),
            "ask_chat" => "die Frage an den Chat weiterleiten".into(),
            other => format!("die Aktion {other}"),
        }
    }
}

/// Flat tool declaration (Needle wire shape).
#[derive(Debug, Clone, PartialEq)]
pub struct ToolSpec {
    pub name: String,
    pub description: String,
    pub parameters: Value,
}

impl ToolSpec {
    pub fn new(
        name: impl Into<String>,
        description: impl Into<String>,
        parameters: Value,
    ) -> Self {
        Self {
            name: name.into(),
            description: description.into(),
            parameters,
        }
    }
}

/// Shared, refreshable tool list for the Router / Needle prefix.
#[derive(Debug, Clone, Default)]
pub struct ToolBag {
    inner: Arc<RwLock<Vec<ToolSpec>>>,
}

impl ToolBag {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn replace(&self, tools: Vec<ToolSpec>) {
        *self.inner.write().expect("tools") = tools;
    }

    pub fn snapshot(&self) -> Vec<ToolSpec> {
        self.inner.read().expect("tools").clone()
    }

    pub fn len(&self) -> usize {
        self.inner.read().expect("tools").len()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }
}

/// Minimal entity facts used to build enums (HA catalog → schema).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HaToolEntity {
    pub id: String,
    pub domain: String,
    pub name: String,
    pub device_class: Option<String>,
}

/// Build the plan tool set from the current HA catalog.
///
/// Always includes `ask_chat`. Domain tools appear only when matching entities exist.
/// Call again whenever devices/rooms change (auto-refresh).
pub fn tools_from_ha_entities(entities: &[HaToolEntity]) -> Vec<ToolSpec> {
    let lights: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "light").collect();
    let covers: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "cover").collect();
    let climates: Vec<&HaToolEntity> = entities
        .iter()
        .filter(|e| e.domain == "climate")
        .collect();
    let scenes: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "scene").collect();
    let locks: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "lock").collect();

    let mut tools = Vec::new();
    if !lights.is_empty() {
        tools.push(ToolSpec::new(
            "light_set",
            "Turn a light on or off (or set brightness). Prefer entity_id from the list.",
            object_schema(&[
                (
                    "entity_id",
                    string_enum(lights.iter().map(|e| e.id.as_str())),
                ),
                ("room", string_enum(unique_names(&lights))),
                ("on", json!({"type": "boolean"})),
                (
                    "brightness",
                    json!({"type": "integer", "minimum": 0, "maximum": 255}),
                ),
            ]),
        ));
    }
    if !covers.is_empty() {
        tools.push(ToolSpec::new(
            "cover_set",
            "Open, close, or set position of a cover / blind / garage door.",
            object_schema(&[
                (
                    "entity_id",
                    string_enum(covers.iter().map(|e| e.id.as_str())),
                ),
                ("room", string_enum(unique_names(&covers))),
                (
                    "action",
                    json!({"type": "string", "enum": ["open", "close", "stop", "set_position"]}),
                ),
                (
                    "position",
                    json!({"type": "integer", "minimum": 0, "maximum": 100}),
                ),
            ]),
        ));
    }
    if !climates.is_empty() {
        tools.push(ToolSpec::new(
            "climate_set",
            "Set climate / heating target temperature in Celsius.",
            object_schema(&[
                (
                    "entity_id",
                    string_enum(climates.iter().map(|e| e.id.as_str())),
                ),
                ("room", string_enum(unique_names(&climates))),
                ("temperature", json!({"type": "number"})),
            ]),
        ));
    }
    if !scenes.is_empty() {
        tools.push(ToolSpec::new(
            "scene_activate",
            "Activate a Home Assistant scene.",
            object_schema(&[
                (
                    "entity_id",
                    string_enum(scenes.iter().map(|e| e.id.as_str())),
                ),
                ("scene", string_enum(unique_names(&scenes))),
            ]),
        ));
    }
    if !locks.is_empty() {
        tools.push(ToolSpec::new(
            "lock_set",
            "Lock or unlock a door lock. Critical — hub will always confirm.",
            object_schema(&[
                (
                    "entity_id",
                    string_enum(locks.iter().map(|e| e.id.as_str())),
                ),
                ("locked", json!({"type": "boolean"})),
            ]),
        ));
    }
    tools.push(ToolSpec::new(
        "ask_chat",
        "Forward the user's question to the outside ChatBrain (only when house tools do not apply).",
        object_schema(&[(
            "question",
            json!({"type": "string", "description": "Question text for the chat model"}),
        )]),
    ));
    tools
}

/// Map a routed tool call onto HA `call_service` arguments.
///
/// Returns `(domain, service, entity_id, service_data)`.
pub fn map_tool_to_ha_service(call: &ToolCall) -> Result<(String, String, String, Value), String> {
    let entity_id = call
        .entity_id()
        .filter(|id| !id.is_empty())
        .ok_or_else(|| format!("tool `{}` missing entity_id", call.name))?
        .to_string();
    match call.name.as_str() {
        "light_set" => {
            let on = call
                .arguments
                .get("on")
                .and_then(Value::as_bool)
                .unwrap_or(true);
            let mut data = json!({});
            if let Some(bri) = call.arguments.get("brightness").and_then(Value::as_u64) {
                data["brightness"] = json!(bri);
            }
            let service = if on { "turn_on" } else { "turn_off" };
            Ok(("light".into(), service.into(), entity_id, data))
        }
        "cover_set" => {
            let action = call
                .arguments
                .get("action")
                .and_then(Value::as_str)
                .unwrap_or("open");
            let (service, mut data) = match action {
                "close" => ("close_cover", json!({})),
                "stop" => ("stop_cover", json!({})),
                "set_position" => {
                    let pos = call
                        .arguments
                        .get("position")
                        .and_then(Value::as_u64)
                        .unwrap_or(50);
                    ("set_cover_position", json!({"position": pos}))
                }
                _ => ("open_cover", json!({})),
            };
            let _ = &mut data;
            Ok(("cover".into(), service.into(), entity_id, data))
        }
        "climate_set" => {
            let temp = call
                .arguments
                .get("temperature")
                .and_then(Value::as_f64)
                .ok_or_else(|| "climate_set needs temperature".to_string())?;
            Ok((
                "climate".into(),
                "set_temperature".into(),
                entity_id,
                json!({"temperature": temp}),
            ))
        }
        "scene_activate" => Ok(("scene".into(), "turn_on".into(), entity_id, json!({}))),
        "lock_set" => {
            let locked = call
                .arguments
                .get("locked")
                .and_then(Value::as_bool)
                .unwrap_or(true);
            let service = if locked { "lock" } else { "unlock" };
            Ok(("lock".into(), service.into(), entity_id, json!({})))
        }
        "ask_chat" => Err("ask_chat is not an HA service".into()),
        other => Err(format!("unknown tool `{other}`")),
    }
}

fn unique_names(entities: &[&HaToolEntity]) -> Vec<String> {
    let mut set = BTreeSet::new();
    for entity in entities {
        let trimmed = entity.name.trim();
        if !trimmed.is_empty() {
            set.insert(trimmed.to_string());
        }
    }
    set.into_iter().collect()
}

fn string_enum<I, S>(values: I) -> Value
where
    I: IntoIterator<Item = S>,
    S: AsRef<str>,
{
    let mut set = BTreeSet::new();
    for value in values {
        let trimmed = value.as_ref().trim();
        if !trimmed.is_empty() {
            set.insert(trimmed.to_string());
        }
    }
    json!({"type": "string", "enum": set.into_iter().collect::<Vec<_>>()})
}

fn object_schema(properties: &[(&str, Value)]) -> Value {
    let mut props = serde_json::Map::new();
    for (key, schema) in properties {
        props.insert((*key).to_string(), schema.clone());
    }
    json!({
        "type": "object",
        "properties": props,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn entity(id: &str, domain: &str, name: &str) -> HaToolEntity {
        HaToolEntity {
            id: id.into(),
            domain: domain.into(),
            name: name.into(),
            device_class: None,
        }
    }

    #[test]
    fn builds_light_and_ask_chat() {
        let tools = tools_from_ha_entities(&[entity("light.kueche", "light", "Küche")]);
        let names: Vec<_> = tools.iter().map(|t| t.name.as_str()).collect();
        assert!(names.contains(&"light_set"));
        assert!(names.contains(&"ask_chat"));
        assert!(!names.contains(&"lock_set"));
    }

    #[test]
    fn lock_tool_when_locks_exist() {
        let tools = tools_from_ha_entities(&[entity("lock.haustuer", "lock", "Haustür")]);
        assert!(tools.iter().any(|t| t.name == "lock_set"));
    }

    #[test]
    fn maps_light_turn_off() {
        let call = ToolCall::new(
            "light_set",
            json!({"entity_id": "light.kueche", "on": false}),
        );
        let (domain, service, entity, _) = map_tool_to_ha_service(&call).unwrap();
        assert_eq!(domain, "light");
        assert_eq!(service, "turn_off");
        assert_eq!(entity, "light.kueche");
    }

    #[test]
    fn ask_chat_is_not_ha() {
        let call = ToolCall::new("ask_chat", json!({"question": "Wie spät?"}));
        assert!(map_tool_to_ha_service(&call).is_err());
    }

    #[test]
    fn bag_replace_is_visible() {
        let bag = ToolBag::new();
        assert!(bag.is_empty());
        bag.replace(tools_from_ha_entities(&[entity("scene.film", "scene", "Film")]));
        assert!(bag.len() >= 2);
    }
}
