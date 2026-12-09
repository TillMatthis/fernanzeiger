//! The HA adapter for the core [`Backend`] port (plan W5): wraps a spawned [`HaClient`]
//! and speaks the backend-owned types, so the server depends on the trait, not on HA.

use fernanzeiger_core::{Backend, BackendNotice, BackendRegistries, BoxFuture, WeatherNow};
use serde_json::Value;

use crate::client::{HaClient, HaHandle};

/// [`Backend`] over a Home Assistant WebSocket client.
#[derive(Clone)]
pub struct HaBackend {
    client: HaClient,
}

impl HaBackend {
    pub fn new(client: HaClient) -> Self {
        Self { client }
    }

    /// The underlying handle for HA-specific call paths (voice tools).
    pub fn handle(&self) -> HaHandle {
        self.client.handle()
    }
}

impl Backend for HaBackend {
    fn entities(&self) -> Vec<fernanzeiger_core::BackendEntity> {
        self.client.entities()
    }

    fn subscribe(&self) -> tokio::sync::broadcast::Receiver<BackendNotice> {
        self.client.subscribe()
    }

    fn registries(&self) -> BackendRegistries {
        self.client.registries()
    }

    fn subscribe_registries(&self) -> tokio::sync::broadcast::Receiver<BackendRegistries> {
        self.client.subscribe_registries()
    }

    fn weather_now(&self) -> Vec<WeatherNow> {
        self.handle().weather_now()
    }

    fn call_service<'a>(
        &'a self,
        domain: &'a str,
        service: &'a str,
        entity_id: &'a str,
        data: Value,
    ) -> BoxFuture<'a, Result<(), String>> {
        Box::pin(async move {
            self.handle()
                .call_service(domain, service, entity_id, data)
                .await
        })
    }

    fn call_service_response<'a>(
        &'a self,
        domain: &'a str,
        service: &'a str,
        entity_ids: &'a [&'a str],
        data: Value,
    ) -> BoxFuture<'a, Result<Value, String>> {
        Box::pin(async move {
            self.handle()
                .call_service_response(domain, service, entity_ids, data)
                .await
        })
    }

    fn conversation_response<'a>(
        &'a self,
        text: &'a str,
        language: &'a str,
    ) -> BoxFuture<'a, Result<Value, String>> {
        Box::pin(async move { self.handle().conversation_response(text, language).await })
    }
}
