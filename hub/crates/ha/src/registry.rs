//! Home Assistant area / entity registries, fetched over the socket.
//!
//! The registries are the generic source for spoken room labels: area names
//! plus area aliases (Assist) and per-entity aliases. Nothing here is tied
//! to one house — whatever areas/aliases the HA instance has are used.

use std::collections::BTreeMap;

use serde_json::Value;

/// WS command that lists the area registry.
pub const AREA_REGISTRY_LIST: &str = "config/area_registry/list";
/// WS command that lists the entity registry.
pub const ENTITY_REGISTRY_LIST: &str = "config/entity_registry/list";
/// Event bus types that mean "a registry changed, re-fetch".
pub const AREA_REGISTRY_UPDATED: &str = "area_registry_updated";
pub const ENTITY_REGISTRY_UPDATED: &str = "entity_registry_updated";

/// One HA area: `area_id`, display `name`, and Assist aliases.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HaArea {
    pub area_id: String,
    pub name: String,
    pub aliases: Vec<String>,
}

/// One entity registry entry: which area it belongs to and its aliases.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct EntityRegistryEntry {
    pub entity_id: String,
    pub area_id: Option<String>,
    pub aliases: Vec<String>,
}

/// Both registries as last seen on the socket.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct HaRegistries {
    pub areas: Vec<HaArea>,
    pub entities: Vec<EntityRegistryEntry>,
}

impl HaRegistries {
    /// Every spoken area label: area names plus area aliases, deduped.
    pub fn area_labels(&self) -> Vec<String> {
        let mut set = std::collections::BTreeSet::new();
        for area in &self.areas {
            push_label(&mut set, &area.name);
            for alias in &area.aliases {
                push_label(&mut set, alias);
            }
        }
        set.into_iter().collect()
    }

    /// Area display name for an `area_id`.
    pub fn area_name(&self, area_id: &str) -> Option<&str> {
        self.areas
            .iter()
            .find(|area| area.area_id == area_id)
            .map(|area| area.name.as_str())
    }

    /// Display name of the area an entity belongs to, when the registries know it.
    pub fn entity_area_name(&self, entity_id: &str) -> Option<String> {
        let entry = self.entities.iter().find(|e| e.entity_id == entity_id)?;
        let area_id = entry.area_id.as_ref()?;
        self.area_name(area_id).map(str::to_string)
    }

    /// Assist aliases registered for one entity.
    pub fn entity_aliases(&self, entity_id: &str) -> Vec<String> {
        self.entities
            .iter()
            .find(|e| e.entity_id == entity_id)
            .map(|entry| entry.aliases.clone())
            .unwrap_or_default()
    }

    /// All entity aliases across the registry (for the STT keyword bag).
    pub fn all_entity_aliases(&self) -> Vec<String> {
        let mut set = std::collections::BTreeSet::new();
        for entry in &self.entities {
            for alias in &entry.aliases {
                push_label(&mut set, alias);
            }
        }
        set.into_iter().collect()
    }

    /// entity_id → area display name map for catalog enrichment.
    pub fn entity_area_map(&self) -> BTreeMap<String, String> {
        let mut map = BTreeMap::new();
        for entry in &self.entities {
            if let Some(area_id) = &entry.area_id {
                if let Some(name) = self.area_name(area_id) {
                    map.insert(entry.entity_id.clone(), name.to_string());
                }
            }
        }
        map
    }

    /// Parse the `result` of `config/area_registry/list`.
    pub fn parse_areas(value: &Value) -> Vec<HaArea> {
        let Some(items) = value.as_array() else {
            return Vec::new();
        };
        items
            .iter()
            .filter_map(|item| {
                let area_id = item.get("area_id")?.as_str()?.to_string();
                let name = item
                    .get("name")
                    .and_then(Value::as_str)
                    .filter(|name| !name.trim().is_empty())
                    .unwrap_or(&area_id)
                    .to_string();
                let aliases = string_list(item.get("aliases"));
                Some(HaArea {
                    area_id,
                    name,
                    aliases,
                })
            })
            .collect()
    }

