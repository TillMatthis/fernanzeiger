//! Needle tool schema from Home Assistant entities, with auto-refresh.
//!
//! Plan tools: `light_set`, `cover_set`, `climate_set`, `scene_activate`, `ask_chat`
//! (plus `switch_set` when switches exist, `lock_set` when locks exist).
//! Devices/rooms become enum values in the schema.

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
            "switch_set" => format!(
                "den Schalter {}",
                self.room()
                    .or(self.entity_id())
                    .unwrap_or("einschalten oder ausschalten")
            ),
            "cover_set" => format!(
                "den Rollo/Cover {}",
                self.room().or(self.entity_id()).unwrap_or("bewegen")
            ),
            "climate_set" => format!(
                "die Heizung {}",
                self.room().or(self.entity_id()).unwrap_or("stellen")
            ),
            "scene_activate" => format!(
                "die Szene {}",
                self.arguments
                    .get("scene")
                    .or_else(|| self.arguments.get("entity_id"))
                    .and_then(Value::as_str)
                    .unwrap_or("aktivieren")
            ),
            "lock_set" => format!("das Schloss {}", self.entity_id().unwrap_or("bedienen")),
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
    /// Case-insensitive regexes: a match forces this tool (bypasses Needle confidence floor).
    pub triggers: Vec<String>,
}

impl ToolSpec {
    pub fn new(name: impl Into<String>, description: impl Into<String>, parameters: Value) -> Self {
        Self {
            name: name.into(),
            description: description.into(),
            parameters,
            triggers: Vec::new(),
        }
    }

    pub fn with_triggers<I, S>(mut self, triggers: I) -> Self
    where
        I: IntoIterator<Item = S>,
        S: Into<String>,
    {
        self.triggers.extend(triggers.into_iter().map(Into::into));
        self
    }
}

#[derive(Debug, Clone, Default)]
struct ToolBagState {
    tools: Vec<ToolSpec>,
    /// HA entities last used to build `tools` (room → entity_id resolution).
    entities: Vec<HaToolEntity>,
    /// Spoken area labels from the HA area registry (names + aliases).
    area_labels: Vec<String>,
}

/// Shared, refreshable tool list for the Router / Needle prefix.
#[derive(Debug, Clone, Default)]
pub struct ToolBag {
    inner: Arc<RwLock<ToolBagState>>,
}

impl ToolBag {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn replace(&self, tools: Vec<ToolSpec>) {
        let mut state = self.inner.write().expect("tools");
        state.tools = tools;
        // Keep entities only when replaced via [`Self::replace_from_ha`].
        state.entities.clear();
        state.area_labels.clear();
    }

    /// Replace tools **and** the entity catalog used for room → `entity_id` resolution.
    pub fn replace_from_ha(&self, entities: Vec<HaToolEntity>) {
        self.replace_from_ha_with_areas(entities, Vec::new());
    }

    /// Replace tools, the entity catalog, and the registry area labels used for
    /// the room enums (any house's areas + aliases, not a fixed room list).
    pub fn replace_from_ha_with_areas(
        &self,
        entities: Vec<HaToolEntity>,
        area_labels: Vec<String>,
    ) {
        let tools = tools_from_ha_catalog(&entities, &area_labels);
        let mut state = self.inner.write().expect("tools");
        state.tools = tools;
        state.entities = entities;
        state.area_labels = area_labels;
    }

    pub fn snapshot(&self) -> Vec<ToolSpec> {
        self.inner.read().expect("tools").tools.clone()
    }

    pub fn entities(&self) -> Vec<HaToolEntity> {
        self.inner.read().expect("tools").entities.clone()
    }

    /// Registry area labels (names + aliases) last used to build the room enums.
    pub fn area_labels(&self) -> Vec<String> {
        self.inner.read().expect("tools").area_labels.clone()
    }

    pub fn len(&self) -> usize {
        self.inner.read().expect("tools").tools.len()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }
}

/// Stable fingerprint of the Needle tool schema (names + parameters).
///
/// Used to skip expensive Needle rebuilds when HA state churn does not change tools.
pub fn tool_schema_fingerprint(tools: &[ToolSpec]) -> String {
    let mut parts = Vec::with_capacity(tools.len());
    for tool in tools {
        parts.push(format!(
            "{}:{}:{}",
            tool.name,
            tool.parameters,
            tool.triggers.join(",")
        ));
    }
    parts.join("|")
}

