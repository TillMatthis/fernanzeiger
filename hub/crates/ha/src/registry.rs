//! Home Assistant area / entity registries, fetched over the socket.
//!
//! The registries are the generic source for spoken room labels: area names
//! plus area aliases (Assist) and per-entity aliases. Nothing here is tied
//! to one house — whatever areas/aliases the HA instance has are used.

use serde_json::Value;

/// WS command that lists the area registry.
pub const AREA_REGISTRY_LIST: &str = "config/area_registry/list";
/// WS command that lists the entity registry.
pub const ENTITY_REGISTRY_LIST: &str = "config/entity_registry/list";
/// Event bus types that mean "a registry changed, re-fetch".
pub const AREA_REGISTRY_UPDATED: &str = "area_registry_updated";
pub const ENTITY_REGISTRY_UPDATED: &str = "entity_registry_updated";

// Backend-owned registry types (plan W5): aliases to the core model.
pub type HaArea = fernanzeiger_core::BackendArea;
pub type EntityRegistryEntry = fernanzeiger_core::BackendEntityRegistryEntry;
pub type HaRegistries = fernanzeiger_core::BackendRegistries;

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
        let areas = parse_areas(&value);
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
        let entities = parse_entity_registry(&value);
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
        assert!(parse_areas(&json!({})).is_empty());
        assert!(parse_areas(&json!([{"no_area_id": 1}])).is_empty());
        assert!(parse_entity_registry(&json!("nope")).is_empty());
        let registries = HaRegistries::default();
        assert!(registries.area_labels().is_empty());
        assert!(registries.all_entity_aliases().is_empty());
    }
}
