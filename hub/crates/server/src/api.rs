//! HTTP API on `/api/v1`.
//!
//! Each call is a function from the hub state and a JSON value to an
//! [`ApiOutcome`]. The routes below wrap those functions, and the MCP tools
//! call them too, so a route and a tool cannot drift apart.

use std::convert::Infallible;

use axum::extract::{Path, Query, State};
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
use crate::session::parse_service_parts;
use crate::AppState;

/// Sender recorded for a message that names none, per entry point.
pub(crate) const HTTP_SENDER: &str = "api";

/// Status and JSON body of one API call. HTTP sends it unchanged. MCP reports
/// a status that is not a success as `isError`.
pub(crate) struct ApiOutcome {
    pub(crate) status: StatusCode,
    pub(crate) body: Value,
}

impl ApiOutcome {
    pub(crate) fn ok(body: Value) -> Self {
        Self {
            status: StatusCode::OK,
            body,
        }
    }

    fn fail(status: StatusCode, body: Value) -> Self {
        Self { status, body }
    }

    fn malformed(text: impl Into<String>) -> Self {
        Self::fail(
            StatusCode::BAD_REQUEST,
            json!({"ok": false, "error": "malformed", "text": text.into()}),
        )
    }
}

impl IntoResponse for ApiOutcome {
    fn into_response(self) -> Response {
        (self.status, Json(self.body)).into_response()
    }
}

pub(crate) fn routes(state: &AppState) -> Router<AppState> {
    Router::new()
        .route("/api/v1/frames", get(frames))
        .route("/api/v1/state", get(entity_state_route))
        .route("/api/v1/assistant", post(assistant))
        .route(
            "/api/v1/messages",
            get(list_messages_route).post(post_message),
        )
        .route("/api/v1/messages/:id", delete(delete_message_route))
        .route("/api/v1/messages/:id/wait", get(wait_message_route))
        .route("/api/v1/service", post(service_route))
        .route("/api/v1/play_sound", post(play_sound_route))
        .route("/api/v1/speak", post(speak_route))
        .route("/api/v1/templates", get(templates_route))
        .route(
            "/api/v1/templates/:frame_id",
            get(template_route)
                .put(put_template_route)
                .delete(delete_template_route),
        )
        .route("/api/v1/events", get(events))
        .route("/api/v1/pairing", get(pairing_route))
        .route(
            "/api/v1/pairing/:frame_id/approve",
            post(approve_pairing_route),
        )
        .route(
            "/api/v1/pairing/:frame_id/reject",
            post(reject_pairing_route),
        )
        .route("/api/v1/frames/:id/revoke", post(revoke_frame_route))
        .route("/api/v1/frames/:id/rotate", post(rotate_frame_route))
        .merge(crate::firmware::routes())
        .merge(crate::assets::routes())
        .merge(crate::crash::routes())
        .merge(crate::mcp::routes(state))
}

/// Pending pairing requests and paired frames. Codes are never listed; they
/// are returned once by `approve`.
pub(crate) fn list_pairing(state: &AppState) -> ApiOutcome {
    let pairing = state.pairing();
    ApiOutcome::ok(json!({
        "ok": true,
        "pairing_required": pairing.requires_token(),
        "pending": pairing.list_pending().into_iter().map(|p| json!({
            "frame_id": p.frame_id,
            "app_version": p.app_version,
            "screen": {"width": p.width, "height": p.height},
            "created_at_ms": p.created_at_ms,
            "expires_in_s": p.expires_in_s,
            "approved": p.approved,
            "attempts_left": p.attempts_left,
        })).collect::<Vec<_>>(),
        "paired": pairing.list_paired().into_iter().map(|p| json!({
            "frame_id": p.frame_id,
            "app_version": p.app_version,
            "screen": {"width": p.width, "height": p.height},
            "approved_at_ms": p.approved_at_ms,
        })).collect::<Vec<_>>(),
    }))
}

/// Approve a pending frame: returns the one-time code to show to the user,
/// who types it on the frame's keypad. `404` when nothing is pending.
pub(crate) fn approve_pairing(state: &AppState, frame_id: &str) -> ApiOutcome {
    match state.pairing().approve(frame_id) {
        Some((code, expires_in_s)) => ApiOutcome::ok(json!({
            "ok": true,
            "frame_id": frame_id,
            "code": code,
            "expires_in_s": expires_in_s,
        })),
        None => ApiOutcome::fail(
            StatusCode::NOT_FOUND,
            json!({"ok": false, "error": "not_found", "text": "no pending pairing request for this frame"}),
        ),
    }
}

