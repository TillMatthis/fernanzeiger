//! Entity catalog fed by Home Assistant and read by frame sessions.
//!
//! A removal cannot be expressed as `entity_delta`, so removals publish a
//! fresh snapshot. Upserts publish `entity_delta`.

use std::sync::{Arc, RwLock};

use fernanzeiger_core::{Backend, BackendEntity, BackendNotice, BackendRegistries};
use fernanzeiger_core::{Entity, EntityId, EntityKind, EntityStore};
use fernanzeiger_proto::{
    Deci, EntityDelta, EntityKind as WireKind, EntityState, Layout, Snapshot,
};
use tokio::sync::broadcast;

const LAYOUT_ID: &str = "default";
const EVENT_CAP: usize = 64;

#[derive(Debug, Clone)]
pub(crate) enum CatalogEvent {
    /// Send a full snapshot. `generation` is the catalog generation that produced it.
    Reset(u64),
    Delta {
        generation: u64,
        entities: Vec<EntityState>,
    },
    /// Area / entity registries changed. Frames see no new entities; voice
    /// keyword and tool refreshes re-read the catalog.
    Registry(u64),
}

impl CatalogEvent {
    pub(crate) fn generation(&self) -> u64 {
        match self {
            Self::Reset(generation) | Self::Registry(generation) => *generation,
            Self::Delta { generation, .. } => *generation,
        }
    }
}

#[derive(Clone)]
pub(crate) struct Catalog {
    inner: Arc<RwLock<State>>,
    events: broadcast::Sender<CatalogEvent>,
}

struct State {
    entities: EntityStore,
    registries: BackendRegistries,
    generation: u64,
}

impl Catalog {
    pub(crate) fn new() -> Self {
        let (events, _) = broadcast::channel(EVENT_CAP);
        Self {
            inner: Arc::new(RwLock::new(State {
                entities: EntityStore::new(),
                registries: BackendRegistries::default(),
                generation: 0,
            })),
            events,
        }
    }

    /// Apply notices on a background task. A missed burst is rebuilt from `client`.
    pub(crate) fn follow(&self, backend: std::sync::Arc<dyn Backend>) {
        let catalog = self.clone();
        let mut notices = backend.subscribe();
        let current = backend.entities();
        if !current.is_empty() {
            catalog.apply(BackendNotice::Reset(current));
        }
        catalog.apply_registries(backend.registries());
        let registry_backend = backend.clone();
        let registry_catalog = catalog.clone();
        tokio::spawn(async move {
            loop {
                match notices.recv().await {
                    Ok(notice) => catalog.apply(notice),
                    Err(broadcast::error::RecvError::Lagged(_)) => {
                        catalog.apply(BackendNotice::Reset(backend.entities()));
                    }
                    Err(broadcast::error::RecvError::Closed) => break,
                }
            }
        });
        tokio::spawn(async move {
            let mut registry_notices = registry_backend.subscribe_registries();
            loop {
                match registry_notices.recv().await {
                    Ok(registries) => registry_catalog.apply_registries(registries),
                    Err(broadcast::error::RecvError::Lagged(_)) => {
                        registry_catalog.apply_registries(registry_backend.registries());
                    }
                    Err(broadcast::error::RecvError::Closed) => break,
                }
            }
        });
    }

    /// Store the latest HA area / entity registries and notify voice refresh.
    pub(crate) fn apply_registries(&self, registries: BackendRegistries) {
        let mut state = self.inner.write().expect("catalog");
        if state.registries == registries {
            return;
        }
        state.registries = registries;
        state.generation = state.generation.saturating_add(1);
        let generation = state.generation;
        drop(state);
        let _ = self.events.send(CatalogEvent::Registry(generation));
    }

    /// Latest HA registries (areas + per-entity area/aliases).
    pub(crate) fn registries(&self) -> BackendRegistries {
        self.inner.read().expect("catalog").registries.clone()
    }

    pub(crate) fn apply(&self, notice: BackendNotice) {
        let mut state = self.inner.write().expect("catalog");
        match notice {
            BackendNotice::Reset(entities) => {
                state.entities.clear();
                for entity in entities {
                    if let Some(stored) = to_core(entity) {
                        state.entities.upsert(stored);
                    }
                }
                state.generation = state.generation.saturating_add(1);
                let generation = state.generation;
                drop(state);
                let _ = self.events.send(CatalogEvent::Reset(generation));
            }
            BackendNotice::Update { upserts, removes } => {
                let mut changed = Vec::new();
                for entity in upserts {
                    if let Some(stored) = to_core(entity) {
                        changed.push(to_wire(&stored));
                        state.entities.upsert(stored);
                    }
                }
                let mut removed = false;
                for id in removes {
                    if state.entities.remove(&EntityId::new(id)).is_some() {
                        removed = true;
                    }
                }
                if changed.is_empty() && !removed {
                    return;
                }
                state.generation = state.generation.saturating_add(1);
                let generation = state.generation;
                let event = if removed {
                    CatalogEvent::Reset(generation)
                } else {
                    CatalogEvent::Delta {
                        generation,
                        entities: changed,
                    }
                };
                drop(state);
                let _ = self.events.send(event);
            }
        }
    }

    pub(crate) fn subscribe(&self) -> broadcast::Receiver<CatalogEvent> {
        self.events.subscribe()
    }

    pub(crate) fn len(&self) -> usize {
        self.inner.read().expect("catalog").entities.len()
    }