    /// Parse the `result` of `config/entity_registry/list`.
    pub fn parse_entity_registry(value: &Value) -> Vec<EntityRegistryEntry> {
        let Some(items) = value.as_array() else {
            return Vec::new();
        };
        items
            .iter()
            .filter_map(|item| {
                let entity_id = item.get("entity_id")?.as_str()?.to_string();
                let area_id = item
                    .get("area_id")
                    .and_then(Value::as_str)
                    .filter(|id| !id.is_empty())
                    .map(str::to_string);
                let aliases = string_list(item.get("aliases"));
                Some(EntityRegistryEntry {
                    entity_id,
                    area_id,
                    aliases,
                })
            })
            .collect()
    }
}

fn push_label(set: &mut std::collections::BTreeSet<String>, label: &str) {
    let trimmed = label.trim();
    if !trimmed.is_empty()
        && !trimmed.contains('\n')
        && !trimmed.contains('\r')
        && !trimmed.contains('\0')
    {
        set.insert(trimmed.to_string());
    }
}

fn string_list(value: Option<&Value>) -> Vec<String> {
    value
        .and_then(Value::as_array)
        .map(|items| {
            items
                .iter()
                .filter_map(Value::as_str)
                .filter(|text| !text.trim().is_empty())
                .map(str::to_string)
                .collect()
        })
        .unwrap_or_default()
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn parses_areas_with_aliases() {
        let value = json!([
            { "area_id": "speisekammer", "name": "Speisekammer", "aliases": ["Vorratskammer", "Speise"] },
            { "area_id": "wintergarten", "name": "Wintergarten", "aliases": [] },
            { "area_id": "no_name", "aliases": ["Abstellraum"] }
        ]);
        let areas = HaRegistries::parse_areas(&value);
        assert_eq!(areas.len(), 3);
        assert_eq!(areas[0].name, "Speisekammer");
        assert_eq!(areas[0].aliases, vec!["Vorratskammer", "Speise"]);
        // Missing name falls back to the area_id.
        assert_eq!(areas[2].name, "no_name");

        let registries = HaRegistries {
            areas,
            entities: Vec::new(),
        };
        let labels = registries.area_labels();
        assert!(labels.contains(&"Speisekammer".to_string()));
        assert!(labels.contains(&"Vorratskammer".to_string()));
        assert!(labels.contains(&"Wintergarten".to_string()));
        assert!(labels.contains(&"Abstellraum".to_string()));
    }

    #[test]
    fn parses_entity_registry_with_area_and_aliases() {
        let value = json!([
            { "entity_id": "light.speisekammer_decke", "area_id": "speisekammer",
              "aliases": ["Speisenlicht"], "platform": "hue" },
            { "entity_id": "light.oben", "area_id": null, "aliases": [] }
        ]);
        let entities = HaRegistries::parse_entity_registry(&value);
        assert_eq!(entities.len(), 2);
        assert_eq!(entities[0].area_id.as_deref(), Some("speisekammer"));
        assert_eq!(entities[0].aliases, vec!["Speisenlicht"]);
        assert_eq!(entities[1].area_id, None);

        let registries = HaRegistries {
            areas: vec![HaArea {
                area_id: "speisekammer".into(),
                name: "Speisekammer".into(),
                aliases: vec![],
            }],
            entities,
        };
        assert_eq!(
            registries.entity_area_name("light.speisekammer_decke"),
            Some("Speisekammer".to_string())
        );
        assert_eq!(registries.entity_area_name("light.oben"), None);
        assert_eq!(
            registries.entity_aliases("light.speisekammer_decke"),
            vec!["Speisenlicht".to_string()]
        );
        assert_eq!(
            registries.all_entity_aliases(),
            vec!["Speisenlicht".to_string()]
        );
        assert_eq!(
            registries.entity_area_map().get("light.speisekammer_decke"),
            Some(&"Speisekammer".to_string())
        );
    }

    #[test]
    fn malformed_results_parse_to_empty() {
        assert!(HaRegistries::parse_areas(&json!({})).is_empty());
        assert!(HaRegistries::parse_areas(&json!([{"no_area_id": 1}])).is_empty());
        assert!(HaRegistries::parse_entity_registry(&json!("nope")).is_empty());
        let registries = HaRegistries::default();
        assert!(registries.area_labels().is_empty());
        assert!(registries.all_entity_aliases().is_empty());
    }
}