/// Reject a pending frame: it is unpaired and must start joining again.
pub(crate) fn reject_pairing(state: &AppState, frame_id: &str) -> ApiOutcome {
    if state.pairing().reject(frame_id) {
        ApiOutcome::ok(json!({"ok": true, "frame_id": frame_id}))
    } else {
        ApiOutcome::fail(
            StatusCode::NOT_FOUND,
            json!({"ok": false, "error": "not_found", "frame_id": frame_id}),
        )
    }
}

/// Revoke a paired frame: its token stops working immediately.
pub(crate) fn revoke_frame(state: &AppState, frame_id: &str) -> ApiOutcome {
    if state.pairing().revoke(frame_id) {
        ApiOutcome::ok(json!({"ok": true, "frame_id": frame_id}))
    } else {
        ApiOutcome::fail(
            StatusCode::NOT_FOUND,
            json!({"ok": false, "error": "not_found", "frame_id": frame_id}),
        )
    }
}

/// Issue a fresh token for a paired frame; returned once, the old one dies.
pub(crate) fn rotate_frame(state: &AppState, frame_id: &str) -> ApiOutcome {
    match state.pairing().rotate(frame_id) {
        Some(token) => ApiOutcome::ok(json!({"ok": true, "frame_id": frame_id, "token": token})),
        None => ApiOutcome::fail(
            StatusCode::NOT_FOUND,
            json!({"ok": false, "error": "not_found", "frame_id": frame_id}),
        ),
    }
}

async fn pairing_route(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    list_pairing(&state).into_response()
}

async fn approve_pairing_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(frame_id): Path<String>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    approve_pairing(&state, &frame_id).into_response()
}

async fn reject_pairing_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(frame_id): Path<String>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    reject_pairing(&state, &frame_id).into_response()
}

async fn revoke_frame_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(frame_id): Path<String>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    revoke_frame(&state, &frame_id).into_response()
}

async fn rotate_frame_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(frame_id): Path<String>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    rotate_frame(&state, &frame_id).into_response()
}

