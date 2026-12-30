//! Crash reports from ESP32 frames (E6). A frame that panicked writes a core dump to its
//! `coredump` flash partition; on the next boot `fz_crash` POSTs it here as JSON
//! (`{"app_version", "logs", "coredump_b64"}`) to `POST /api/v1/frames/:id/crash` and erases
//! the local copy once the hub answers 200. Reports land in `FERNANZEIGER_CRASH_DIR/<id>/`
//! as `<unix-ms>.bin` + `<unix-ms>.json`; `GET /api/v1/crashes` lists them and the frames list
//! shows `last_crash` per connected frame.

use std::path::PathBuf;

use axum::body::Bytes;
use axum::extract::{Path as AxumPath, State};
use axum::http::{HeaderMap, StatusCode};
use axum::response::{IntoResponse, Response};
use axum::routing::{get, post};
use axum::{Json, Router};
use base64::Engine;
use serde_json::{json, Value};

use crate::api::auth_failure;
use crate::AppState;

pub(crate) fn routes() -> Router<AppState> {
    Router::new()
        .route("/api/v1/frames/:id/crash", post(crash_route))
        .route("/api/v1/crashes", get(list_route))
}

fn crash_dir() -> Option<PathBuf> {
    std::env::var_os("FERNANZEIGER_CRASH_DIR").map(PathBuf::from)
}

fn valid_id(id: &str) -> bool {
    !id.is_empty()
        && id
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '-' || c == '_' || c == '.')
        && !id.contains("..")
}

fn not_configured() -> Response {
    (
        StatusCode::NOT_FOUND,
        Json(json!({"ok": false, "error": "crash_not_configured",
                    "text": "FERNANZEIGER_CRASH_DIR is not set"})),
    )
        .into_response()
}

async fn crash_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    AxumPath(id): AxumPath<String>,
    body: Bytes,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    let Some(dir) = crash_dir() else {
        return not_configured();
    };
    if !valid_id(&id) {
        return (
            StatusCode::BAD_REQUEST,
            Json(json!({"ok": false, "error": "bad_id"})),
        )
            .into_response();
    }
    let Ok(report) = serde_json::from_slice::<Value>(&body) else {
        return (
            StatusCode::BAD_REQUEST,
            Json(json!({"ok": false, "error": "bad_json"})),
        )
            .into_response();
    };
    let app_version = report
        .get("app_version")
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_string();
    let logs = report
        .get("logs")
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_string();
    let b64 = report
        .get("coredump_b64")
        .and_then(Value::as_str)
        .unwrap_or("");
    let dump = match base64::engine::general_purpose::STANDARD.decode(b64) {
        Ok(bytes) => bytes,
        Err(_) => {
            return (
                StatusCode::BAD_REQUEST,
                Json(json!({"ok": false, "error": "bad_base64"})),
            )
                .into_response()
        }
    };
    let ts = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_millis())
        .unwrap_or(0);
    let frame_dir = dir.join(&id);
    if let Err(err) = std::fs::create_dir_all(&frame_dir) {
        return (
            StatusCode::INTERNAL_SERVER_ERROR,
            Json(json!({"ok": false, "error": "write_failed", "detail": err.to_string()})),
        )
            .into_response();
    }
    let stem = format!("{ts}");
    if std::fs::write(frame_dir.join(format!("{stem}.bin")), &dump).is_err() {
        return (
            StatusCode::INTERNAL_SERVER_ERROR,
            Json(json!({"ok": false, "error": "write_failed"})),
        )
            .into_response();
    }
    let meta = json!({"frame_id": id, "app_version": app_version, "ts_ms": ts, "size": dump.len(), "logs": logs});
    let _ = std::fs::write(frame_dir.join(format!("{stem}.json")), meta.to_string());
    eprintln!(
        "crash report frame={id} version={app_version} bytes={}",
        dump.len()
    );
    (
        StatusCode::OK,
        Json(json!({"ok": true, "stored": format!("{id}/{stem}.bin")})),
    )
        .into_response()
}

