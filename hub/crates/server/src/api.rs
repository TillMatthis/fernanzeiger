//! Phase 1 HTTP API. MCP will call [`parse_assistant_request`] and the directory.

use std::convert::Infallible;

use axum::extract::{Path, State};
use axum::http::{header, HeaderMap, StatusCode};
use axum::response::sse::{Event, KeepAlive, Sse};
use axum::response::{IntoResponse, Response};
use axum::routing::{delete, get, post};
use axum::{Json, Router};
use fernanzeiger_core::{
    bearer_matches, parse_assistant_request, AssistantRequest, ClockChoice, FrameTarget,
    NewMessage, Priority, QueueError,
};
use fernanzeiger_proto::{Assistant, ClockMode, Look};
use futures_util::stream::unfold;
use serde_json::{json, Value};
use tokio::sync::broadcast;

use crate::frames::AssistDelivery;
use crate::AppState;

pub(crate) fn routes() -> Router<AppState> {
    Router::new()
        .route("/api/v1/frames", get(frames))
        .route("/api/v1/state", get(entity_state))
        .route("/api/v1/assistant", post(assistant))
        .route("/api/v1/messages", get(list_messages).post(post_message))
        .route("/api/v1/messages/{id}", delete(delete_message))
        .route("/api/v1/events", get(events))
}

fn authorize(state: &AppState, headers: &HeaderMap) -> Result<(), Response> {
    let Some(expected) = state.api_token() else {
        return Err(StatusCode::NOT_FOUND.into_response());
    };
    let header = headers
        .get(header::AUTHORIZATION)
        .and_then(|value| value.to_str().ok());
    if bearer_matches(expected, header) {
        Ok(())
    } else {
        Err(unauthorized())
    }
}

fn unauthorized() -> Response {
    (
        StatusCode::UNAUTHORIZED,
        [(header::WWW_AUTHENTICATE, "Bearer")],
        Json(json!({"ok": false, "error": "unauthorized"})),
    )
        .into_response()
}

async fn frames(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Err(response) = authorize(&state, &headers) {
        return response;
    }
    let frames = state.directory().list();
    Json(json!({
        "frames": frames.into_iter().map(|frame| json!({
            "id": frame.id,
            "connected": true,
            "app_version": frame.app_version,
            "protocol_version": frame.protocol_version,
            "screen": {"width": frame.width, "height": frame.height},
            "connected_at_ms": frame.connected_at_ms,
        })).collect::<Vec<_>>()
    }))
    .into_response()
}

async fn entity_state(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Err(response) = authorize(&state, &headers) {
        return response;
    }
    let (_generation, snapshot) = state.catalog().snapshot_parts();
    Json(json!({
        "entities": snapshot.entities,
    }))
    .into_response()
}

async fn assistant(
    State(state): State<AppState>,
    headers: HeaderMap,
    body: Result<Json<Value>, axum::extract::rejection::JsonRejection>,
) -> Response {
    if let Err(response) = authorize(&state, &headers) {
        return response;
    }
    let Json(value) = match body {
        Ok(value) => value,
        Err(_) => {
            return (
                StatusCode::BAD_REQUEST,
                Json(json!({"ok": false, "error": "malformed", "text": "body must be JSON"})),
            )
                .into_response();
        }
    };
    let request = match parse_assistant_request(&value) {
        Ok(request) => request,
        Err(text) => {
            return (
                StatusCode::BAD_REQUEST,
                Json(json!({"ok": false, "error": "malformed", "text": text})),
            )
                .into_response();
        }
    };
    match state
        .directory()
        .send_assistant(&request.target, to_wire(&request))
    {
        AssistDelivery::Missing => {
            let FrameTarget::One(id) = request.target else {
                return StatusCode::NOT_FOUND.into_response();
            };
            (
                StatusCode::NOT_FOUND,
                Json(json!({"ok": false, "error": "frame_not_connected", "frame": id})),
            )
                .into_response()
        }
        AssistDelivery::Sent { delivered, failed } => {
            if failed.is_empty() {
                Json(json!({"ok": true, "delivered": delivered, "failed": failed})).into_response()
            } else {
                (
                    StatusCode::SERVICE_UNAVAILABLE,
                    Json(json!({
                        "ok": false,
                        "error": "frame_busy",
                        "delivered": delivered,
                        "failed": failed,
                    })),
                )
                    .into_response()
            }
        }
    }
}