/// Minimal entity facts used to build enums (HA catalog → schema).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HaToolEntity {
    pub id: String,
    pub domain: String,
    pub name: String,
    pub device_class: Option<String>,
    /// Display name of the HA area this entity belongs to, when the registry knows it.
    pub area: Option<String>,
    /// Assist aliases registered for this entity.
    pub aliases: Vec<String>,
}

/// Build the plan tool set from the current HA catalog.
///
/// Always includes `ask_chat`. Domain tools appear only when matching entities exist.
/// Call again whenever devices/rooms change (auto-refresh).
pub fn tools_from_ha_entities(entities: &[HaToolEntity]) -> Vec<ToolSpec> {
    tools_from_ha_catalog(entities, &[])
}

/// Build the plan tool set from the HA catalog plus the area registry labels
/// (area names + aliases) of this house. Room enums prefer real registry areas.
pub fn tools_from_ha_catalog(entities: &[HaToolEntity], area_labels: &[String]) -> Vec<ToolSpec> {
    let lights: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "light").collect();
    let switches: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "switch").collect();
    let covers: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "cover").collect();
    let climates: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "climate").collect();
    let scenes: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "scene").collect();
    let locks: Vec<&HaToolEntity> = entities.iter().filter(|e| e.domain == "lock").collect();

    let mut tools = Vec::new();
    if !lights.is_empty() {
        // DE triggers bypass Needle's confidence floor (cactus Tool::with_trigger).
        // Without them, DE „Licht … ausschalten“ often lands in suppressed_calls → hub saw calls=[].
        // Schema stays room-first: fat entity_id enums blow Needle prefix/token budget on a small CPU.
        tools.push(
            ToolSpec::new(
                "light_set",
                "Licht ein- oder ausschalten (oder Helligkeit setzen). \
                 Für Sätze mit „Licht“/„Lampe“. room (z.B. Küche) bevorzugen; on=true/false Pflicht.",
                object_schema(
                    &[
                        ("entity_id", entity_id_string_param()),
                        ("room", room_enum_param(&lights, area_labels)),
                        ("on", json!({"type": "boolean"})),
                        (
                            "brightness",
                            json!({"type": "integer", "minimum": 0, "maximum": 255}),
                        ),
                    ],
                    &["on"],
                ),
            )
            // „Licht“ alone covers „Licht Küche ausschalten“; keep aus/ein off this tool
            // so switch_set can own Schalter/Steckdose phrases.
            .with_triggers(["Licht", "Lampe"]),
        );
    }
    if !switches.is_empty() {
        tools.push(
            ToolSpec::new(
                "switch_set",
                "Schalter oder Steckdose ein- oder ausschalten (oder Ähnliches). \
                 Nicht für Licht — dafür light_set. room (z.B. Küche) bevorzugen; on=true/false Pflicht.",
                object_schema(
                    &[
                        ("entity_id", entity_id_string_param()),
                        ("room", room_enum_param(&switches, area_labels)),
                        ("on", json!({"type": "boolean"})),
                    ],
                    &["on"],
                ),
            )
            .with_triggers(["Schalter", "Steckdose"]),
        );
    }
    if !covers.is_empty() {
        tools.push(ToolSpec::new(
            "cover_set",
            "Rollo/Jalousie öffnen, schließen, stoppen oder Position setzen. room bevorzugen.",
            object_schema(
                &[
                    ("entity_id", entity_id_string_param()),
                    ("room", room_enum_param(&covers, area_labels)),
                    (
                        "action",
                        json!({"type": "string", "enum": ["open", "close", "stop", "set_position"]}),
                    ),
                    (
                        "position",
                        json!({"type": "integer", "minimum": 0, "maximum": 100}),
                    ),
                ],
                &[],
            ),
        ));
    }
    if !climates.is_empty() {
        tools.push(ToolSpec::new(
            "climate_set",
            "Heizung / Klima Zieltemperatur in °C. room bevorzugen.",
            object_schema(
                &[
                    ("entity_id", entity_id_string_param()),
                    ("room", room_enum_param(&climates, area_labels)),
                    ("temperature", json!({"type": "number"})),
                ],
                &["temperature"],
            ),
        ));
    }
    if !scenes.is_empty() {
        // Scenes: small capped name enum (not every friendly-name token).
        tools.push(ToolSpec::new(
            "scene_activate",
            "Home-Assistant-Szene aktivieren.",
            object_schema(
                &[
                    ("entity_id", entity_id_string_param()),
                    (
                        "scene",
                        capped_string_enum(scenes.iter().map(|e| e.name.as_str()), MAX_SCENE_ENUM),
                    ),
                ],
                &[],
            ),
        ));
    }
    // Locks stay out of the auto schema: critical domain + fat enums; hub confirm path
    // remains for explicit future tooling. Step-6 / homeserver Needle must stay slim.
    let _ = locks;
    tools.push(ToolSpec::new(
        "ask_chat",
        "Forward the user's question to the outside ChatBrain (only when house tools do not apply).",
        object_schema(
            &[(
                "question",
                json!({"type": "string", "description": "Question text for the chat model"}),
            )],
            &["question"],
        ),
    ));
    tools
}

