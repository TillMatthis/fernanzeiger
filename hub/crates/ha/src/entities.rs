//! Compressed `subscribe_entities` events.
//!
//! The first event after a subscribe replaces the catalog. Later events add,
//! merge, or remove. Only the nine protocol domains are published.

use std::collections::{BTreeMap, BTreeSet};

use serde_json::Value;

/// One Home Assistant entity the frame is allowed to see.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HaEntity {
    pub id: String,
    pub domain: String,
    pub name: String,
    pub state: String,
    /// `brightness` attribute, 0–255, when Home Assistant sent one.
    pub brightness: Option<u8>,
    /// Cover `current_position`, 0 (closed) to 100 (open), when Home Assistant sent one.
    pub position: Option<u8>,
    /// `current_temperature` in tenths of a degree. 206 is 20.6°.
    pub current_temperature: Option<i32>,
    /// Climate setpoint `temperature`, same tenths.
    pub target_temperature: Option<i32>,
    /// `hvac_action`, for example `heating` or `idle`.
    pub hvac_action: Option<String>,
    /// `unit_of_measurement` of a sensor, for example `°C`.
    pub unit: Option<String>,
    /// `device_class` of a sensor or binary sensor, for example `temperature` or `door`.
    pub device_class: Option<String>,
}

/// Current weather reading kept beside the panel domains.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct WeatherNow {
    pub id: String,
    pub condition: String,
    pub temperature_x10: Option<i32>,
    pub unit: String,
}

/// What changed in one Home Assistant event.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum HaNotice {
    /// Full catalog, including after reconnect. An empty list clears the frame.
    Reset(Vec<HaEntity>),
    /// Upserts and ids that disappeared. The protocol has no removal list.
    Update {
        upserts: Vec<HaEntity>,
        removes: Vec<String>,
    },
}

#[derive(Debug, Clone)]
struct Compressed {
    state: String,
    attributes: serde_json::Map<String, Value>,
}

impl Compressed {
    fn from_full(value: &Value) -> Option<Self> {
        let object = value.as_object()?;
        let state = object.get("s").and_then(Value::as_str)?.to_string();
        let attributes = match object.get("a") {
            Some(Value::Object(attributes)) => attributes.clone(),
            _ => serde_json::Map::new(),
        };
        Some(Self { state, attributes })
    }

    fn apply_change(&mut self, value: &Value) {
        let Some(object) = value.as_object() else {
            return;
        };
        if let Some(removed) = object.get("-").and_then(Value::as_array) {
            for key in removed.iter().filter_map(Value::as_str) {
                if let Some(name) = key.strip_prefix("a.") {
                    self.attributes.remove(name);
                }
            }
        }
        let Some(added) = object.get("+").and_then(Value::as_object) else {
            return;
        };
        if let Some(state) = added.get("s").and_then(Value::as_str) {
            self.state = state.to_string();
        }
        if let Some(Value::Object(attributes)) = added.get("a") {
            for (key, value) in attributes {
                self.attributes.insert(key.clone(), value.clone());
            }
        }
    }
}

#[derive(Debug, Default)]
pub(crate) struct Book {
    by_id: BTreeMap<String, Compressed>,
}

impl Book {
    /// `first` replaces the book before the event is applied.
    pub(crate) fn apply_event(&mut self, event: &Value, first: bool) -> HaNotice {
        if first {
            self.by_id.clear();
        }
        let visible_before = self.visible_ids();
        let mut touched = Vec::new();
        if let Some(additions) = event.get("a").and_then(Value::as_object) {
            for (id, value) in additions {
                if let Some(entity) = Compressed::from_full(value) {
                    self.by_id.insert(id.clone(), entity);
                    touched.push(id.clone());
                }
            }
        }
        if let Some(changes) = event.get("c").and_then(Value::as_object) {
            for (id, value) in changes {
                if let Some(entity) = self.by_id.get_mut(id) {
                    entity.apply_change(value);
                    touched.push(id.clone());
                }
            }
        }
        let mut removes = Vec::new();
        if let Some(removed) = event.get("r").and_then(Value::as_array) {
            for id in removed.iter().filter_map(Value::as_str) {
                if self.by_id.remove(id).is_some() && visible_before.contains(id) {
                    removes.push(id.to_string());
                }
            }
        }
        if first {
            return HaNotice::Reset(self.project());
        }
        let upserts = touched
            .into_iter()
            .filter_map(|id| self.project_one(&id))
            .collect();
        HaNotice::Update { upserts, removes }
    }

