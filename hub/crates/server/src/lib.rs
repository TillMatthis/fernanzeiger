//! HTTP entrypoint for the hub.
//!
//! `/frame` is the panel WebSocket. The process also advertises
//! `_fernanzeiger._tcp` when it is started from `main`. `/api` and MCP are later.

#![forbid(unsafe_code)]

mod catalog;
mod feeds;
mod layout;
mod mdns;
mod session;

use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Arc;

use axum::extract::ws::WebSocketUpgrade;
use axum::extract::State;
use axum::response::IntoResponse;
use axum::routing::get;
use axum::{Json, Router};
use fernanzeiger_proto::{accept_inbound, Accept, Config, PROTOCOL_VERSION};
use serde_json::{json, Value};
use tokio::net::TcpListener;

// Keep the hyper-util pin (see the workspace manifest) in the crate graph.
use hyper_util as _;

pub use fernanzeiger_ha::HaConfig;
pub use layout::{empty_layout, load_template};
pub use mdns::advertise;

#[derive(Clone)]
pub struct AppState {
    catalog: catalog::Catalog,
    feeds: feeds::Feeds,
    frames: Arc<AtomicUsize>,
    ha: Option<fernanzeiger_ha::HaHandle>,
    layout: Config,
}

impl AppState {
    /// Hub with an empty snapshot and `home_assistant_not_configured` acks.
    pub fn standalone() -> Self {
        Self {
            catalog: catalog::Catalog::new(),
            feeds: feeds::Feeds::new(),
            frames: Arc::new(AtomicUsize::new(0)),
            ha: None,
            layout: layout::empty_layout(),
        }
    }

    /// Replace the template sent after each `hello`.
    pub fn set_layout(&mut self, layout: Config) {
        self.layout = layout;
        self.start_feeds();
    }

    /// Poll forecasts and calendar events when both Home Assistant and a template exist.
    fn start_feeds(&self) {
        let Some(ha) = self.ha.clone() else {
            return;
        };
        let Some(template) = self.layout.template.clone() else {
            return;
        };
        self.feeds.follow(ha, template);
    }

    /// Spawn the Home Assistant client and feed its entities into the catalog.
    ///
    /// The handle is installed before the router clones this state.
    pub fn with_home_assistant(config: HaConfig) -> Self {
        let mut state = Self::standalone();
        let client = fernanzeiger_ha::HaClient::spawn(config);
        state.ha = Some(client.handle());
        state.catalog.follow(client);
        state.start_feeds();
        state
    }
}

/// Classify one inbound frame message.
///
/// [`Accept::Reject`] is the envelope to write back. The session closes after
/// the fatal codes in [`fernanzeiger_proto::ErrorCode::closes_session`].
pub fn accept_frame_message(raw: &str, outbound_seq: u64) -> Accept {
    accept_inbound(raw, outbound_seq)
}

pub fn app() -> Router {
    router(AppState::standalone())
}

pub fn router(state: AppState) -> Router {
    Router::new()
        .route("/health", get(health))
        .route("/frame", get(frame_socket))
        .with_state(state)
}

/// Serve a standalone hub on an already-bound listener.
pub async fn serve_on(listener: TcpListener) -> std::io::Result<()> {
    axum::serve(listener, app()).await
}

/// Serve `state` on an already-bound listener.
pub async fn serve_with(listener: TcpListener, state: AppState) -> std::io::Result<()> {
    axum::serve(listener, router(state)).await
}

async fn frame_socket(State(state): State<AppState>, ws: WebSocketUpgrade) -> impl IntoResponse {
    let frames = Arc::clone(&state.frames);
    let catalog = state.catalog.clone();
    let ha = state.ha.clone();
    let layout = state.layout.clone();
    let feeds = state.feeds.clone();
    ws.on_upgrade(move |socket| session::run(socket, frames, catalog, ha, layout, feeds))
}

async fn health(State(state): State<AppState>) -> Json<Value> {
    Json(json!({
        "ok": true,
        "service": "fernanzeiger-hub",
        "protocol": PROTOCOL_VERSION,
        "entities": state.catalog.len(),
        "frames": state.frames.load(Ordering::Relaxed),
    }))
}

#[cfg(test)]
mod tests {
    use super::*;
    use axum::body::Body;
    use axum::http::{Request, StatusCode};
    use http_body_util::BodyExt;
    use tower::ServiceExt;

    #[tokio::test]
    async fn health_reports_the_protocol_version() {
        let response = app()
            .oneshot(
                Request::builder()
                    .uri("/health")
                    .body(Body::empty())
                    .unwrap(),
            )
            .await
            .unwrap();

        assert_eq!(response.status(), StatusCode::OK);
        let bytes = response.into_body().collect().await.unwrap().to_bytes();
        let body: Value = serde_json::from_slice(&bytes).unwrap();
        assert_eq!(body["ok"], json!(true));
        assert_eq!(body["service"], "fernanzeiger-hub");
        assert_eq!(body["protocol"], PROTOCOL_VERSION);
        assert_eq!(body["entities"], 0);
        assert_eq!(body["frames"], 0);
    }

    #[test]
    fn mismatched_version_is_an_error_reply() {
        let accept = accept_frame_message(r#"{"t":"hello","v":9,"seq":1}"#, 1);
        let Accept::Reject(envelope) = accept else {
            panic!("v9 must be rejected");
        };
        assert_eq!(envelope.t, "error");
        assert_eq!(envelope.v, PROTOCOL_VERSION);
        assert_eq!(envelope.seq, 1);
        let body = envelope.body.expect("error body");
        assert_eq!(body["code"], "version_mismatch");
        assert_eq!(body["peer_v"], 9);
    }

    #[test]
    fn store_kinds_match_protocol_kinds() {
        use fernanzeiger_core::EntityKind as StoreKind;
        use fernanzeiger_proto::EntityKind as WireKind;

        let pairs = [
            (StoreKind::Light, WireKind::Light),
            (StoreKind::Switch, WireKind::Switch),
            (StoreKind::Sensor, WireKind::Sensor),
            (StoreKind::BinarySensor, WireKind::BinarySensor),
            (StoreKind::Climate, WireKind::Climate),
        ];
        for (store, wire) in pairs {
            assert_eq!(
                serde_json::Value::String(store.as_wire_name().to_string()),
                serde_json::to_value(wire).unwrap()
            );
        }
    }
}
