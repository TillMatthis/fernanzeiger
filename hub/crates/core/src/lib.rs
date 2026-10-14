//! In-memory entity model shared by the HTTP API and MCP.

#![forbid(unsafe_code)]

use std::collections::BTreeMap;

/// Hub-local identity, for example `light.kitchen`.
#[derive(Debug, Clone, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct EntityId(String);

impl EntityId {
    pub fn new(id: impl Into<String>) -> Self {
        Self(id.into())
    }

    pub fn as_str(&self) -> &str {
        &self.0
    }
}

/// Same set the protocol spells in snake_case (`binary_sensor`, and so on).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum EntityKind {
    Light,
    Switch,
    Sensor,
    BinarySensor,
    Climate,
}

impl EntityKind {
    pub fn as_wire_name(self) -> &'static str {
        match self {
            Self::Light => "light",
            Self::Switch => "switch",
            Self::Sensor => "sensor",
            Self::BinarySensor => "binary_sensor",
            Self::Climate => "climate",
        }
    }
}

/// One device the hub currently knows about.
///
/// `state` is a display string (`on`, `off`, `21.5`). Typed values belong to a
/// later protocol revision.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Entity {
    pub id: EntityId,
    pub kind: EntityKind,
    pub name: String,
    pub state: String,
}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct EntityStore {
    entities: BTreeMap<EntityId, Entity>,
}

impl EntityStore {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn upsert(&mut self, entity: Entity) {
        self.entities.insert(entity.id.clone(), entity);
    }

    pub fn get(&self, id: &EntityId) -> Option<&Entity> {
        self.entities.get(id)
    }

    pub fn len(&self) -> usize {
        self.entities.len()
    }

    pub fn is_empty(&self) -> bool {
        self.entities.is_empty()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn light(state: &str) -> Entity {
        Entity {
            id: EntityId::new("light.kitchen"),
            kind: EntityKind::Light,
            name: "Kitchen".to_string(),
            state: state.to_string(),
        }
    }

    #[test]
    fn upsert_keeps_one_entity_per_id() {
        let mut store = EntityStore::new();
        let id = EntityId::new("light.kitchen");
        store.upsert(light("off"));
        store.upsert(light("on"));

        assert_eq!(store.len(), 1);
        assert!(!store.is_empty());
        assert_eq!(
            store.get(&id).map(|entity| entity.state.as_str()),
            Some("on")
        );
        assert_eq!(store.get(&EntityId::new("missing")), None);
    }
}