/// `None` when the request may go on. Otherwise the response to send: `404`
/// while the API is off, `401` for a missing or wrong bearer token.
pub(crate) fn auth_failure(state: &AppState, headers: &HeaderMap) -> Option<Response> {
    let Some(expected) = state.api_token() else {
        return Some(StatusCode::NOT_FOUND.into_response());
    };
    let header = headers
        .get(header::AUTHORIZATION)
        .and_then(|value| value.to_str().ok());
    if bearer_matches(expected, header) {
        None
    } else {
        Some(unauthorized())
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

/// The request body as JSON, or the `400` to send back.
fn json_body(
    body: Result<Json<Value>, axum::extract::rejection::JsonRejection>,
) -> Result<Value, ApiOutcome> {
    body.map(|Json(value)| value)
        .map_err(|_| ApiOutcome::malformed("body must be JSON"))
}

/// Connected frames.
pub(crate) fn list_frames(state: &AppState) -> ApiOutcome {
    let frames = state.directory().list();
    ApiOutcome::ok(json!({
        "frames": frames.into_iter().map(|frame| json!({
            "id": frame.id,
            "connected": true,
            "app_version": frame.app_version,
            "protocol_version": frame.protocol_version,
            "screen": {"width": frame.width, "height": frame.height},
            "features": frame.features,
            "connected_at_ms": frame.connected_at_ms,
            "last_crash": crate::crash::last_crash(&frame.id),
        })).collect::<Vec<_>>()
    }))
}

/// The entity snapshot.
pub(crate) fn entity_state(state: &AppState) -> ApiOutcome {
    let (_generation, snapshot) = state.catalog().snapshot_parts();
    ApiOutcome::ok(json!({
        "entities": snapshot.entities,
    }))
}

/// Map a cue delivery onto an API outcome. Only a named frame can be missing;
/// `all` with nobody connected is a `Sent` with empty lists.
fn delivery_outcome(result: AssistDelivery, target: &FrameTarget) -> ApiOutcome {
    match result {
        AssistDelivery::Missing => {
            let frame = match target {
                FrameTarget::One(id) => Some(id.clone()),
                FrameTarget::All => None,
            };
            ApiOutcome::fail(
                StatusCode::NOT_FOUND,
                json!({"ok": false, "error": "frame_not_connected", "frame": frame}),
            )
        }
        AssistDelivery::Sent { delivered, failed } if failed.is_empty() => {
            ApiOutcome::ok(json!({"ok": true, "delivered": delivered, "failed": failed}))
        }
        AssistDelivery::Sent { delivered, failed } => ApiOutcome::fail(
            StatusCode::SERVICE_UNAVAILABLE,
            json!({
                "ok": false,
                "error": "frame_busy",
                "delivered": delivered,
                "failed": failed,
            }),
        ),
    }
}

/// An assistant cue for one frame or all of them.
pub(crate) fn set_assistant(state: &AppState, value: &Value) -> ApiOutcome {
    let request = match parse_assistant_request(value) {
        Ok(request) => request,
        Err(text) => return ApiOutcome::malformed(text),
    };
    let outcome = state
        .directory()
        .send_assistant(&request.target, to_wire(&request));
    delivery_outcome(outcome, &request.target)
}

/// Play a built-in sound on one frame's speaker or all of them.
///
/// Body: `{ "sound": "chime", "frame"?: "panel" | "all", "priority"?: "info|normal|important|critical" }`.
/// The priority decides quiet-hours muting on the frame (everything but
/// `critical` is muted at night).
pub(crate) fn play_sound(state: &AppState, value: &Value) -> ApiOutcome {
    let obj = match value.as_object() {
        Some(obj) => obj,
        None => return ApiOutcome::malformed("body must be an object"),
    };
    for key in obj.keys() {
        if !matches!(key.as_str(), "frame" | "sound" | "priority") {
            return ApiOutcome::malformed(format!("unknown field {key}"));
        }
    }
    let sound = match obj.get("sound") {
        Some(Value::String(sound)) if !sound.is_empty() && sound.chars().count() <= 64 => {
            sound.clone()
        }
        Some(Value::String(_)) => return ApiOutcome::malformed("sound is empty or too long"),
        _ => return ApiOutcome::malformed("sound must be a string"),
    };
    let priority = match obj.get("priority") {
        None => Priority::Normal,
        Some(Value::String(text)) => match Priority::parse(text) {
            Some(priority) => priority,
            None => {
                return ApiOutcome::malformed(
                    "priority must be info, normal, important, or critical",
                )
            }
        },
        Some(_) => return ApiOutcome::malformed("priority must be a string"),
    };
    let target = match obj.get("frame") {
        None => FrameTarget::All,
        Some(Value::String(frame)) if frame == "all" => FrameTarget::All,
        Some(Value::String(frame)) if !frame.is_empty() => FrameTarget::One(frame.clone()),
        _ => return ApiOutcome::malformed("frame must be a frame id or \"all\""),
    };
    let wire_priority = match priority {
        Priority::Info => fernanzeiger_proto::MessagePriority::Info,
        Priority::Normal => fernanzeiger_proto::MessagePriority::Normal,
        Priority::Important => fernanzeiger_proto::MessagePriority::Important,
        Priority::Critical => fernanzeiger_proto::MessagePriority::Critical,
    };
    let cue = crate::frames::FrameCue::PlaySound(fernanzeiger_proto::PlaySound {
        sound,
        priority: Some(wire_priority),
    });
    // Only frames that listed `audio_out` in hello get the message; v1 parsers
    // reject message types they do not know.
    let frames = state.directory().list();
    match &target {
        FrameTarget::All => {
            let mut delivered = Vec::new();
            let mut failed = Vec::new();
            let mut skipped = Vec::new();
            for frame in frames {
                if !frame.has_feature(fernanzeiger_proto::FEATURE_AUDIO_OUT) {
                    skipped.push(frame.id);
                    continue;
                }
                match state
                    .directory()
                    .send_cue(&FrameTarget::One(frame.id.clone()), cue.clone())
                {
                    AssistDelivery::Sent {
                        delivered: d,
                        failed: f,
                    } => {
                        delivered.extend(d);
                        failed.extend(f);
                    }
                    AssistDelivery::Missing => {}
                }
            }
            if !failed.is_empty() {
                return ApiOutcome::fail(
                    StatusCode::SERVICE_UNAVAILABLE,
                    json!({"ok": false, "error": "frame_busy", "delivered": delivered, "failed": failed, "skipped": skipped}),
                );
            }
            ApiOutcome::ok(
                json!({"ok": true, "delivered": delivered, "failed": failed, "skipped": skipped}),
            )
        }
        FrameTarget::One(id) => {
            let Some(frame) = frames.iter().find(|f| f.id == *id) else {
                return ApiOutcome::fail(
                    StatusCode::NOT_FOUND,
                    json!({"ok": false, "error": "frame_not_connected", "frame": id}),
                );
            };
            if !frame.has_feature(fernanzeiger_proto::FEATURE_AUDIO_OUT) {
                return ApiOutcome::fail(
                    StatusCode::BAD_REQUEST,
                    json!({"ok": false, "error": "frame_has_no_audio_out", "frame": id}),
                );
            }
            delivery_outcome(
                state
                    .directory()
                    .send_cue(&FrameTarget::One(id.clone()), cue),
                &target,
            )
        }
    }
}

/// Enqueue a message. `default_sender` names the entry point when the body has
/// no `sender`.
pub(crate) fn send_message(state: &AppState, value: &Value, default_sender: &str) -> ApiOutcome {
    let message = match parse_message(value, default_sender) {
        Ok(message) => message,
        Err(text) => return ApiOutcome::malformed(text),
    };
    match state.inbox().post(message) {
        Ok(result) => ApiOutcome::ok(json!({
            "ok": true,
            "id": result.id,
            "replaced": result.replaced,
        })),
        Err(QueueError::RateLimited) => ApiOutcome::fail(
            StatusCode::TOO_MANY_REQUESTS,
            json!({"ok": false, "error": "rate_limited"}),
        ),
        Err(QueueError::Full) => ApiOutcome::fail(
            StatusCode::TOO_MANY_REQUESTS,
            json!({"ok": false, "error": "queue_full"}),
        ),
        Err(QueueError::EmptyText) => ApiOutcome::malformed("text is empty"),
        Err(QueueError::TitleTooLong) => ApiOutcome::malformed("title is too long"),
    }
}

/// Active and finished messages.
pub(crate) fn list_messages(state: &AppState) -> ApiOutcome {
    let (active, history) = state.inbox().list();
    ApiOutcome::ok(json!({
        "messages": active.into_iter().map(listed_json).collect::<Vec<_>>(),
        "history": history.into_iter().map(listed_json).collect::<Vec<_>>(),
    }))
}

/// Call one Home Assistant service, the same call a frame `command` makes.
///
/// Body: `{ "entity_id": "light.kitchen", "service": "light.turn_on", "data": {...} }`.
/// `data` is optional and must be an object. `503` when HA is not configured or
/// unreachable, `504` on timeout, `502` for a service call HA rejected.
pub(crate) async fn call_service(state: &AppState, value: &Value) -> ApiOutcome {
    let (entity_id, domain, service, data) = match parse_service_request(value) {
        Ok(parts) => parts,
        Err(text) => return ApiOutcome::malformed(text),
    };
    let Some(backend) = state.backend() else {
        return ApiOutcome::fail(
            StatusCode::SERVICE_UNAVAILABLE,
            json!({"ok": false, "error": fernanzeiger_ha::NOT_CONFIGURED}),
        );
    };
    match backend
        .call_service(&domain, &service, &entity_id, data)
        .await
    {
        Ok(()) => ApiOutcome::ok(json!({
            "ok": true,
            "entity_id": entity_id,
            "service": format!("{domain}.{service}"),
        })),
        Err(error) => {
            let status = match error.as_str() {
                fernanzeiger_ha::UNAVAILABLE => StatusCode::SERVICE_UNAVAILABLE,
                fernanzeiger_ha::TIMEOUT => StatusCode::GATEWAY_TIMEOUT,
                _ => StatusCode::BAD_GATEWAY,
            };
            ApiOutcome::fail(status, json!({"ok": false, "error": error}))
        }
    }
}

/// Validate the service-call body. Field names match the frame `command`.
fn parse_service_request(value: &Value) -> Result<(String, String, String, Value), String> {
    let obj = value
        .as_object()
        .ok_or_else(|| "body must be an object".to_string())?;
    for key in obj.keys() {
        if !matches!(key.as_str(), "entity_id" | "service" | "data") {
            return Err(format!("unknown field {key}"));
        }
    }
    let entity_id = obj
        .get("entity_id")
        .and_then(Value::as_str)
        .filter(|id| !id.is_empty())
        .ok_or_else(|| "entity_id must be a non-empty string".to_string())?
        .to_string();
    let service = obj
        .get("service")
        .and_then(Value::as_str)
        .filter(|service| !service.is_empty())
        .ok_or_else(|| "service must be a non-empty string".to_string())?;
    let data = obj.get("data").cloned().unwrap_or(Value::Null);
    let (domain, name, data) = parse_service_parts(service, &data)?;
    Ok((entity_id, domain.to_string(), name.to_string(), data))
}

/// The fallback template and every per-frame template.
pub(crate) fn list_templates(state: &AppState) -> ApiOutcome {
    let (fallback, frames) = state.layouts().list_all();
    ApiOutcome::ok(json!({
        "fallback": fallback,
        "frames": frames
            .into_iter()
            .map(|(frame_id, config)| json!({"frame_id": frame_id, "config": config}))
            .collect::<Vec<_>>(),
    }))
}

/// The template stored for one frame.
pub(crate) fn get_template(state: &AppState, frame_id: &str) -> ApiOutcome {
    match state.layouts().get_frame(frame_id) {
        Some(config) => ApiOutcome::ok(json!({"frame_id": frame_id, "config": config})),
        None => ApiOutcome::fail(
            StatusCode::NOT_FOUND,
            json!({"ok": false, "error": "not_found", "frame_id": frame_id}),
        ),
    }
}

/// Validate and store a template for one frame, then push the new `config` to
/// the frame when it is connected. The body is the template object itself (the
/// same JSON as a `<frame_id>.json` file) and must name this frame.
pub(crate) fn set_template(state: &AppState, frame_id: &str, value: &Value) -> ApiOutcome {
    if !value.is_object() {
        return ApiOutcome::malformed("body must be the template object");
    }
    let text = serde_json::to_string(value).expect("value serializes");
    let config = match crate::layout::parse_template(&text) {
        Ok(config) => config,
        Err(err) => return ApiOutcome::malformed(err),
    };
    let template_frame = config
        .template
        .as_ref()
        .map(|template| template.frame_id.clone())
        .unwrap_or_default();
    if template_frame != frame_id {
        return ApiOutcome::fail(
            StatusCode::BAD_REQUEST,
            json!({
                "ok": false,
                "error": "frame_id_mismatch",
                "frame_id": frame_id,
                "template_frame_id": template_frame,
            }),
        );
    }
    let delivered = state.set_frame_template(frame_id, config);
    ApiOutcome::ok(json!({
        "ok": true,
        "frame_id": frame_id,
        "delivered": delivered,
    }))
}

/// Remove a per-frame template so the frame gets the fallback again.
pub(crate) fn delete_template(state: &AppState, frame_id: &str) -> ApiOutcome {
    match state.remove_frame_template(frame_id) {
        Some(delivered) => ApiOutcome::ok(json!({
            "ok": true,
            "frame_id": frame_id,
            "delivered": delivered,
        })),
        None => ApiOutcome::fail(
            StatusCode::NOT_FOUND,
            json!({"ok": false, "error": "not_found", "frame_id": frame_id}),
        ),
    }
}

/// Speak a text on one frame's (or all frames') speaker: synthesize with the
/// configured Wyoming TTS, resample to 16 kHz, and stream `speak_start` +
/// binary PCM chunks + `speak_done` to each `audio_out` frame.
///
/// Body: `{ "text", "frame"?: id|"all", "priority"?: info|normal|important|critical }`.
/// Quiet hours mute everything but `critical` (`muted: true`, nothing sent).
/// `503` when no TTS is configured, `502` when synthesis fails.
pub(crate) async fn speak(state: &AppState, value: &Value) -> ApiOutcome {
    let obj = match value.as_object() {
        Some(obj) => obj,
        None => return ApiOutcome::malformed("body must be an object"),
    };
    for key in obj.keys() {
        if !matches!(key.as_str(), "frame" | "text" | "priority") {
            return ApiOutcome::malformed(format!("unknown field {key}"));
        }
    }
    let text = match obj.get("text") {
        Some(Value::String(text)) if !text.is_empty() && text.chars().count() <= 4096 => {
            text.clone()
        }
        Some(Value::String(_)) => return ApiOutcome::malformed("text is empty or too long"),
        _ => return ApiOutcome::malformed("text must be a non-empty string"),
    };
    let priority = match obj.get("priority") {
        None => Priority::Normal,
        Some(Value::String(p)) => match Priority::parse(p) {
            Some(priority) => priority,
            None => {
                return ApiOutcome::malformed(
                    "priority must be info, normal, important, or critical",
                )
            }
        },
        Some(_) => return ApiOutcome::malformed("priority must be a string"),
    };
    let target = match obj.get("frame") {
        None => FrameTarget::All,
        Some(Value::String(frame)) if frame == "all" => FrameTarget::All,
        Some(Value::String(frame)) if !frame.is_empty() => FrameTarget::One(frame.clone()),
        _ => return ApiOutcome::malformed("frame must be a frame id or \"all\""),
    };

    // Quiet hours mute announcements unless they are critical.
    let muted = state.inbox().is_quiet() && priority != Priority::Critical;
    let frames = state.directory().list();
    let targets: Vec<&crate::frames::FrameInfo> = match &target {
        FrameTarget::All => frames
            .iter()
            .filter(|f| f.has_feature(fernanzeiger_proto::FEATURE_AUDIO_OUT))
            .collect(),
        FrameTarget::One(id) => match frames.iter().find(|f| &f.id == id) {
            None => {
                return ApiOutcome::fail(
                    StatusCode::NOT_FOUND,
                    json!({"ok": false, "error": "frame_not_connected", "frame": id}),
                )
            }
            Some(frame) => {
                if !frame.has_feature(fernanzeiger_proto::FEATURE_AUDIO_OUT) {
                    return ApiOutcome::fail(
                        StatusCode::BAD_REQUEST,
                        json!({"ok": false, "error": "frame_has_no_audio_out", "frame": id}),
                    );
                }
                vec![frame]
            }
        },
    };
    let skipped: Vec<String> = match &target {
        FrameTarget::All => frames
            .iter()
            .filter(|f| !f.has_feature(fernanzeiger_proto::FEATURE_AUDIO_OUT))
            .map(|f| f.id.clone())
            .collect(),
        FrameTarget::One(_) => Vec::new(),
    };
    if muted || targets.is_empty() {
        return ApiOutcome::ok(json!({
            "ok": true,
            "muted": muted,
            "delivered": [],
            "failed": [],
            "skipped": skipped,
        }));
    }

    let Some(voice) = state.voice() else {
        return ApiOutcome::fail(
            StatusCode::SERVICE_UNAVAILABLE,
            json!({"ok": false, "error": "tts_not_configured"}),
        );
    };
    let (pcm, rate) =
        match fernanzeiger_voice::synthesize(&voice.tts_host, voice.tts_port, &text).await {
            Ok(out) => out,
            Err(err) => {
                return ApiOutcome::fail(
                    StatusCode::BAD_GATEWAY,
                    json!({"ok": false, "error": format!("tts_failed: {err}")}),
                )
            }
        };
    let pcm = fernanzeiger_voice::resample_s16le_mono(&pcm, rate, fernanzeiger_voice::SAMPLE_RATE);
    let samples = pcm.len() / 2;

    let mut delivered = Vec::new();
    let mut failed = Vec::new();
    for frame in targets {
        let mut ok = true;
        let send = |cue: crate::frames::FrameCue| {
            matches!(
                state
                    .directory()
                    .send_cue(&FrameTarget::One(frame.id.clone()), cue),
                AssistDelivery::Sent { failed, .. } if failed.is_empty()
            )
        };
        ok &= send(crate::frames::FrameCue::SpeakStart(
            fernanzeiger_proto::SpeakStart {
                text: Some(text.clone()),
            },
        ));
        // ~64 ms chunks: 2048 samples * 2 bytes at 16 kHz.
        for chunk in pcm.chunks(2048 * 2) {
            if !ok {
                break;
            }
            ok &= send(crate::frames::FrameCue::SpeakPcm(chunk.to_vec()));
        }
        if ok {
            ok &= send(crate::frames::FrameCue::SpeakDone(
                fernanzeiger_proto::SpeakDone {},
            ));
        }
        if ok {
            delivered.push(frame.id.clone());
        } else {
            failed.push(frame.id.clone());
        }
    }
    if !failed.is_empty() {
        return ApiOutcome::fail(
            StatusCode::SERVICE_UNAVAILABLE,
            json!({
                "ok": false,
                "error": "frame_busy",
                "delivered": delivered,
                "failed": failed,
                "skipped": skipped,
            }),
        );
    }
    ApiOutcome::ok(json!({
        "ok": true,
        "muted": false,
        "delivered": delivered,
        "failed": failed,
        "skipped": skipped,
        "samples": samples,
        "rate": fernanzeiger_voice::SAMPLE_RATE,
    }))
}

/// Long-poll one message until it finishes (acked / expired / deleted) or the
/// timeout. `finished` is false on timeout; the message is still returned.
/// `404` when no message with that id exists (active or history).
pub(crate) async fn wait_for_message(state: &AppState, id: &str, timeout_s: u64) -> ApiOutcome {
    const MAX_WAIT_S: u64 = 30;
    let wait = std::time::Duration::from_secs(timeout_s.clamp(1, MAX_WAIT_S));
    let deadline = tokio::time::Instant::now() + wait;
    let mut changes = state.inbox().subscribe_changes();
    loop {
        let (active, history) = state.inbox().list();
        let found = active.iter().chain(history.iter()).find(|m| m.id == id);
        let Some(message) = found else {
            return ApiOutcome::fail(
                StatusCode::NOT_FOUND,
                json!({"ok": false, "error": "not_found", "id": id}),
            );
        };
        if is_finished_status(&message.status) {
            return ApiOutcome::ok(json!({
                "ok": true,
                "finished": true,
                "message": listed_json(message.clone()),
            }));
        }
        let remaining = deadline.saturating_duration_since(tokio::time::Instant::now());
        if remaining.is_zero() {
            return ApiOutcome::ok(json!({
                "ok": true,
                "finished": false,
                "message": listed_json(message.clone()),
            }));
        }
        match tokio::time::timeout(remaining, changes.recv()).await {
            Ok(Ok(_)) | Ok(Err(tokio::sync::broadcast::error::RecvError::Lagged(_))) => {}
            Ok(Err(tokio::sync::broadcast::error::RecvError::Closed)) | Err(_) => {
                return ApiOutcome::ok(json!({
                    "ok": true,
                    "finished": false,
                    "message": listed_json(message.clone()),
                }));
            }
        }
    }
}

fn is_finished_status(status: &str) -> bool {
    matches!(status, "acked" | "expired" | "deleted")
}

/// Remove a message that has not finished yet.
pub(crate) fn delete_message(state: &AppState, id: &str) -> ApiOutcome {
    if state.inbox().delete(id) {
        ApiOutcome::ok(json!({"ok": true, "id": id}))
    } else {
        ApiOutcome::fail(
            StatusCode::NOT_FOUND,
            json!({"ok": false, "error": "not_found", "id": id}),
        )
    }
}

async fn frames(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    list_frames(&state).into_response()
}

async fn entity_state_route(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    entity_state(&state).into_response()
}

async fn assistant(
    State(state): State<AppState>,
    headers: HeaderMap,
    body: Result<Json<Value>, axum::extract::rejection::JsonRejection>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    match json_body(body) {
        Ok(value) => set_assistant(&state, &value).into_response(),
        Err(outcome) => outcome.into_response(),
    }
}

async fn events(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    let rx = state.directory().subscribe();
    let stream = unfold(rx, |mut rx| async move {
        loop {
            match rx.recv().await {
                Ok(event) => {
                    let sse = match Event::default().event(event.name).json_data(event.data) {
                        Ok(event) => event,
                        Err(_) => Event::default().comment("unreadable"),
                    };
                    return Some((Ok::<_, Infallible>(sse), rx));
                }
                Err(broadcast::error::RecvError::Lagged(_)) => continue,
                Err(broadcast::error::RecvError::Closed) => return None,
            }
        }
    });
    Sse::new(stream)
        .keep_alive(KeepAlive::default())
        .into_response()
}

async fn list_messages_route(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    list_messages(&state).into_response()
}

async fn post_message(
    State(state): State<AppState>,
    headers: HeaderMap,
    body: Result<Json<Value>, axum::extract::rejection::JsonRejection>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    match json_body(body) {
        Ok(value) => send_message(&state, &value, HTTP_SENDER).into_response(),
        Err(outcome) => outcome.into_response(),
    }
}

async fn delete_message_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(id): Path<String>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    delete_message(&state, &id).into_response()
}

async fn service_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    body: Result<Json<Value>, axum::extract::rejection::JsonRejection>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    match json_body(body) {
        Ok(value) => call_service(&state, &value).await.into_response(),
        Err(outcome) => outcome.into_response(),
    }
}