    pub(crate) fn project(&self) -> Vec<HaEntity> {
        self.by_id
            .iter()
            .filter_map(|(id, entity)| project(id, entity))
            .collect()
    }

    fn project_one(&self, id: &str) -> Option<HaEntity> {
        project(id, self.by_id.get(id)?)
    }

    fn visible_ids(&self) -> BTreeSet<String> {
        self.project().into_iter().map(|entity| entity.id).collect()
    }

    pub(crate) fn weather_now(&self) -> Vec<WeatherNow> {
        self.by_id
            .iter()
            .filter_map(|(id, entity)| weather_of(id, entity))
            .collect()
    }
}

fn project(id: &str, entity: &Compressed) -> Option<HaEntity> {
    let (domain, _) = id.split_once('.')?;
    if !is_panel_domain(domain) {
        return None;
    }
    let name = entity
        .attributes
        .get("friendly_name")
        .and_then(Value::as_str)
        .filter(|name| !name.is_empty())
        .unwrap_or(id)
        .to_string();
    Some(HaEntity {
        id: id.to_string(),
        domain: domain.to_string(),
        name,
        state: entity.state.clone(),
        brightness: brightness_of(&entity.attributes),
        position: position_of(&entity.attributes),
        current_temperature: tenths_attr(&entity.attributes, "current_temperature"),
        target_temperature: tenths_attr(&entity.attributes, "temperature"),
        hvac_action: entity
            .attributes
            .get("hvac_action")
            .and_then(Value::as_str)
            .filter(|text| !text.is_empty())
            .map(str::to_string),
        unit: sensor_text(domain, &entity.attributes, "unit_of_measurement"),
        device_class: sensor_text(domain, &entity.attributes, "device_class"),
    })
}

/// A text attribute that only sensors and binary sensors carry to the panel: the frames read no
/// unit or class from other domains, and a light's payload stays as small as it was.
fn sensor_text(
    domain: &str,
    attributes: &serde_json::Map<String, Value>,
    name: &str,
) -> Option<String> {
    if !matches!(domain, "sensor" | "binary_sensor") {
        return None;
    }
    attributes
        .get(name)
        .and_then(Value::as_str)
        .filter(|text| !text.is_empty())
        .map(str::to_string)
}

fn weather_of(id: &str, entity: &Compressed) -> Option<WeatherNow> {
    let (domain, _) = id.split_once('.')?;
    if domain != "weather" {
        return None;
    }
    let unit = entity
        .attributes
        .get("temperature_unit")
        .and_then(Value::as_str)
        .filter(|text| !text.is_empty())
        .unwrap_or("°C");
    Some(WeatherNow {
        id: id.to_string(),
        condition: entity.state.clone(),
        temperature_x10: tenths_attr(&entity.attributes, "temperature"),
        unit: unit.to_string(),
    })
}

fn tenths_attr(attributes: &serde_json::Map<String, Value>, name: &str) -> Option<i32> {
    crate::schedule::tenths(attributes.get(name)?)
}

fn brightness_of(attributes: &serde_json::Map<String, Value>) -> Option<u8> {
    let value = attributes.get("brightness")?;
    let number = value
        .as_u64()
        .or_else(|| value.as_i64().filter(|n| *n >= 0).map(|n| n as u64))
        .or_else(|| {
            value.as_f64().and_then(|n| {
                if n.is_finite() && n >= 0.0 {
                    Some(n as u64)
                } else {
                    None
                }
            })
        })?;
    u8::try_from(number).ok()
}

fn position_of(attributes: &serde_json::Map<String, Value>) -> Option<u8> {
    let value = attributes.get("current_position")?;
    let number = value.as_u64().or_else(|| {
        value
            .as_f64()
            .filter(|n| n.is_finite() && *n >= 0.0)
            .map(|n| n.round() as u64)
    })?;
    u8::try_from(number.min(100)).ok()
}

