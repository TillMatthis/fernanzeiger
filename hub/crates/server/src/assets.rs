//! Asset bundles for ESP32 frames (E6, `assets` feature). `FERNANZEIGER_ASSETS_DIR` holds one
//! directory per board: `<dir>/<board>/manifest.json` plus the asset files it lists. The
//! manifest is `{"version": "x.y.z", "files": [{"name", "sha256", "size"}, …]}`; sha256 is of
//! the file bytes, so the frame can verify what it downloads before writing it into the
//! `assets` partition. `GET /api/v1/assets` lists the boards, `GET /api/v1/assets/:board` is
//! the manifest a frame polls to decide on an update, `…/file/:name` is one file.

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
        .route("/api/v1/assets", get(list_route))
        .route("/api/v1/assets/:board", get(meta_route))
        .route("/api/v1/assets/:board/file/:name", get(file_route))
}

fn assets_dir() -> Option<PathBuf> {
    std::env::var_os("FERNANZEIGER_ASSETS_DIR").map(PathBuf::from)
}

fn valid_component(name: &str) -> bool {
    !name.is_empty()
        && name
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '-' || c == '_' || c == '.')
        && !name.contains("..")
}

struct Bundle {
    board: String,
    dir: PathBuf,
    version: String,
    files: Vec<Value>,
}

fn load_bundle(dir: &Path, board: &str) -> Option<Bundle> {
    if !valid_component(board) {
        return None;
    }
    let board_dir = dir.join(board);
    if !board_dir.is_dir() {
        return None;
    }
    let manifest_path = board_dir.join("manifest.json");
    let text = std::fs::read_to_string(manifest_path).ok()?;
    let manifest: Value = serde_json::from_str(&text).ok()?;
    let version = manifest
        .get("version")
        .and_then(Value::as_str)
        .unwrap_or("0.0.0")
        .to_string();
    let mut files = Vec::new();
    if let Some(Value::Array(entries)) = manifest.get("files") {
        for entry in entries {
            let Some(name) = entry.get("name").and_then(Value::as_str) else {
                continue;
            };
            if !valid_component(name) || !board_dir.join(name).is_file() {
                continue;
            }
            let size = entry
                .get("size")
                .and_then(Value::as_u64)
                .unwrap_or_else(|| {
                    std::fs::metadata(board_dir.join(name))
                        .map(|m| m.len())
                        .unwrap_or(0)
                });
            files.push(json!({
                "name": name,
                "sha256": entry.get("sha256").cloned().unwrap_or(Value::Null),
                "size": size,
                "url": format!("/api/v1/assets/{board}/file/{name}"),
            }));
        }
    }
    Some(Bundle {
        board: board.to_string(),
        dir: board_dir,
        version,
        files,
    })
}

fn bundle_json(bundle: &Bundle) -> Value {
    json!({
        "board": bundle.board,
        "version": bundle.version,
        "files": bundle.files,
    })
}

fn not_configured() -> Response {
    (
        StatusCode::NOT_FOUND,
        Json(json!({"ok": false, "error": "assets_not_configured",
                    "text": "FERNANZEIGER_ASSETS_DIR is not set"})),
    )
        .into_response()
}

