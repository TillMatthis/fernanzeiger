//! In-memory entity model shared by the HTTP API and MCP.
//!
//! Request checks for the external API live in [`system`] so the MCP server
//! calls the same functions as the HTTP routes.

#![forbid(unsafe_code)]

mod backend;
mod queue;
mod system;

pub use backend::{
    Backend, BackendArea, BackendEntity, BackendEntityRegistryEntry, BackendNotice,
    BackendRegistries, BoxFuture, WeatherNow,
};

pub use queue::{
    in_quiet_hours, ClearReason, Effect, EnqueueResult, ListedMessage, MessageQueue, NewMessage,
    Priority, QueueConfig, QueueError, Show, Surface,
};
pub use system::{
    bearer_matches, parse_assistant_request, AssistantRequest, ClockChoice, FrameTarget, LookAt,
};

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
    Scene,
    Cover,
    Fan,
    Todo,
}

impl EntityKind {
    pub fn as_wire_name(self) -> &'static str {
        match self {
            Self::Light => "light",
            Self::Switch => "switch",
            Self::Sensor => "sensor",
            Self::BinarySensor => "binary_sensor",
            Self::Climate => "climate",
            Self::Scene => "scene",
            Self::Cover => "cover",
            Self::Fan => "fan",
            Self::Todo => "todo",
        }
    }

    /// Home Assistant domain, which is the entity id before the first dot.
    pub fn from_domain(domain: &str) -> Option<Self> {
        match domain {
            "light" => Some(Self::Light),
            "switch" => Some(Self::Switch),
            "sensor" => Some(Self::Sensor),
            "binary_sensor" => Some(Self::BinarySensor),
            "climate" => Some(Self::Climate),
            "scene" => Some(Self::Scene),
            "cover" => Some(Self::Cover),
            "fan" => Some(Self::Fan),
            "todo" => Some(Self::Todo),
            _ => None,
        }
    }
}

/// One device the hub currently knows about.
///
/// `state` is a display string (`on`, `off`, `21.5`). `brightness` is the
/// optional 0–255 level from Home Assistant, omitted when the device has none.
/// `position` is a cover's `current_position`, 0 (closed) to 100 (open).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Entity {
    pub id: EntityId,
    pub kind: EntityKind,
    pub name: String,
    pub state: String,
    pub brightness: Option<u8>,
    pub position: Option<u8>,
    pub current_temperature: Option<i32>,
    pub target_temperature: Option<i32>,
    pub hvac_action: Option<String>,
    /// A sensor's `unit_of_measurement`.
    pub unit: Option<String>,
    /// A sensor's `device_class`.
    pub device_class: Option<String>,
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

    pub fn remove(&mut self, id: &EntityId) -> Option<Entity> {
        self.entities.remove(id)
    }

    pub fn clear(&mut self) {
        self.entities.clear();
    }

    pub fn iter(&self) -> impl Iterator<Item = &Entity> {
        self.entities.values()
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
            brightness: None,
            position: None,
            current_temperature: None,
            target_temperature: None,
            hvac_action: None,
            unit: None,
            device_class: None,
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
        assert!(store.remove(&id).is_some());
        assert!(store.is_empty());
    }

    #[test]
    fn only_panel_domains_are_kept() {
        assert_eq!(EntityKind::from_domain("light"), Some(EntityKind::Light));
        assert_eq!(
            EntityKind::from_domain("binary_sensor"),
            Some(EntityKind::BinarySensor)
        );
        for (domain, kind) in [
            ("scene", EntityKind::Scene),
            ("cover", EntityKind::Cover),
            ("fan", EntityKind::Fan),
            ("todo", EntityKind::Todo),
        ] {
            assert_eq!(EntityKind::from_domain(domain), Some(kind));
            assert_eq!(kind.as_wire_name(), domain);
        }
        assert_eq!(EntityKind::from_domain("person"), None);
    }
}
