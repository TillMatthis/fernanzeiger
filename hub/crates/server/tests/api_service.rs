//! `POST /api/v1/service` against a mocked Home Assistant WebSocket: the HTTP
//! route must reach HA as the same `call_service` a frame `command` makes.

#![forbid(unsafe_code)]

use std::time::Duration;

use fernanzeiger_server::{serve_with, AppState, HaConfig};
use futures_util::{SinkExt, StreamExt};
use serde_json::{json, Value};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::{TcpListener, TcpStream};
use tokio::time::timeout;
use tokio_tungstenite::tungstenite::Message;
use tokio_tungstenite::{accept_async, WebSocketStream};

const WAIT: Duration = Duration::from_secs(5);
const TOKEN: &str = "test-token";

type HaSocket = WebSocketStream<TcpStream>;

async fn next_text(socket: &mut HaSocket) -> Value {
    loop {
        let item = timeout(WAIT, socket.next()).await.expect("timed out");
        match item.expect("socket closed").unwrap() {
            Message::Text(text) => return serde_json::from_str(&text).unwrap(),
            Message::Ping(_) | Message::Pong(_) => {}
            other => panic!("expected text, got {other:?}"),
        }
    }
}

/// Answer one post-auth setup message; false when it is not a setup message.
async fn answer_setup(socket: &mut HaSocket, msg: &Value) -> bool {
    let id = msg["id"].clone();
    let reply = match msg["type"].as_str() {
        Some("subscribe_entities") | Some("subscribe_events") => {
            json!({"id": id, "type": "result", "success": true, "result": null})
        }
        Some("config/area_registry/list") | Some("config/entity_registry/list") => {
            json!({"id": id, "type": "result", "success": true, "result": []})
        }
        _ => return false,
    };
    socket
        .send(Message::Text(reply.to_string()))
        .await
        .unwrap();
    true
}

/// HA that answers the setup batch, then answers every `call_service` with
/// `success` and forwards each call to the channel.
async fn mock_home_assistant(listener: TcpListener, calls: tokio::sync::mpsc::Sender<Value>) {
    mock_home_assistant_with(listener, calls, true).await
}

async fn mock_home_assistant_with(
    listener: TcpListener,
    calls: tokio::sync::mpsc::Sender<Value>,
    success: bool,
) {
    let (stream, _) = listener.accept().await.unwrap();
    let mut socket: HaSocket = accept_async(stream).await.unwrap();
    socket
        .send(Message::Text(
            r#"{"type":"auth_required","ha_version":"2024.1.0"}"#.to_string(),
        ))
        .await
        .unwrap();
    let _ = next_text(&mut socket).await;
    socket
        .send(Message::Text(
            r#"{"type":"auth_ok","ha_version":"2024.1.0"}"#.to_string(),
        ))
        .await
        .unwrap();
    for _ in 0..5 {
        let msg = next_text(&mut socket).await;
        assert!(answer_setup(&mut socket, &msg).await, "setup: {msg}");
    }
    while let Ok(Some(Ok(Message::Text(text)))) = timeout(WAIT, socket.next()).await {
        let msg: Value = serde_json::from_str(&text).unwrap();
        if msg["type"] == "call_service" {
            let id = msg["id"].clone();
            calls.send(msg).await.unwrap();
            let reply = if success {
                json!({"id": id, "type": "result", "success": true, "result": {}})
            } else {
                json!({
                    "id": id,
                    "type": "result",
                    "success": false,
                    "error": {"code": "unknown_entity", "message": "Entity not found"}
                })
            };
            socket
                .send(Message::Text(reply.to_string()))
                .await
                .unwrap();
        } else {
            assert!(answer_setup(&mut socket, &msg).await, "unexpected: {msg}");
        }
    }
}

async fn http(addr: std::net::SocketAddr, body: &Value) -> (u16, Value) {
    let mut stream = TcpStream::connect(addr).await.unwrap();
    let payload = body.to_string();
    let request = format!(
        "POST /api/v1/service HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\
         Authorization: Bearer {TOKEN}\r\nContent-Type: application/json\r\n\
         Content-Length: {}\r\n\r\n{payload}",
        payload.len()
    );
    stream.write_all(request.as_bytes()).await.unwrap();
    let mut raw = Vec::new();
    stream.read_to_end(&mut raw).await.unwrap();
    let text = String::from_utf8(raw).unwrap();
    let status: u16 = text
        .split_whitespace()
        .nth(1)
        .and_then(|code| code.parse().ok())
        .expect("status line");
    let start = text.find('{').expect("json body");
    (status, serde_json::from_str(&text[start..]).unwrap())
}

/// Poll the service route until the HA socket task is connected (not 503).
async fn wait_for_ha(addr: std::net::SocketAddr) {
    timeout(WAIT, async {
        loop {
            let (status, _) = http(
                addr,
                &json!({"entity_id": "light.probe", "service": "light.turn_on"}),
            )
            .await;
            if status != 503 {
                break;
            }
            tokio::time::sleep(Duration::from_millis(20)).await;
        }
    })
    .await
    .expect("HA never connected");
}

async fn spawn_with_ha(
    ha_addr: std::net::SocketAddr,
) -> std::net::SocketAddr {
    let config = HaConfig::from_parts(&format!("ws://{ha_addr}/api/websocket"), "test-token")
        .expect("config");
    let mut state = AppState::with_home_assistant(config);
    state.enable_api(TOKEN, true);
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    tokio::spawn(async move {
        serve_with(listener, state).await.unwrap();
    });
    addr
}

#[tokio::test]
async fn service_route_calls_home_assistant_like_a_frame_command() {
    let ha_listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let ha_addr = ha_listener.local_addr().unwrap();
    let (calls_tx, mut calls) = tokio::sync::mpsc::channel(8);
    tokio::spawn(mock_home_assistant(ha_listener, calls_tx));

    let addr = spawn_with_ha(ha_addr).await;
    wait_for_ha(addr).await;

    let (status, body) = http(
        addr,
        &json!({
            "entity_id": "light.kitchen",
            "service": "light.turn_on",
            "data": {"brightness": 80}
        }),
    )
    .await;
    assert_eq!(status, 200, "{body}");
    assert_eq!(body["ok"], json!(true));
    assert_eq!(body["entity_id"], json!("light.kitchen"));
    assert_eq!(body["service"], json!("light.turn_on"));

    // The probe call from wait_for_ha arrives first; find the real one.
    let call = timeout(WAIT, async {
        loop {
            let call = calls.recv().await.unwrap();
            if call["target"]["entity_id"] == "light.kitchen" {
                break call;
            }
        }
    })
    .await
    .unwrap();
    assert_eq!(call["type"], "call_service");
    assert_eq!(call["domain"], "light");
    assert_eq!(call["service"], "turn_on");
    assert_eq!(call["service_data"]["brightness"], 80);
}

#[tokio::test]
async fn service_route_reports_a_rejected_call_as_bad_gateway() {
    let ha_listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let ha_addr = ha_listener.local_addr().unwrap();
    let (calls_tx, _calls) = tokio::sync::mpsc::channel(8);
    tokio::spawn(mock_home_assistant_with(ha_listener, calls_tx, false));

    let addr = spawn_with_ha(ha_addr).await;
    wait_for_ha(addr).await;

    let (status, body) = http(
        addr,
        &json!({"entity_id": "light.missing", "service": "light.turn_on"}),
    )
    .await;
    assert_eq!(status, 502, "{body}");
    assert_eq!(body["ok"], json!(false));
    assert_eq!(body["error"], json!("Entity not found"));
}