async fn events(
    State(state): State<AppState>,
    headers: HeaderMap,
) -> Result<Sse<impl futures_util::Stream<Item = Result<Event, Infallible>>>, Response> {
    authorize(&state, &headers)?;
    let rx = state.directory().subscribe();
    let stream = unfold(rx, |mut rx| async move {
        loop {
            match rx.recv().await {
                Ok(event) => {
                    let sse = match Event::default().event(event.name).json_data(event.data) {
                        Ok(event) => event,
                        Err(_) => Event::default().comment("unreadable"),
                    };
                    return Some((Ok(sse), rx));
                }
                Err(broadcast::error::RecvError::Lagged(_)) => continue,
                Err(broadcast::error::RecvError::Closed) => return None,
            }
        }
    });
    Ok(Sse::new(stream).keep_alive(KeepAlive::default()))
}

async fn list_messages(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Err(response) = authorize(&state, &headers) {
        return response;
    }
    let (active, history) = state.inbox().list();
    Json(json!({
        "messages": active.into_iter().map(listed_json).collect::<Vec<_>>(),
        "history": history.into_iter().map(listed_json).collect::<Vec<_>>(),
    }))
    .into_response()
}

async fn post_message(
    State(state): State<AppState>,
    headers: HeaderMap,
    body: Result<Json<Value>, axum::extract::rejection::JsonRejection>,
) -> Response {
    if let Err(response) = authorize(&state, &headers) {
        return response;
    }
    let Json(value) = match body {
        Ok(value) => value,
        Err(_) => {
            return (
                StatusCode::BAD_REQUEST,
                Json(json!({"ok": false, "error": "malformed", "text": "body must be JSON"})),
            )
                .into_response();
        }
    };
    let message = match parse_message(&value) {
        Ok(message) => message,
        Err(text) => {
            return (
                StatusCode::BAD_REQUEST,
                Json(json!({"ok": false, "error": "malformed", "text": text})),
            )
                .into_response();
        }
    };
    match state.inbox().post(message) {
        Ok(result) => Json(json!({
            "ok": true,
            "id": result.id,
            "replaced": result.replaced,
        }))
        .into_response(),
        Err(QueueError::RateLimited) => (
            StatusCode::TOO_MANY_REQUESTS,
            Json(json!({"ok": false, "error": "rate_limited"})),
        )
            .into_response(),
        Err(QueueError::Full) => (
            StatusCode::TOO_MANY_REQUESTS,
            Json(json!({"ok": false, "error": "queue_full"})),
        )
            .into_response(),
        Err(QueueError::EmptyText) => (
            StatusCode::BAD_REQUEST,
            Json(json!({"ok": false, "error": "malformed", "text": "text is empty"})),
        )
            .into_response(),
        Err(QueueError::TitleTooLong) => (
            StatusCode::BAD_REQUEST,
            Json(json!({"ok": false, "error": "malformed", "text": "title is too long"})),
        )
            .into_response(),
    }
}

async fn delete_message(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(id): Path<String>,
) -> Response {
    if let Err(response) = authorize(&state, &headers) {
        return response;
    }
    if state.inbox().delete(&id) {
        Json(json!({"ok": true, "id": id})).into_response()
    } else {
        (
            StatusCode::NOT_FOUND,
            Json(json!({"ok": false, "error": "not_found", "id": id})),
        )
            .into_response()
    }
}

fn parse_message(value: &Value) -> Result<NewMessage, String> {
    let obj = value
        .as_object()
        .ok_or_else(|| "body must be an object".to_string())?;
    for key in obj.keys() {
        if !matches!(
            key.as_str(),
            "text" | "title" | "priority" | "ttl_s" | "sender" | "frame" | "dedupe_key"
        ) {
            return Err(format!("unknown field {key}"));
        }
    }
    let text = obj
        .get("text")
        .and_then(Value::as_str)
        .ok_or_else(|| "text must be a string".to_string())?
        .to_string();
    let title = optional_string(obj.get("title"), "title")?;
    let priority = obj
        .get("priority")
        .and_then(Value::as_str)
        .and_then(Priority::parse)
        .ok_or_else(|| "priority must be info, normal, important, or critical".to_string())?;
    let ttl_s = match obj.get("ttl_s") {
        None => None,
        Some(Value::Number(number)) => Some(
            number
                .as_u64()
                .ok_or_else(|| "ttl_s must be a positive integer".to_string())?,
        ),
        Some(_) => return Err("ttl_s must be a positive integer".to_string()),
    };
    let sender = optional_string(obj.get("sender"), "sender")?.unwrap_or_else(|| "api".to_string());
    let frame = optional_string(obj.get("frame"), "frame")?;
    let dedupe_key = optional_string(obj.get("dedupe_key"), "dedupe_key")?;
    Ok(NewMessage {
        text,
        title,
        priority,
        ttl_s,
        sender,
        frame,
        dedupe_key,
    })
}