/// Domain implied by a tool name (for room → entity lookup).
fn tool_domain(tool_name: &str) -> Option<&'static str> {
    match tool_name {
        "light_set" => Some("light"),
        "switch_set" => Some("switch"),
        "cover_set" => Some("cover"),
        "climate_set" => Some("climate"),
        "scene_activate" => Some("scene"),
        "lock_set" => Some("lock"),
        _ => None,
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
enum RoomMatch {
    /// Friendly name or id equals the spoken room.
    Exact = 0,
    /// Room is a clear token inside the name/id (e.g. „Küche“ in „Küchenlicht“).
    Strong = 1,
    /// Weaker contains match.
    Loose = 2,
}

/// Resolve `entity_id`, falling back to a unique `room` / friendly-name match.
///
/// Schema advertises both `entity_id` and `room`; Needle often returns only the
/// spoken room ("Küche"). Without this lookup, execute always Rejects.
pub fn resolve_entity_id(call: &ToolCall, entities: &[HaToolEntity]) -> Result<String, String> {
    if let Some(id) = call.entity_id().filter(|id| !id.is_empty()) {
        return Ok(id.to_string());
    }
    let room = call
        .room()
        .or_else(|| call.arguments.get("scene").and_then(Value::as_str))
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .ok_or_else(|| format!("tool `{}` missing entity_id/room", call.name))?;
    let Some(domain) = tool_domain(&call.name) else {
        return Err(format!("tool `{}` missing entity_id", call.name));
    };
    let mut ranked: Vec<(RoomMatch, &HaToolEntity)> = entities
        .iter()
        .filter(|e| e.domain == domain)
        .filter_map(|e| room_match_rank(e, room).map(|rank| (rank, e)))
        .collect();
    ranked.sort_by_key(|(rank, e)| (*rank, e.name.len(), e.id.clone()));
    match ranked.as_slice() {
        [] => Err(format!(
            "tool `{}` room `{room}` matched no {domain} entity",
            call.name
        )),
        [(rank, one), rest @ ..] => {
            let tied = rest.iter().take_while(|(r, _)| *r == *rank).count();
            if tied > 0 {
                let ids: Vec<&str> = ranked
                    .iter()
                    .take(tied + 1)
                    .map(|(_, e)| e.id.as_str())
                    .collect();
                return Err(format!(
                    "tool `{}` room `{room}` matched {} {domain} entities ({})",
                    call.name,
                    ids.len(),
                    ids.join(", ")
                ));
            }
            Ok(one.id.clone())
        }
    }
}

fn room_match_rank(entity: &HaToolEntity, room: &str) -> Option<RoomMatch> {
    let room_l = room.trim().to_lowercase();
    let room_f = fold_de(&room_l);
    if room_l.is_empty() {
        return None;
    }
    let name_l = entity.name.trim().to_lowercase();
    let name_f = fold_de(&name_l);
    let id_l = entity.id.to_lowercase();
    let id_object = id_l
        .split_once('.')
        .map(|(_, o)| o)
        .unwrap_or(id_l.as_str());
    let id_object_f = fold_de(id_object);

    if name_l == room_l || name_f == room_f || id_l == room_l || id_object_f == room_f {
        return Some(RoomMatch::Exact);
    }
    // The HA area registry label (or an Assist alias) matches the spoken room.
    let area_f = entity
        .area
        .as_deref()
        .map(|area| fold_de(&area.trim().to_lowercase()))
        .unwrap_or_default();
    if !area_f.is_empty() && area_f == room_f {
        return Some(RoomMatch::Exact);
    }
    for alias in &entity.aliases {
        let alias_f = fold_de(&alias.trim().to_lowercase());
        if alias_f == room_f {
            return Some(RoomMatch::Exact);
        }
    }
    // „Küche“ inside „Küchenlicht“ / light.kueche_decke
    if name_f.contains(&room_f) || id_object_f.contains(&room_f) {
        return Some(RoomMatch::Strong);
    }
    // Registry area / Assist alias contains the spoken room or vice versa.
    let mut registry_labels = Vec::new();
    if !area_f.is_empty() {
        registry_labels.push(area_f.clone());
    }
    registry_labels.extend(
        entity
            .aliases
            .iter()
            .map(|alias| fold_de(&alias.trim().to_lowercase())),
    );
    if registry_labels
        .iter()
        .any(|label| label.contains(&room_f) || room_f.contains(label.as_str()))
    {
        return Some(RoomMatch::Strong);
    }
    // Spoken phrase contains the friendly name („Licht Küche“ vs name „Küche“).
    if room_f.contains(&name_f) && name_f.len() >= 3 {
        return Some(RoomMatch::Loose);
    }
    for alias in room_aliases(&entity.name) {
        let alias_f = fold_de(&alias.to_lowercase());
        if alias_f == room_f {
            return Some(RoomMatch::Exact);
        }
        if alias_f.contains(&room_f) || room_f.contains(&alias_f) {
            return Some(RoomMatch::Strong);
        }
    }
    None
}

/// ASCII-ish fold for HA entity_ids (`kueche`) vs spoken „Küche“.
fn fold_de(s: &str) -> String {
    s.chars()
        .map(|c| match c {
            'ä' | 'Ä' => "ae".to_string(),
            'ö' | 'Ö' => "oe".to_string(),
            'ü' | 'Ü' => "ue".to_string(),
            'ß' => "ss".to_string(),
            other => other.to_lowercase().to_string(),
        })
        .collect::<String>()
        .replace(['_', '-'], "")
}

/// Extra room tokens derived from friendly names („Küchenlicht“ → „Küche“-ish labels).
fn room_aliases(name: &str) -> Vec<String> {
    let mut out = Vec::new();
    let trimmed = name.trim();
    if trimmed.is_empty() {
        return out;
    }
    let lower = trimmed.to_lowercase();
    for (needle, alias) in [
        ("küche", "Küche"),
        ("kueche", "Küche"),
        ("büro", "Büro"),
        ("buero", "Büro"),
        ("wohnzimmer", "Wohnzimmer"),
        ("schlafzimmer", "Schlafzimmer"),
        ("bad", "Bad"),
        ("flur", "Flur"),
        ("garage", "Garage"),
        ("keller", "Keller"),
        ("terrasse", "Terrasse"),
        ("garten", "Garten"),
    ] {
        if lower.contains(needle) {
            out.push(alias.into());
        }
    }
    // Strip common device words and keep leftover tokens.
    let stripped = lower
        .replace("licht", " ")
        .replace("lampe", " ")
        .replace("schalter", " ")
        .replace("steckdose", " ")
        .replace(['-', '_'], " ");
    for token in stripped.split_whitespace() {
        if token.chars().count() >= 3 {
            // Prefer title-ish form from original when possible.
            out.push(token.to_string());
        }
    }
    out
}

/// Map a routed tool call onto HA `call_service` arguments.
///
/// `entities` resolves `room` / friendly name when Needle omitted `entity_id`.
/// Returns `(domain, service, entity_id, service_data)`.
pub fn map_tool_to_ha_service(
    call: &ToolCall,
    entities: &[HaToolEntity],
) -> Result<(String, String, String, Value), String> {
    let entity_id = resolve_entity_id(call, entities)?;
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
        "switch_set" => {
            let on = call
                .arguments
                .get("on")
                .and_then(Value::as_bool)
                .unwrap_or(true);
            let service = if on { "turn_on" } else { "turn_off" };
            Ok(("switch".into(), service.into(), entity_id, json!({})))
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

/// Soft cap for scene name enums in the Needle schema (small-CPU prefix budget).
const MAX_SCENE_ENUM: usize = 16;
/// Soft cap for spoken room enums per tool.
const MAX_ROOM_ENUM: usize = 24;

/// Optional HA `entity_id` without an enum — fat ID lists exploded Needle token budget.
fn entity_id_string_param() -> Value {
    json!({
        "type": "string",
        "description": "Optional HA entity_id; prefer room when possible"
    })
}

/// Spoken room labels: HA area registry labels first, then known aliases derived
/// from entity names. Slim for Needle — never every friendly-name token.
fn room_enum_param(entities: &[&HaToolEntity], area_labels: &[String]) -> Value {
    capped_string_enum(spoken_room_labels(entities, area_labels), MAX_ROOM_ENUM)
}

/// Room labels for the schema enum: registry area names/aliases of this house plus
/// the curated tokens derived from entity names (fallback when registries are empty).
fn spoken_room_labels(entities: &[&HaToolEntity], area_labels: &[String]) -> Vec<String> {
    let mut set = BTreeSet::new();
    for label in area_labels {
        let trimmed = label.trim();
        if !trimmed.is_empty() {
            set.insert(trimmed.to_string());
        }
    }
    for entity in entities {
        for alias in known_room_aliases(entity.name.trim()) {
            set.insert(alias);
        }
        // Short exact friendly name that is itself a room word.
        let trimmed = entity.name.trim();
        if known_room_aliases(trimmed)
            .iter()
            .any(|a| a.eq_ignore_ascii_case(trimmed))
        {
            set.insert(trimmed.to_string());
        }
    }
    set.into_iter().collect()
}

/// Only the curated room map (no leftover token spam from name stripping).
fn known_room_aliases(name: &str) -> Vec<String> {
    let mut out = Vec::new();
    let lower = name.trim().to_lowercase();
    if lower.is_empty() {
        return out;
    }
    for (needle, alias) in [
        ("küche", "Küche"),
        ("kueche", "Küche"),
        ("büro", "Büro"),
        ("buero", "Büro"),
        ("wohnzimmer", "Wohnzimmer"),
        ("schlafzimmer", "Schlafzimmer"),
        ("badezimmer", "Badezimmer"),
        ("bad", "Bad"),
        ("flur", "Flur"),
        ("esszimmer", "Esszimmer"),
        ("essen", "Esszimmer"),
        ("garage", "Garage"),
        ("keller", "Keller"),
        ("terrasse", "Terrasse"),
        ("garten", "Garten"),
        ("aussen", "Aussen"),
    ] {
        if lower.contains(needle) {
            out.push(alias.into());
        }
    }
    out
}

fn capped_string_enum<I, S>(values: I, max: usize) -> Value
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
    let mut list: Vec<String> = set.into_iter().collect();
    if list.len() > max {
        list.truncate(max);
    }
    if list.is_empty() {
        json!({
            "type": "string",
            "description": "Room or scene label"
        })
    } else {
        json!({"type": "string", "enum": list})
    }
}

fn object_schema(properties: &[(&str, Value)], required: &[&str]) -> Value {
    let mut props = serde_json::Map::new();
    for (key, schema) in properties {
        props.insert((*key).to_string(), schema.clone());
    }
    let mut schema = json!({
        "type": "object",
        "properties": props,
    });
    if !required.is_empty() {
        schema["required"] = json!(required);
    }
    schema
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
            area: None,
            aliases: Vec::new(),
        }
    }

    fn entity_with_area(
        id: &str,
        domain: &str,
        name: &str,
        area: &str,
        aliases: &[&str],
    ) -> HaToolEntity {
        HaToolEntity {
            id: id.into(),
            domain: domain.into(),
            name: name.into(),
            device_class: None,
            area: Some(area.into()),
            aliases: aliases.iter().map(|a| a.to_string()).collect(),
        }
    }

    #[test]
    fn builds_light_and_ask_chat() {
        let tools = tools_from_ha_entities(&[entity("light.kueche", "light", "Küche")]);
        let names: Vec<_> = tools.iter().map(|t| t.name.as_str()).collect();
        assert!(names.contains(&"light_set"));
        assert!(names.contains(&"ask_chat"));
        assert!(!names.contains(&"lock_set"));
        assert!(!names.contains(&"switch_set"));
    }

    /// Küche has light + switch → schema must expose both tools with Küche room label.
    #[test]
    fn kueche_light_and_switch_are_actionable() {
        let entities = [
            entity("light.kueche", "light", "Küchenlicht"),
            entity("switch.kueche_steckdose", "switch", "Küche Steckdose"),
            entity("cover.wohnzimmer", "cover", "Wohnzimmer"),
        ];
        let tools = tools_from_ha_entities(&entities);
        let names: Vec<_> = tools.iter().map(|t| t.name.as_str()).collect();
        assert!(names.contains(&"light_set"), "{names:?}");
        assert!(names.contains(&"switch_set"), "{names:?}");
        assert!(names.contains(&"cover_set"), "{names:?}");
        assert!(names.contains(&"ask_chat"), "{names:?}");
        // tools=4 shape when only these domains exist
        assert_eq!(tools.len(), 4, "{names:?}");

        let light = tools.iter().find(|t| t.name == "light_set").unwrap();
        assert!(
            light.triggers.iter().any(|t| t == "Licht"),
            "light_set needs DE Licht trigger: {:?}",
            light.triggers
        );
        assert_eq!(
            light.parameters["required"],
            json!(["on"]),
            "light_set must require on"
        );
        let room_enum = light.parameters["properties"]["room"]["enum"]
            .as_array()
            .expect("room enum");
        let rooms: Vec<&str> = room_enum.iter().filter_map(|v| v.as_str()).collect();
        assert!(
            rooms
                .iter()
                .any(|r| r.eq_ignore_ascii_case("Küche") || *r == "Küchenlicht"),
            "light_set room enum missing Küche: {rooms:?}"
        );

        let switch = tools.iter().find(|t| t.name == "switch_set").unwrap();
        assert!(
            switch
                .triggers
                .iter()
                .any(|t| t == "Schalter" || t == "Steckdose"),
            "switch_set needs DE triggers: {:?}",
            switch.triggers
        );

        let light_call = ToolCall::new("light_set", json!({"room": "Küche", "on": false}));
        let (d, s, id, _) = map_tool_to_ha_service(&light_call, &entities).unwrap();
        assert_eq!(
            (d.as_str(), s.as_str(), id.as_str()),
            ("light", "turn_off", "light.kueche")
        );

        let switch_call = ToolCall::new("switch_set", json!({"room": "Küche", "on": true}));
        let (d, s, id, _) = map_tool_to_ha_service(&switch_call, &entities).unwrap();
        assert_eq!(
            (d.as_str(), s.as_str(), id.as_str()),
            ("switch", "turn_on", "switch.kueche_steckdose")
        );
    }

    #[test]
    fn locks_are_not_auto_exposed_in_needle_schema() {
        // Slim small-CPU schema: critical locks stay out of auto tools (hub may confirm later).
        let tools = tools_from_ha_entities(&[entity("lock.haustuer", "lock", "Haustür")]);
        assert!(
            !tools.iter().any(|t| t.name == "lock_set"),
            "lock_set must not inflate Needle schema: {:?}",
            tools.iter().map(|t| t.name.as_str()).collect::<Vec<_>>()
        );
        assert!(tools.iter().any(|t| t.name == "ask_chat"));
    }

    #[test]
    fn light_schema_uses_room_enum_not_entity_id_enum() {
        let mut entities = vec![entity("light.kueche", "light", "Küchenlicht")];
        for i in 0..40 {
            entities.push(entity(
                &format!("light.junk_{i}"),
                "light",
                &format!("Sensor Junk Light {i}"),
            ));
        }
        let tools = tools_from_ha_entities(&entities);
        let light = tools.iter().find(|t| t.name == "light_set").unwrap();
        let entity_prop = &light.parameters["properties"]["entity_id"];
        assert!(
            entity_prop.get("enum").is_none(),
            "entity_id must not be a fat enum: {entity_prop}"
        );
        let room_enum = light.parameters["properties"]["room"]["enum"]
            .as_array()
            .expect("room enum");
        let rooms: Vec<&str> = room_enum.iter().filter_map(|v| v.as_str()).collect();
        assert!(
            rooms.iter().any(|r| *r == "Küche"),
            "expected Küche in room enum: {rooms:?}"
        );
        assert!(
            !rooms.iter().any(|r| r.contains("Junk")),
            "junk friendly names must not flood room enum: {rooms:?}"
        );
    }

    #[test]
    fn maps_light_turn_off() {
        let call = ToolCall::new(
            "light_set",
            json!({"entity_id": "light.kueche", "on": false}),
        );
        let (domain, service, entity, _) = map_tool_to_ha_service(&call, &[]).unwrap();
        assert_eq!(domain, "light");
        assert_eq!(service, "turn_off");
        assert_eq!(entity, "light.kueche");
    }

    #[test]
    fn maps_light_from_room_only() {
        let entities = [entity("light.kueche", "light", "Küche")];
        let call = ToolCall::new("light_set", json!({"room": "Küche", "on": true}));
        let (domain, service, entity, _) = map_tool_to_ha_service(&call, &entities).unwrap();
        assert_eq!(domain, "light");
        assert_eq!(service, "turn_on");
        assert_eq!(entity, "light.kueche");
    }

    #[test]
    fn maps_switch_from_room_only() {
        let entities = [entity("switch.kueche", "switch", "Küche")];
        let call = ToolCall::new("switch_set", json!({"room": "Küche", "on": false}));
        let (domain, service, entity, _) = map_tool_to_ha_service(&call, &entities).unwrap();
        assert_eq!(domain, "switch");
        assert_eq!(service, "turn_off");
        assert_eq!(entity, "switch.kueche");
    }

    #[test]
    fn room_only_without_catalog_rejects() {
        let call = ToolCall::new("light_set", json!({"room": "Küche", "on": false}));
        let err = map_tool_to_ha_service(&call, &[]).unwrap_err();
        assert!(
            err.contains("matched no") || err.contains("missing"),
            "{err}"
        );
    }

    #[test]
    fn ask_chat_is_not_ha() {
        let call = ToolCall::new("ask_chat", json!({"question": "Wie spät?"}));
        assert!(map_tool_to_ha_service(&call, &[]).is_err());
    }

    #[test]
    fn bag_replace_is_visible() {
        let bag = ToolBag::new();
        assert!(bag.is_empty());
        bag.replace_from_ha(vec![entity("scene.film", "scene", "Film")]);
        assert!(bag.len() >= 2);
        assert_eq!(bag.entities().len(), 1);
    }

    #[test]
    fn fingerprint_stable_for_same_schema() {
        let tools = tools_from_ha_entities(&[entity("light.kueche", "light", "Küche")]);
        assert_eq!(
            tool_schema_fingerprint(&tools),
            tool_schema_fingerprint(&tools)
        );
    }

    /// Invented house: uncommon area names come from the HA registries, not a
    /// hard-coded room list.
    #[test]
    fn room_enum_uses_registry_area_labels() {
        let entities = [entity("light.speisekammer_decke", "light", "Deckenlampe")];
        let area_labels = vec!["Speisekammer".to_string(), "Vorratskammer".to_string()];
        let tools = tools_from_ha_catalog(&entities, &area_labels);
        let light = tools.iter().find(|t| t.name == "light_set").unwrap();
        let rooms: Vec<&str> = light.parameters["properties"]["room"]["enum"]
            .as_array()
            .expect("room enum")
            .iter()
            .filter_map(|v| v.as_str())
            .collect();
        assert!(rooms.contains(&"Speisekammer"), "{rooms:?}");
        assert!(rooms.contains(&"Vorratskammer"), "{rooms:?}");
    }

    #[test]
    fn room_match_resolves_via_area_and_assist_alias() {
        let entities = [
            entity_with_area(
                "light.speisekammer_decke",
                "light",
                "Deckenlampe",
                "Speisekammer",
                &["Speisenlicht"],
            ),
            entity_with_area("light.eg", "light", "Licht EG", "Erdgeschoss", &[]),
        ];
        // Spoken area name resolves even though no friendly name contains it.
        let call = ToolCall::new("light_set", json!({"room": "Speisekammer", "on": true}));
        let (_, _, id, _) = map_tool_to_ha_service(&call, &entities).unwrap();
        assert_eq!(id, "light.speisekammer_decke");
        // Assist alias resolves too.
        let call = ToolCall::new("light_set", json!({"room": "Speisenlicht", "on": false}));
        let (_, _, id, _) = map_tool_to_ha_service(&call, &entities).unwrap();
        assert_eq!(id, "light.speisekammer_decke");
        // Another registry area still resolves.
        let call = ToolCall::new("light_set", json!({"room": "Erdgeschoss", "on": true}));
        let (_, _, id, _) = map_tool_to_ha_service(&call, &entities).unwrap();
        assert_eq!(id, "light.eg");
    }

    #[test]
    fn bag_stores_area_labels() {
        let bag = ToolBag::new();
        bag.replace_from_ha_with_areas(
            vec![entity("light.x", "light", "Lampe")],
            vec!["Wintergarten".to_string()],
        );
        assert_eq!(bag.area_labels(), vec!["Wintergarten".to_string()]);
    }
}
