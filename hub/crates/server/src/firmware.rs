//! Firmware images for ESP32 frames (E6, `ota` feature). `FERNANZEIGER_FIRMWARE_DIR` holds one
//! `<board>.bin` per board plus an optional `<board>.json` manifest `{"version": "x.y.z",
//! "sha256": "…"}` (sha256 of the .bin; IDF also verifies the image's embedded hash on the device,
//! so this is informational). `GET /api/v1/firmware` lists the boards, `GET /api/v1/firmware/:board`
//! is the small metadata document a frame polls to decide on an update, `…/bin` is the image.

use std::path::{Path, PathBuf};

use axum::extract::{Path as AxumPath, State};
use axum::http::{header, HeaderMap, StatusCode};
use axum::response::{IntoResponse, Response};
use axum::routing::get;
use axum::{Json, Router};
use serde_json::{json, Value};

use crate::api::auth_failure;
use crate::AppState;

pub(crate) fn routes() -> Router<AppState> {
    Router::new()
        .route("/api/v1/firmware", get(list_route))
        .route("/api/v1/firmware/:board", get(meta_route))
        .route("/api/v1/firmware/:board/bin", get(bin_route))
}

struct Image {
    board: String,
    path: PathBuf,
    version: String,
    sha256: Option<String>,
    size: u64,
}

fn firmware_dir() -> Option<PathBuf> {
    std::env::var_os("FERNANZEIGER_FIRMWARE_DIR").map(PathBuf::from)
}

fn valid_board(board: &str) -> bool {
    !board.is_empty()
        && board
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '-' || c == '_' || c == '.')
        && !board.contains("..")
}

fn load_image(dir: &Path, board: &str) -> Option<Image> {
    if !valid_board(board) {
        return None;
    }
    let path = dir.join(format!("{board}.bin"));
    let meta = std::fs::metadata(&path).ok()?;
    if !meta.is_file() {
        return None;
    }
    let mut version = "0.0.0".to_string();
    let mut sha256 = None;
    if let Ok(text) = std::fs::read_to_string(dir.join(format!("{board}.json"))) {
        if let Ok(manifest) = serde_json::from_str::<Value>(&text) {
            if let Some(v) = manifest.get("version").and_then(Value::as_str) {
                version = v.to_string();
            }
            if let Some(s) = manifest.get("sha256").and_then(Value::as_str) {
                sha256 = Some(s.to_string());
            }
        }
    }
    Some(Image {
        board: board.to_string(),
        path,
        version,
        sha256,
        size: meta.len(),
    })
}

fn image_json(image: &Image) -> Value {
    json!({
        "board": image.board,
        "version": image.version,
        "sha256": image.sha256,
        "size": image.size,
        "bin_url": format!("/api/v1/firmware/{}/bin", image.board),
    })
}

fn not_configured() -> Response {
    (
        StatusCode::NOT_FOUND,
        Json(json!({"ok": false, "error": "firmware_not_configured",
                    "text": "FERNANZEIGER_FIRMWARE_DIR is not set"})),
    )
        .into_response()
}

async fn list_route(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    let Some(dir) = firmware_dir() else {
        return not_configured();
    };
    let mut boards = Vec::new();
    if let Ok(entries) = std::fs::read_dir(&dir) {
        for entry in entries.flatten() {
            let name = entry.file_name().to_string_lossy().into_owned();
            if let Some(board) = name.strip_suffix(".bin") {
                if let Some(image) = load_image(&dir, board) {
                    boards.push(image_json(&image));
                }
            }
        }
    }
    boards.sort_by(|a, b| a["board"].as_str().cmp(&b["board"].as_str()));
    (StatusCode::OK, Json(json!({"ok": true, "boards": boards}))).into_response()
}

async fn meta_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    AxumPath(board): AxumPath<String>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    let Some(dir) = firmware_dir() else {
        return not_configured();
    };
    match load_image(&dir, &board) {
        Some(image) => {
            let mut body = image_json(&image);
            body["ok"] = json!(true);
            (StatusCode::OK, Json(body)).into_response()
        }
        None => (
            StatusCode::NOT_FOUND,
            Json(json!({"ok": false, "error": "unknown_board", "board": board})),
        )
            .into_response(),
    }
}

async fn bin_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    AxumPath(board): AxumPath<String>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    let Some(dir) = firmware_dir() else {
        return not_configured();
    };
    let Some(image) = load_image(&dir, &board) else {
        return (
            StatusCode::NOT_FOUND,
            Json(json!({"ok": false, "error": "unknown_board", "board": board})),
        )
            .into_response();
    };
    match std::fs::read(&image.path) {
        Ok(bytes) => (
            StatusCode::OK,
            [
                (header::CONTENT_TYPE, "application/octet-stream"),
                (header::CONTENT_LENGTH, &*bytes.len().to_string()),
            ],
            bytes,
        )
            .into_response(),
        Err(_) => (
            StatusCode::INTERNAL_SERVER_ERROR,
            Json(json!({"ok": false, "error": "read_failed", "board": board})),
        )
            .into_response(),
    }
}