fn optional_string(value: Option<&Value>, field: &str) -> Result<Option<String>, String> {
    match value {
        None => Ok(None),
        Some(Value::String(text)) if !text.is_empty() => Ok(Some(text.clone())),
        Some(Value::String(_)) => Err(format!("{field} is empty")),
        Some(_) => Err(format!("{field} must be a string")),
    }
}

fn listed_json(message: fernanzeiger_core::ListedMessage) -> Value {
    json!({
        "id": message.id,
        "text": message.text,
        "title": message.title,
        "priority": message.priority.as_wire(),
        "sender": message.sender,
        "frame": message.frame,
        "dedupe_key": message.dedupe_key,
        "status": message.status,
        "created_ms": message.created_ms,
        "expires_ms": message.expires_ms,
    })
}

fn to_wire(request: &AssistantRequest) -> Assistant {
    Assistant {
        preset: request.preset.clone(),
        sequence: request.sequence.clone(),
        look: request.look.map(|look| Look {
            x: look.x,
            y: look.y,
        }),
        clock: request.clock.map(|clock| match clock {
            ClockChoice::Auto => ClockMode::Auto,
            ClockChoice::Large => ClockMode::Large,
            ClockChoice::Small => ClockMode::Small,
            ClockChoice::Hidden => ClockMode::Hidden,
        }),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use axum::body::Body;
    use axum::http::Request;
    use http_body_util::BodyExt;
    use tower::ServiceExt;

    use crate::router;

    fn app(token: Option<&str>) -> Router {
        let mut state = AppState::standalone();
        if let Some(token) = token {
            state.enable_api(token, true);
        }
        router(state)
    }

    async fn body_of(response: Response) -> Value {
        let bytes = response.into_body().collect().await.unwrap().to_bytes();
        serde_json::from_slice(&bytes).unwrap_or(json!(null))
    }

    #[tokio::test]
    async fn api_is_absent_until_a_token_is_set() {
        let response = app(None)
            .oneshot(
                Request::builder()
                    .uri("/api/v1/frames")
                    .body(Body::empty())
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::NOT_FOUND);
    }

    #[tokio::test]
    async fn frames_require_the_bearer_token() {
        let missing = app(Some("secret"))
            .oneshot(
                Request::builder()
                    .uri("/api/v1/frames")
                    .body(Body::empty())
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(missing.status(), StatusCode::UNAUTHORIZED);

        let wrong = app(Some("secret"))
            .oneshot(
                Request::builder()
                    .uri("/api/v1/state")
                    .header(header::AUTHORIZATION, "Bearer nope")
                    .body(Body::empty())
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(wrong.status(), StatusCode::UNAUTHORIZED);

        let ok = app(Some("secret"))
            .oneshot(
                Request::builder()
                    .uri("/api/v1/frames")
                    .header(header::AUTHORIZATION, "Bearer secret")
                    .body(Body::empty())
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(ok.status(), StatusCode::OK);
        assert_eq!(body_of(ok).await["frames"], json!([]));
    }

    #[tokio::test]
    async fn assistant_rejects_a_bad_body_and_a_missing_frame() {
        let bad = app(Some("secret"))
            .oneshot(
                Request::builder()
                    .method("POST")
                    .uri("/api/v1/assistant")
                    .header(header::AUTHORIZATION, "Bearer secret")
                    .header(header::CONTENT_TYPE, "application/json")
                    .body(Body::from("{}"))
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(bad.status(), StatusCode::BAD_REQUEST);

        let missing = app(Some("secret"))
            .oneshot(
                Request::builder()
                    .method("POST")
                    .uri("/api/v1/assistant")
                    .header(header::AUTHORIZATION, "Bearer secret")
                    .header(header::CONTENT_TYPE, "application/json")
                    .body(Body::from(r#"{"frame":"kueche","preset":"freut_sich"}"#))
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(missing.status(), StatusCode::NOT_FOUND);
        assert_eq!(
            body_of(missing).await["error"],
            json!("frame_not_connected")
        );
    }
}