async fn list_route(State(state): State<AppState>, headers: HeaderMap) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    let Some(dir) = assets_dir() else {
        return not_configured();
    };
    let mut boards = Vec::new();
    if let Ok(entries) = std::fs::read_dir(&dir) {
        for entry in entries.flatten() {
            let name = entry.file_name().to_string_lossy().into_owned();
            if entry.path().is_dir() {
                if let Some(bundle) = load_bundle(&dir, &name) {
                    boards.push(bundle_json(&bundle));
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
    let Some(dir) = assets_dir() else {
        return not_configured();
    };
    match load_bundle(&dir, &board) {
        Some(bundle) => {
            let mut body = bundle_json(&bundle);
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

async fn file_route(
    State(state): State<AppState>,
    headers: HeaderMap,
    AxumPath((board, name)): AxumPath<(String, String)>,
) -> Response {
    if let Some(response) = auth_failure(&state, &headers) {
        return response;
    }
    let Some(dir) = assets_dir() else {
        return not_configured();
    };
    if !valid_component(&name) || !valid_component(&board) {
        return (
            StatusCode::BAD_REQUEST,
            Json(json!({"ok": false, "error": "bad_name"})),
        )
            .into_response();
    }
    let Some(bundle) = load_bundle(&dir, &board) else {
        return (
            StatusCode::NOT_FOUND,
            Json(json!({"ok": false, "error": "unknown_board", "board": board})),
        )
            .into_response();
    };
    if !bundle
        .files
        .iter()
        .any(|f| f["name"].as_str() == Some(name.as_str()))
    {
        return (
            StatusCode::NOT_FOUND,
            Json(json!({"ok": false, "error": "unknown_file", "board": board, "name": name})),
        )
            .into_response();
    }
    match std::fs::read(bundle.dir.join(&name)) {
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
            Json(json!({"ok": false, "error": "read_failed", "board": board, "name": name})),
        )
            .into_response(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use axum::body::Body;
    use axum::http::Request;
    use http_body_util::BodyExt;
    use tower::ServiceExt;

    fn write_bundle(root: &Path, board: &str) {
        let board_dir = root.join(board);
        std::fs::create_dir_all(&board_dir).unwrap();
        std::fs::write(board_dir.join("motion.json"), "{\"a\":1}").unwrap();
        std::fs::write(board_dir.join("icons.json"), "[]").unwrap();
        std::fs::write(
            board_dir.join("manifest.json"),
            r#"{"version": "1.2.3", "files": [
                {"name": "motion.json", "sha256": "aa", "size": 7},
                {"name": "icons.json", "size": 2},
                {"name": "../evil", "size": 1}
            ]}"#,
        )
        .unwrap();
    }

    #[tokio::test]
    async fn assets_routes_serve_manifest_and_files() {
        let root = std::env::temp_dir().join(format!("fz-assets-test-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        write_bundle(&root, "wand-7zoll-hochkant");
        std::env::set_var("FERNANZEIGER_ASSETS_DIR", &root);

        let mut state = AppState::standalone();
        state.enable_api("secret", true);
        let app = routes().with_state(state);
        async fn get(app: Router, path: &str) -> Response {
            app.oneshot(
                Request::builder()
                    .uri(path)
                    .header(header::AUTHORIZATION, "Bearer secret")
                    .body(Body::empty())
                    .unwrap(),
            )
            .await
            .unwrap()
        }

        let resp = get(app.clone(), "/api/v1/assets").await;
        let body: Value =
            serde_json::from_slice(&resp.into_body().collect().await.unwrap().to_bytes()).unwrap();
        assert_eq!(body["boards"][0]["board"], "wand-7zoll-hochkant");
        assert_eq!(body["boards"][0]["version"], "1.2.3");

        let resp = get(app.clone(), "/api/v1/assets/wand-7zoll-hochkant").await;
        let body: Value =
            serde_json::from_slice(&resp.into_body().collect().await.unwrap().to_bytes()).unwrap();
        assert_eq!(body["ok"], true);
        let names: Vec<&str> = body["files"]
            .as_array()
            .unwrap()
            .iter()
            .filter_map(|f| f["name"].as_str())
            .collect();
        assert_eq!(names, vec!["motion.json", "icons.json"]);

        let resp = get(
            app.clone(),
            "/api/v1/assets/wand-7zoll-hochkant/file/motion.json",
        )
        .await;
        let bytes = resp.into_body().collect().await.unwrap().to_bytes();
        assert_eq!(&bytes[..], b"{\"a\":1}");

        let resp = get(
            app.clone(),
            "/api/v1/assets/wand-7zoll-hochkant/file/nope.json",
        )
        .await;
        assert_eq!(resp.status(), StatusCode::NOT_FOUND);

        let resp = get(app, "/api/v1/assets/..%2F..%2Fetc/file/x").await;
        assert_eq!(resp.status(), StatusCode::BAD_REQUEST);

        let _ = std::fs::remove_dir_all(&root);
    }
}
