//! The backend port (plan W5): everything the hub needs from a home-automation upstream —
//! entities, area/entity registries, service calls, conversation — behind one trait.
//! `fernanzeiger-ha` is the first adapter; ioBroker / KNX plug in later without touching
//! the server. Types here are backend-owned, so an adapter maps its native model onto them.

use std::future::Future;
use std::pin::Pin;

use serde_json::Value;

/// Boxed future for the async trait methods (no async-trait dependency).
pub type BoxFuture<'a, T> = Pin<Box<dyn Future<Output = T> + Send + 'a>>;

/// One entity of the upstream, as the frame is allowed to see it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct BackendEntity {
    pub id: String,
    pub domain: String,
    pub name: String,
    pub state: String,
    /// `brightness` attribute, 0–255, when present.
    pub brightness: Option<u8>,
    /// Cover `current_position`, 0 (closed) to 100 (open), when present.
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

/// What changed in one upstream state event.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum BackendNotice {
    /// Full catalog, including after a reconnect. An empty list clears the frame.
    Reset(Vec<BackendEntity>),
    /// Upserts and ids that disappeared. The protocol has no removal list.
    Update {
        upserts: Vec<BackendEntity>,
        removes: Vec<String>,
    },
}

/// One area of the upstream: `area_id`, display `name`, and spoken aliases.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct BackendArea {
    pub area_id: String,
    pub name: String,
    pub aliases: Vec<String>,
}

/// One entity registry entry: which area it belongs to and its aliases.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct BackendEntityRegistryEntry {
    pub entity_id: String,
    pub area_id: Option<String>,
    pub aliases: Vec<String>,
}

/// Both registries as last seen from the upstream. Generic source for spoken room labels:
/// whatever areas/aliases the instance has are used — nothing house-specific.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct BackendRegistries {
    pub areas: Vec<BackendArea>,
    pub entities: Vec<BackendEntityRegistryEntry>,
}

impl BackendRegistries {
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

    /// Aliases registered for one entity.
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
    pub fn entity_area_map(&self) -> std::collections::BTreeMap<String, String> {
        let mut map = std::collections::BTreeMap::new();
        for entry in &self.entities {
            if let Some(area_id) = &entry.area_id {
                if let Some(name) = self.area_name(area_id) {
                    map.insert(entry.entity_id.clone(), name.to_string());
                }
            }
        }
        map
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

/// The upstream a hub talks to. Snapshots and subscriptions are synchronous (they read
/// shared state); calls are boxed futures because the trait must stay object-safe.
pub trait Backend: Send + Sync + 'static {
    /// Full entity catalog right now.
    fn entities(&self) -> Vec<BackendEntity>;
    /// State changes: a `Reset` after (re)connect, then `Update`s.
    fn subscribe(&self) -> tokio::sync::broadcast::Receiver<BackendNotice>;
    /// Area / entity registries right now (spoken room labels, aliases).
    fn registries(&self) -> BackendRegistries;
    /// Registry changes (re-fetch triggers).
    fn subscribe_registries(&self) -> tokio::sync::broadcast::Receiver<BackendRegistries>;
    /// Current weather readings kept beside the panel domains.
    fn weather_now(&self) -> Vec<WeatherNow>;
    /// `domain.service` on one entity. Err text is the ack error code (for example
    /// `home_assistant_unavailable` from the HA adapter, or a generic one from another).
    fn call_service<'a>(
        &'a self,
        domain: &'a str,
        service: &'a str,
        entity_id: &'a str,
        data: Value,
    ) -> BoxFuture<'a, Result<(), String>>;
    /// `domain.service` with `return_response`; the value is `result.response`.
    fn call_service_response<'a>(
        &'a self,
        domain: &'a str,
        service: &'a str,
        entity_ids: &'a [&'a str],
        data: Value,
    ) -> BoxFuture<'a, Result<Value, String>>;
    /// Run the assistant on `text`. Returns the response object (with `response_type`,
    /// `speech`, `data`); classify it for miss/success on the hub side.
    fn conversation_response<'a>(
        &'a self,
        text: &'a str,
        language: &'a str,
    ) -> BoxFuture<'a, Result<Value, String>>;
}

#[cfg(test)]
mod tests {
    use super::*;

    struct MockBackend;

    impl Backend for MockBackend {
        fn entities(&self) -> Vec<BackendEntity> {
            vec![BackendEntity {
                id: "light.kueche".into(),
                domain: "light".into(),
                name: "Küche".into(),
                state: "on".into(),
                brightness: Some(200),
                position: None,
                current_temperature: None,
                target_temperature: None,
                hvac_action: None,
                unit: None,
                device_class: None,
            }]
        }
        fn subscribe(&self) -> tokio::sync::broadcast::Receiver<BackendNotice> {
            tokio::sync::broadcast::channel(4).1
        }
        fn registries(&self) -> BackendRegistries {
            BackendRegistries {
                areas: vec![BackendArea {
                    area_id: "a1".into(),
                    name: "Küche".into(),
                    aliases: vec!["Kochen".into()],
                }],
                entities: vec![BackendEntityRegistryEntry {
                    entity_id: "light.kueche".into(),
                    area_id: Some("a1".into()),
                    aliases: vec!["Deckenlicht".into()],
                }],
            }
        }
        fn subscribe_registries(&self) -> tokio::sync::broadcast::Receiver<BackendRegistries> {
            tokio::sync::broadcast::channel(4).1
        }
        fn weather_now(&self) -> Vec<WeatherNow> {
            Vec::new()
        }
        fn call_service<'a>(
            &'a self,
            _domain: &'a str,
            _service: &'a str,
            _entity_id: &'a str,
            _data: Value,
        ) -> BoxFuture<'a, Result<(), String>> {
            Box::pin(async { Ok(()) })
        }
        fn call_service_response<'a>(
            &'a self,
            _domain: &'a str,
            _service: &'a str,
            _entity_ids: &'a [&'a str],
            _data: Value,
        ) -> BoxFuture<'a, Result<Value, String>> {
            Box::pin(async { Ok(Value::Null) })
        }
        fn conversation_response<'a>(
            &'a self,
            _text: &'a str,
            _language: &'a str,
        ) -> BoxFuture<'a, Result<Value, String>> {
            Box::pin(async { Ok(serde_json::json!({"response_type": "error"})) })
        }
    }

    #[tokio::test]
    async fn a_backend_is_usable_through_a_trait_object() {
        let backend: std::sync::Arc<dyn Backend> = std::sync::Arc::new(MockBackend);
        assert_eq!(backend.entities()[0].id, "light.kueche");
        assert_eq!(backend.registries().area_labels(), vec!["Kochen", "Küche"]);
        assert_eq!(
            backend.registries().entity_aliases("light.kueche"),
            vec!["Deckenlicht".to_string()]
        );
        backend
            .call_service("light", "turn_on", "light.kueche", Value::Null)
            .await
            .expect("call");
        let response = backend
            .conversation_response("hallo", "de")
            .await
            .expect("conv");
        assert_eq!(response["response_type"], "error");
    }
}
