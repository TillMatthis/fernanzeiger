//! Home Assistant WebSocket client.
//!
//! A long-lived access token authenticates the socket. The hub subscribes to
//! compressed entity state and forwards `call_service` and
//! `conversation/process` (HouseBrain transport for voice plan Step 3). No
//! socket is opened until [`HaClient::spawn`]. The access token is never
//! written to a log.

#![forbid(unsafe_code)]

mod backend;
mod backoff;
mod client;
mod config;
mod entities;
mod registry;
mod schedule;

pub use backend::HaBackend;
pub use client::{HaClient, HaHandle};
pub use config::HaConfig;
pub use entities::{HaEntity, HaNotice, WeatherNow};
pub use registry::{
    parse_areas, parse_entity_registry, EntityRegistryEntry, HaArea, HaRegistries,
    AREA_REGISTRY_LIST, AREA_REGISTRY_UPDATED, ENTITY_REGISTRY_LIST, ENTITY_REGISTRY_UPDATED,
};
pub use schedule::{parse_events_response, parse_forecast_response, ForecastPoint, ParsedEvent};

/// `command` ack when `FERNANZEIGER_HA_URL` or `FERNANZEIGER_HA_TOKEN` is unset.
pub const NOT_CONFIGURED: &str = "home_assistant_not_configured";
/// `command` ack when the Home Assistant socket is down.
pub const UNAVAILABLE: &str = "home_assistant_unavailable";
/// `command` ack when a service call exceeds [`CALL_TIMEOUT`].
pub const TIMEOUT: &str = "home_assistant_timeout";
/// `command` ack when `service` is not `domain.name`.
pub const INVALID_SERVICE: &str = "invalid_service";

/// How long [`HaHandle::call_service`] waits for a result message.
pub const CALL_TIMEOUT: std::time::Duration = std::time::Duration::from_secs(8);