async fn play_sound_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    body: Result<Json<Value>, axum::extract::rejection::JsonRejection>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    match json_body(body) {
        Ok(value) => play_sound(&state, &value).into_response(),
        Err(outcome) => outcome.into_response(),
    }
}

async fn speak_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    body: Result<Json<Value>, axum::extract::rejection::JsonRejection>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    match json_body(body) {
        Ok(value) => speak(&state, &value).await.into_response(),
        Err(outcome) => outcome.into_response(),
    }
}

async fn templates_route(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    list_templates(&state).into_response()
}

async fn template_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(frame_id): Path<String>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    get_template(&state, &frame_id).into_response()
}

async fn put_template_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(frame_id): Path<String>,
    body: Result<Json<Value>, axum::extract::rejection::JsonRejection>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    match json_body(body) {
        Ok(value) => set_template(&state, &frame_id, &value).into_response(),
        Err(outcome) => outcome.into_response(),
    }
}

async fn delete_template_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(frame_id): Path<String>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    delete_template(&state, &frame_id).into_response()
}

#[derive(Debug, serde::Deserialize)]
struct WaitQuery {
    timeout_s: Option<u64>,
}

async fn wait_message_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(id): Path<String>,
    Query(query): Query<WaitQuery>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    wait_for_message(&state, &id, query.timeout_s.unwrap_or(10))
        .await
        .into_response()
}