fn is_panel_domain(domain: &str) -> bool {
    matches!(
        domain,
        "light"
            | "switch"
            | "sensor"
            | "binary_sensor"
            | "climate"
            | "scene"
            | "cover"
            | "fan"
            | "todo"
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn kitchen_on() -> Value {
        json!({
            "a": {
                "light.kitchen": {
                    "s": "on",
                    "a": { "friendly_name": "Kitchen" }
                },
                "person.guest": { "s": "home", "a": { "friendly_name": "Guest" } }
            }
        })
    }

    #[test]
    fn the_first_event_is_a_reset_and_skips_other_domains() {
        let mut book = Book::default();
        book.apply_event(&kitchen_on(), true);
        let again = book.apply_event(&kitchen_on(), true);
        let HaNotice::Reset(entities) = again else {
            panic!("first event is a reset");
        };
        assert_eq!(entities.len(), 1);
        assert_eq!(entities[0].id, "light.kitchen");
        assert_eq!(entities[0].domain, "light");
        assert_eq!(entities[0].name, "Kitchen");
        assert_eq!(entities[0].state, "on");
        assert_eq!(entities[0].brightness, None);
    }

    #[test]
    fn scenes_covers_fans_and_todo_lists_are_kept() {
        let mut book = Book::default();
        let notice = book.apply_event(
            &json!({
                "a": {
                    "scene.film": { "s": "2026-10-18T20:00:00+00:00", "a": { "friendly_name": "Film" } },
                    "cover.kuche": {
                        "s": "open",
                        "a": { "friendly_name": "Rollo Küche", "current_position": 70 }
                    },
                    "cover.stuck": { "s": "closing", "a": { "current_position": 250.4 } },
                    "fan.ventilation": { "s": "on", "a": { "friendly_name": "Lüftung" } },
                    "todo.einkauf": { "s": "3", "a": { "friendly_name": "Einkauf" } },
                    "person.guest": { "s": "home", "a": {} }
                }
            }),
            true,
        );
        let HaNotice::Reset(entities) = notice else {
            panic!("first event is a reset");
        };
        let ids: Vec<_> = entities.iter().map(|entity| entity.id.as_str()).collect();
        assert_eq!(
            ids,
            vec![
                "cover.kuche",
                "cover.stuck",
                "fan.ventilation",
                "scene.film",
                "todo.einkauf"
            ]
        );
        assert_eq!(entities[0].position, Some(70));
        assert_eq!(entities[0].state, "open");
        assert_eq!(entities[1].position, Some(100));
        assert_eq!(entities[3].position, None);
    }

    #[test]
    fn a_cover_that_moves_is_an_upsert_with_its_new_position() {
        let mut book = Book::default();
        book.apply_event(
            &json!({ "a": { "cover.kuche": { "s": "open", "a": { "current_position": 100 } } } }),
            true,
        );
        let moved = book.apply_event(
            &json!({
                "c": { "cover.kuche": { "+": { "s": "closing", "a": { "current_position": 60 } } } }
            }),
            false,
        );
        let HaNotice::Update { upserts, removes } = moved else {
            panic!("later event is an update");
        };
        assert!(removes.is_empty());
        assert_eq!(upserts.len(), 1);
        assert_eq!(upserts[0].state, "closing");
        assert_eq!(upserts[0].position, Some(60));
    }

    #[test]
    fn a_change_merges_state_and_a_removal_drops_the_id() {
        let mut book = Book::default();
        book.apply_event(&kitchen_on(), true);
        let changed = book.apply_event(
            &json!({
                "c": {
                    "light.kitchen": {
                        "+": { "s": "off", "a": { "brightness": 10 } },
                        "-": ["a.friendly_name"]
                    }
                }
            }),
            false,
        );
        let HaNotice::Update { upserts, removes } = changed else {
            panic!("later event is an update");
        };
        assert!(removes.is_empty());
        assert_eq!(upserts.len(), 1);
        assert_eq!(upserts[0].state, "off");
        assert_eq!(upserts[0].name, "light.kitchen");
        assert_eq!(upserts[0].brightness, Some(10));

        let removed = book.apply_event(&json!({ "r": ["light.kitchen", "person.guest"] }), false);
        let HaNotice::Update { upserts, removes } = removed else {
            panic!("removal is an update");
        };
        assert!(upserts.is_empty());
        assert_eq!(removes, vec!["light.kitchen".to_string()]);
        assert!(book.project().is_empty());
    }
}