    pub(crate) fn generation(&self) -> u64 {
        self.inner.read().expect("catalog").generation
    }

    pub(crate) fn snapshot(&self) -> (u64, Vec<EntityState>) {
        let state = self.inner.read().expect("catalog");
        let entities = state.entities.iter().map(to_wire).collect();
        (state.generation, entities)
    }

    pub(crate) fn snapshot_parts(&self) -> (u64, Snapshot) {
        let (generation, entities) = self.snapshot();
        (
            generation,
            Snapshot {
                entities,
                layout: Layout {
                    id: LAYOUT_ID.to_string(),
                },
            },
        )
    }

    pub(crate) fn delta_message(entities: Vec<EntityState>) -> EntityDelta {
        EntityDelta { entities }
    }
}

fn to_core(entity: BackendEntity) -> Option<Entity> {
    Some(Entity {
        id: EntityId::new(entity.id),
        kind: EntityKind::from_domain(&entity.domain)?,
        name: entity.name,
        state: entity.state,
        brightness: entity.brightness,
        position: entity.position,
        current_temperature: entity.current_temperature,
        target_temperature: entity.target_temperature,
        hvac_action: entity.hvac_action,
        unit: entity.unit,
        device_class: entity.device_class,
    })
}

fn to_wire(entity: &Entity) -> EntityState {
    EntityState {
        id: entity.id.as_str().to_string(),
        kind: match entity.kind {
            EntityKind::Light => WireKind::Light,
            EntityKind::Switch => WireKind::Switch,
            EntityKind::Sensor => WireKind::Sensor,
            EntityKind::BinarySensor => WireKind::BinarySensor,
            EntityKind::Climate => WireKind::Climate,
            EntityKind::Scene => WireKind::Scene,
            EntityKind::Cover => WireKind::Cover,
            EntityKind::Fan => WireKind::Fan,
            EntityKind::Todo => WireKind::Todo,
        },
        name: entity.name.clone(),
        state: entity.state.clone(),
        brightness: entity.brightness,
        position: entity.position,
        current_temperature: entity.current_temperature.map(Deci::from_x10),
        target_temperature: entity.target_temperature.map(Deci::from_x10),
        hvac_action: entity.hvac_action.clone(),
        unit: entity.unit.clone(),
        device_class: entity.device_class.clone(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn light(id: &str, state: &str) -> BackendEntity {
        BackendEntity {
            id: id.to_string(),
            domain: "light".to_string(),
            name: "Lamp".to_string(),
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

    #[tokio::test]
    async fn upserts_are_deltas_and_removals_are_snapshots() {
        let catalog = Catalog::new();
        let mut events = catalog.subscribe();
        catalog.apply(BackendNotice::Reset(vec![
            light("light.b", "off"),
            light("light.a", "on"),
            BackendEntity {
                id: "person.guest".to_string(),
                domain: "person".to_string(),
                name: "Guest".to_string(),
                state: "home".to_string(),
                brightness: None,
                position: None,
                current_temperature: None,
                target_temperature: None,
                hvac_action: None,
                unit: None,
                device_class: None,
            },
        ]));
        assert!(matches!(
            events.recv().await.unwrap(),
            CatalogEvent::Reset(_)
        ));
        assert_eq!(catalog.len(), 2);
        let (_, entities) = catalog.snapshot();
        assert_eq!(entities[0].id, "light.a");
        assert_eq!(entities[1].id, "light.b");

        catalog.apply(BackendNotice::Update {
            upserts: vec![light("light.a", "off")],
            removes: Vec::new(),
        });
        match events.recv().await.unwrap() {
            CatalogEvent::Delta { entities, .. } => {
                assert_eq!(entities.len(), 1);
                assert_eq!(entities[0].state, "off");
            }
            other => panic!("upsert must be a delta, got {other:?}"),
        }

        catalog.apply(BackendNotice::Update {
            upserts: Vec::new(),
            removes: vec!["light.a".to_string()],
        });
        assert!(matches!(
            events.recv().await.unwrap(),
            CatalogEvent::Reset(_)
        ));
        assert_eq!(catalog.len(), 1);
        assert_eq!(catalog.snapshot().1[0].id, "light.b");
    }

    #[tokio::test]
    async fn registry_updates_bump_the_generation_without_touching_entities() {
        let catalog = Catalog::new();
        let mut events = catalog.subscribe();
        catalog.apply(BackendNotice::Reset(vec![light("light.a", "on")]));
        assert!(matches!(
            events.recv().await.unwrap(),
            CatalogEvent::Reset(_)
        ));
        let generation = catalog.generation();

        let registries = BackendRegistries {
            areas: vec![fernanzeiger_core::BackendArea {
                area_id: "speisekammer".into(),
                name: "Speisekammer".into(),
                aliases: vec!["Vorratskammer".into()],
            }],
            entities: Vec::new(),
        };
        catalog.apply_registries(registries.clone());
        assert!(matches!(
            events.recv().await.unwrap(),
            CatalogEvent::Registry(g) if g > generation
        ));
        assert_eq!(catalog.registries(), registries);
        // Frames see the same entities; only voice refresh cares about this event.
        assert_eq!(catalog.len(), 1);

        // An unchanged registry is a no-op (no event, no generation bump).
        catalog.apply_registries(registries);
        assert_eq!(catalog.generation(), generation + 1);
        assert!(events.try_recv().is_err());
    }
}
