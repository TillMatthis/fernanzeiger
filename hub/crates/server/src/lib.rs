//! HTTP entrypoint for the hub.
//!
//! Not built yet: the frame WebSocket (`/frame`), the JSON API (`/api`), and
//! MCP. Those will call [`fernanzeiger_core`]. mDNS advertisement needs host
//! networking and is also later.

#![forbid(unsafe_code)]

use axum::extract::State;
use axum::routing::get;
use axum::{Json, Router};
use fernanzeiger_core::EntityStore;
use fernanzeiger_proto::{accept_inbound, Accept, PROTOCOL_VERSION};
use serde_json::{json, Value};

// Keep the hyper-util pin (see the workspace manifest) in the crate graph.
use hyper_util as _;

#[derive(Clone)]
pub struct AppState {
    pub entities: EntityStore,
}

/// Classify one inbound frame message.
///
/// [`Accept::Reject`] is the envelope to write back. The WebSocket task is not
/// built yet; this is the decision it will make before any state change.
pub fn accept_frame_message(raw: &str, outbound_seq: u64) -> Accept {
    accept_inbound(raw, outbound_seq)
}

pub fn app() -> Router {
    Router::new()
        .route("/health", get(health))
        .with_state(AppState {
            entities: EntityStore::new(),
        })
}

async fn health(State(state): State<AppState>) -> Json<Value> {
    Json(json!({
        "ok": true,
        "service": "fernanzeiger-hub",
        "protocol": PROTOCOL_VERSION,
        "entities": state.entities.len(),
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