async fn list_route(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    let Some(dir) = crash_dir() else {
        return not_configured();
    };
    let mut reports = Vec::new();
    if let Ok(frames) = std::fs::read_dir(&dir) {
        for frame in frames.flatten() {
            let id = frame.file_name().to_string_lossy().into_owned();
            if !frame.path().is_dir() {
                continue;
            }
            if let Ok(entries) = std::fs::read_dir(frame.path()) {
                for entry in entries.flatten() {
                    let name = entry.file_name().to_string_lossy().into_owned();
                    if let Some(stem) = name.strip_suffix(".json") {
                        if let Ok(text) = std::fs::read_to_string(entry.path()) {
                            if let Ok(meta) = serde_json::from_str::<Value>(&text) {
                                reports.push(json!({
                                    "frame_id": meta.get("frame_id").cloned().unwrap_or(json!(id)),
                                    "app_version": meta.get("app_version").cloned().unwrap_or(Value::Null),
                                    "ts_ms": meta.get("ts_ms").cloned().unwrap_or(Value::Null),
                                    "size": meta.get("size").cloned().unwrap_or(Value::Null),
                                    "report": format!("{id}/{stem}"),
                                }));
                            }
                        }
                    }
                }
            }
        }
    }
    reports.sort_by(|a, b| b["ts_ms"].as_u64().cmp(&a["ts_ms"].as_u64()));
    (
        StatusCode::OK,
        Json(json!({"ok": true, "reports": reports})),
    )
        .into_response()
}

/// Newest stored crash report for a frame id, if any (drives `last_crash` in the frames list).
pub(crate) fn last_crash(id: &str) -> Option<Value> {
    let dir = crash_dir()?;
    let frame_dir = dir.join(id);
    let entries = std::fs::read_dir(frame_dir).ok()?;
    let mut best: Option<(u64, Value)> = None;
    for entry in entries.flatten() {
        let name = entry.file_name().to_string_lossy().into_owned();
        let Some(stem) = name.strip_suffix(".json") else {
            continue;
        };
        let Ok(text) = std::fs::read_to_string(entry.path()) else {
            continue;
        };
        let Ok(meta) = serde_json::from_str::<Value>(&text) else {
            continue;
        };
        let ts = meta.get("ts_ms").and_then(Value::as_u64).unwrap_or(0);
        if best.as_ref().map(|(b, _)| ts > *b).unwrap_or(true) {
            best = Some((
                ts,
                json!({
                    "ts_ms": meta.get("ts_ms").cloned().unwrap_or(Value::Null),
                    "app_version": meta.get("app_version").cloned().unwrap_or(Value::Null),
                    "size": meta.get("size").cloned().unwrap_or(Value::Null),
                    "report": format!("{id}/{stem}"),
                }),
            ));
        }
    }
    best.map(|(_, v)| v)
}

#[cfg(test)]
mod tests {
    use super::*;
    use axum::body::Body;
    use axum::http::header;
    use axum::http::Request;
    use http_body_util::BodyExt;
    use tower::ServiceExt;

    #[tokio::test]
    async fn crash_route_stores_report_and_lists_it() {
        let root = std::env::temp_dir().join(format!("fz-crash-test-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        std::env::set_var("FERNANZEIGER_CRASH_DIR", &root);

        let mut state = AppState::standalone();
        state.enable_api("secret", true);
        let app = routes().with_state(state);
        let post = Request::builder()
            .method("POST")
            .uri("/api/v1/frames/wand-7zoll/crash")
            .header(header::AUTHORIZATION, "Bearer secret")
            .header(header::CONTENT_TYPE, "application/json")
            .body(Body::from(
                r#"{"app_version":"0.1.0","logs":"boot\npanic","coredump_b64":"AAECAw=="}"#,
            ))
            .unwrap();
        let resp = app.clone().oneshot(post).await.unwrap();
        assert_eq!(resp.status(), StatusCode::OK);

        let meta = last_crash("wand-7zoll").expect("stored report");
        assert_eq!(meta["app_version"], "0.1.0");
        assert_eq!(meta["size"], 4);

        let get = Request::builder()
            .uri("/api/v1/crashes")
            .header(header::AUTHORIZATION, "Bearer secret")
            .body(Body::empty())
            .unwrap();
        let resp = app.oneshot(get).await.unwrap();
        let body: Value =
            serde_json::from_slice(&resp.into_body().collect().await.unwrap().to_bytes()).unwrap();
        assert_eq!(body["reports"][0]["frame_id"], "wand-7zoll");

        let _ = std::fs::remove_dir_all(&root);
    }
}
