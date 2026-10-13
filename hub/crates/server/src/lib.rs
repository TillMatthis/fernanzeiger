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
use fernanzeiger_proto::PROTOCOL_VERSION;
use serde_json::{json, Value};

// Keep the hyper-util pin (see the workspace manifest) in the crate graph.
use hyper_util as _;

#[derive(Clone)]
pub struct AppState {
    pub entities: EntityStore,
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
}