fn parse_message(value: &Value, default_sender: &str) -> Result<NewMessage, String> {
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
    let sender =
        optional_string(obj.get("sender"), "sender")?.unwrap_or_else(|| default_sender.to_string());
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
        "action": message.action,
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
    async fn service_route_validates_the_body_and_reports_a_missing_ha() {
        let post = |body: &str| {
            app(Some("secret")).oneshot(
                Request::builder()
                    .method("POST")
                    .uri("/api/v1/service")
                    .header(header::AUTHORIZATION, "Bearer secret")
                    .header(header::CONTENT_TYPE, "application/json")
                    .body(Body::from(body.to_string()))
                    .unwrap(),
            )
        };

        // Malformed bodies are 400 before HA is even consulted.
        for body in [
            "not json",
            r#"{"entity_id": "light.kitchen"}"#,
            r#"{"entity_id": "", "service": "light.turn_on"}"#,
            r#"{"entity_id": "light.kitchen", "service": "turn_on"}"#,
            r#"{"entity_id": "light.kitchen", "service": "light.turn_on", "data": [1]}"#,
            r#"{"entity_id": "light.kitchen", "service": "light.turn_on", "extra": 1}"#,
        ] {
            let response = post(body).await.unwrap();
            assert_eq!(response.status(), StatusCode::BAD_REQUEST, "body: {body}");
            assert_eq!(body_of(response).await["error"], json!("malformed"));
        }

        // Valid body, but the standalone hub has no Home Assistant: 503.
        let response = post(r#"{"entity_id": "light.kitchen", "service": "light.turn_on", "data": {"brightness": 80}}"#)
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::SERVICE_UNAVAILABLE);
        let body = body_of(response).await;
        assert_eq!(body["ok"], json!(false));
        assert_eq!(body["error"], json!(fernanzeiger_ha::NOT_CONFIGURED));

        // The route is behind the token like the others.
        let response = app(Some("secret"))
            .oneshot(
                Request::builder()
                    .method("POST")
                    .uri("/api/v1/service")
                    .header(header::CONTENT_TYPE, "application/json")
                    .body(Body::from(
                        r#"{"entity_id": "light.kitchen", "service": "light.turn_on"}"#,
                    ))
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::UNAUTHORIZED);
    }

    const PANEL_TEMPLATE: &str = r#"{
        "version": 1,
        "frame_id": "panel-1",
        "pages": [{"id": "home", "title": "Home", "type": "grid", "widgets": [
            {"id": "licht", "kind": "light", "entity_id": "light.kitchen", "col": 0, "row": 0, "w": 1, "h": 1}
        ]}],
        "rail": [{"page": "home", "icon": "house", "label": "Home"}],
        "idle": {"home_page": "home"},
        "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30}
    }"#;

    #[tokio::test]
    async fn templates_validate_store_and_delete_over_http() {
        let router = app(Some("secret"));
        let call = |method: &str, path: &str, body: Option<&str>| {
            router.clone().oneshot(
                Request::builder()
                    .method(method)
                    .uri(path)
                    .header(header::AUTHORIZATION, "Bearer secret")
                    .header(header::CONTENT_TYPE, "application/json")
                    .body(Body::from(body.unwrap_or("").to_string()))
                    .unwrap(),
            )
        };

        // Nothing stored yet.
        let response = call("GET", "/api/v1/templates/panel-1", None)
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::NOT_FOUND);

        // Invalid JSON shape and a template for another frame are 400.
        let response = call("PUT", "/api/v1/templates/panel-1", Some(r#"{"version":1}"#))
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::BAD_REQUEST);
        let other = PANEL_TEMPLATE.replace("panel-1", "panel-2");
        let response = call("PUT", "/api/v1/templates/panel-1", Some(&other))
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::BAD_REQUEST);
        assert_eq!(body_of(response).await["error"], json!("frame_id_mismatch"));

        // Store: no frame connected, so delivered is empty.
        let response = call("PUT", "/api/v1/templates/panel-1", Some(PANEL_TEMPLATE))
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::OK);
        let body = body_of(response).await;
        assert_eq!(body["ok"], json!(true));
        assert_eq!(body["delivered"], json!([]));

        // Read it back, and list it.
        let response = call("GET", "/api/v1/templates/panel-1", None)
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::OK);
        let body = body_of(response).await;
        assert_eq!(body["config"]["template"]["frame_id"], json!("panel-1"));
        let response = call("GET", "/api/v1/templates", None).await.unwrap();
        let body = body_of(response).await;
        assert_eq!(body["frames"][0]["frame_id"], json!("panel-1"));

        // Delete, then it is gone.
        let response = call("DELETE", "/api/v1/templates/panel-1", None)
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::OK);
        let response = call("DELETE", "/api/v1/templates/panel-1", None)
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::NOT_FOUND);
        let response = call("GET", "/api/v1/templates/panel-1", None)
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::NOT_FOUND);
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

        let nobody = app(Some("secret"))
            .oneshot(
                Request::builder()
                    .method("POST")
                    .uri("/api/v1/assistant")
                    .header(header::AUTHORIZATION, "Bearer secret")
                    .header(header::CONTENT_TYPE, "application/json")
                    .body(Body::from(r#"{"preset":"freut_sich"}"#))
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(nobody.status(), StatusCode::OK);
        assert_eq!(body_of(nobody).await["delivered"], json!([]));
    }
}
