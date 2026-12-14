//! TOFU pairing over a live `/frame` socket plus the API, and the command gates
//! (hello-first, critical-needs-confirm) in both pairing modes.

#![forbid(unsafe_code)]

use std::net::SocketAddr;
use std::time::Duration;

use fernanzeiger_server::{serve_with, AppState};
use futures_util::{SinkExt, StreamExt};
use serde_json::{json, Value};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::time::timeout;
use tokio_tungstenite::connect_async;
use tokio_tungstenite::tungstenite::Message;
use tokio_tungstenite::{MaybeTlsStream, WebSocketStream};

const WAIT: Duration = Duration::from_secs(5);
const TOKEN: &str = "admin-token";

type FrameSocket = WebSocketStream<MaybeTlsStream<TcpStream>>;

async fn spawn_required() -> SocketAddr {
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let mut state = AppState::standalone();
    state.enable_api(TOKEN, true);
    state.set_pairing(true, None);
    tokio::spawn(async move {
        serve_with(listener, state).await.unwrap();
    });
    addr
}

async fn spawn_open() -> SocketAddr {
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let mut state = AppState::standalone();
    state.enable_api(TOKEN, true);
    tokio::spawn(async move {
        serve_with(listener, state).await.unwrap();
    });
    addr
}

async fn connect(addr: SocketAddr) -> FrameSocket {
    let (socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    socket
}

async fn next_text(socket: &mut FrameSocket) -> Value {
    let item = timeout(WAIT, socket.next()).await.expect("timed out");
    match item.expect("socket closed").unwrap() {
        Message::Text(text) => serde_json::from_str(&text).unwrap(),
        other => panic!("expected text, got {other:?}"),
    }
}

async fn expect_close(socket: &mut FrameSocket) {
    let item = timeout(WAIT, socket.next())
        .await
        .expect("timed out waiting for close");
    match item {
        None => {}
        Some(Ok(Message::Close(_))) => {}
        Some(Err(_)) => {}
        Some(Ok(other)) => panic!("expected close, got {other:?}"),
    }
}

async fn http(addr: SocketAddr, method: &str, path: &str, body: Option<&str>) -> (u16, Value) {
    let mut stream = TcpStream::connect(addr).await.unwrap();
    let payload = body.unwrap_or("");
    let length = payload.len();
    let extra = if body.is_some() {
        format!("Content-Type: application/json\r\nContent-Length: {length}\r\n")
    } else {
        String::new()
    };
    let request = format!(
        "{method} {path} HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\nAuthorization: Bearer {TOKEN}\r\n{extra}\r\n{payload}"
    );
    stream.write_all(request.as_bytes()).await.unwrap();
    let mut raw = Vec::new();
    stream.read_to_end(&mut raw).await.unwrap();
    let text = String::from_utf8(raw).unwrap();
    let status = text.split_whitespace().nth(1).unwrap().parse().unwrap();
    let start = text.find('{').expect("json body");
    (status, serde_json::from_str(&text[start..]).unwrap())
}

fn hello(seq: u64, frame_id: &str, pair: bool, token: Option<&str>) -> String {
    let mut body = json!({
        "frame_id": frame_id,
        "app_version": "0.1.0",
        "protocol_version": 1,
        "screen": {"width": 1280, "height": 800},
    });
    if pair {
        body["pair"] = json!(true);
    }
    if let Some(token) = token {
        body["token"] = json!(token);
    }
    json!({"t": "hello", "v": 1, "seq": seq, "body": body}).to_string()
}

fn pair_msg(seq: u64, code: &str) -> String {
    json!({"t": "pair", "v": 1, "seq": seq, "body": {"code": code}}).to_string()
}

fn command(seq: u64, service: &str, entity_id: &str, confirm: bool) -> String {
    let mut body = json!({
        "request_id": format!("req-{seq}"),
        "name": "call_service",
        "entity_id": entity_id,
        "service": service,
        "data": {},
    });
    if confirm {
        body["confirm"] = json!(true);
    }
    json!({"t": "command", "v": 1, "seq": seq, "body": body}).to_string()
}

#[tokio::test]
async fn required_mode_rejects_hello_without_token_or_pair() {
    let addr = spawn_required().await;
    let mut socket = connect(addr).await;
    socket
        .send(Message::Text(hello(1, "panel-a", false, None)))
        .await
        .unwrap();
    let error = next_text(&mut socket).await;
    assert_eq!(error["t"], "error");
    assert_eq!(error["body"]["code"], "not_paired");
    expect_close(&mut socket).await;
}

#[tokio::test]
async fn required_mode_rejects_a_wrong_token() {
    let addr = spawn_required().await;
    let mut socket = connect(addr).await;
    socket
        .send(Message::Text(hello(1, "panel-a", false, Some("deadbeef"))))
        .await
        .unwrap();
    let error = next_text(&mut socket).await;
    assert_eq!(error["body"]["code"], "not_paired");
    expect_close(&mut socket).await;
}

#[tokio::test]
async fn full_pairing_flow_then_token_login_and_commands() {
    let addr = spawn_required().await;

    // 1. Frame asks to pair.
    let mut socket = connect(addr).await;
    socket
        .send(Message::Text(hello(1, "panel-a", true, None)))
        .await
        .unwrap();
    let pending = next_text(&mut socket).await;
    assert_eq!(pending["t"], "pairing_pending");
    assert!(pending["body"]["expires_in_s"].as_u64().unwrap() > 0);

    // 2. No snapshot before pairing.
    // 3. Admin sees the pending frame and approves; the code is returned once.
    let (status, listing) = http(addr, "GET", "/api/v1/pairing", None).await;
    assert_eq!(status, 200);
    let pending_list = listing["pending"].as_array().unwrap();
    assert_eq!(pending_list.len(), 1);
    assert_eq!(pending_list[0]["frame_id"], "panel-a");
    assert_eq!(pending_list[0]["approved"], false);

    let (status, approved) =
        http(addr, "POST", "/api/v1/pairing/panel-a/approve", Some("{}")).await;
    assert_eq!(status, 200);
    let code = approved["code"].as_str().unwrap().to_string();
    assert_eq!(code.chars().count(), 6);

    // 4. Wrong code first: pairing_failed with attempts left, socket stays open.
    let wrong = if code == "000000" { "000001" } else { "000000" };
    socket
        .send(Message::Text(pair_msg(2, wrong)))
        .await
        .unwrap();
    let failed = next_text(&mut socket).await;
    assert_eq!(failed["t"], "pairing_failed");
    assert_eq!(failed["body"]["reason"], "wrong_code");
    assert!(failed["body"]["attempts_left"].as_u64().unwrap() > 0);

    // 5. Right code: paired + token, then the normal snapshot/config.
    socket
        .send(Message::Text(pair_msg(3, &code)))
        .await
        .unwrap();
    let paired = next_text(&mut socket).await;
    assert_eq!(paired["t"], "paired");
    let token = paired["body"]["token"].as_str().unwrap().to_string();
    assert_eq!(token.chars().count(), 32);
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");
    socket.close(None).await.unwrap();

    // 6. Reconnect with the token: snapshot right away, no pairing.
    let mut socket = connect(addr).await;
    socket
        .send(Message::Text(hello(1, "panel-a", false, Some(&token))))
        .await
        .unwrap();
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");

    // 7. Non-critical command runs (no HA configured → not-configured ack).
    socket
        .send(Message::Text(command(
            2,
            "light.turn_on",
            "light.kitchen",
            false,
        )))
        .await
        .unwrap();
    let ack = next_text(&mut socket).await;
    assert_eq!(ack["t"], "ack");
    assert_eq!(ack["body"]["ok"], false);
    assert_eq!(ack["body"]["error"], "home_assistant_not_configured");

    // 8. Critical command without confirm is refused; with confirm it is attempted.
    socket
        .send(Message::Text(command(
            3,
            "lock.unlock",
            "lock.haustuer",
            false,
        )))
        .await
        .unwrap();
    let refused = next_text(&mut socket).await;
    assert_eq!(refused["t"], "ack");
    assert_eq!(refused["body"]["ok"], false);
    assert_eq!(refused["body"]["error"], "critical_needs_confirm");

    socket
        .send(Message::Text(command(
            4,
            "lock.unlock",
            "lock.haustuer",
            true,
        )))
        .await
        .unwrap();
    let attempted = next_text(&mut socket).await;
    assert_eq!(attempted["body"]["error"], "home_assistant_not_configured");
    socket.close(None).await.unwrap();
}

#[tokio::test]
async fn command_before_hello_is_rejected_in_both_modes() {
    for addr in [spawn_required().await, spawn_open().await] {
        let mut socket = connect(addr).await;
        socket
            .send(Message::Text(command(
                1,
                "light.turn_on",
                "light.kitchen",
                false,
            )))
            .await
            .unwrap();
        let error = next_text(&mut socket).await;
        assert_eq!(error["t"], "error");
        assert_eq!(error["body"]["code"], "not_paired");
        expect_close(&mut socket).await;
    }
}

#[tokio::test]
async fn open_mode_keeps_legacy_hello_and_critical_gate_applies() {
    let addr = spawn_open().await;
    let mut socket = connect(addr).await;
    socket
        .send(Message::Text(hello(1, "panel-b", false, None)))
        .await
        .unwrap();
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");

    socket
        .send(Message::Text(command(
            2,
            "cover.open",
            "cover.garage",
            false,
        )))
        .await
        .unwrap();
    let refused = next_text(&mut socket).await;
    assert_eq!(refused["body"]["error"], "critical_needs_confirm");
    socket.close(None).await.unwrap();
}

#[tokio::test]
async fn revoke_makes_the_token_stop_working() {
    let addr = spawn_required().await;
    let mut socket = connect(addr).await;
    socket
        .send(Message::Text(hello(1, "panel-c", true, None)))
        .await
        .unwrap();
    let _ = next_text(&mut socket).await;
    let (status, approved) =
        http(addr, "POST", "/api/v1/pairing/panel-c/approve", Some("{}")).await;
    assert_eq!(status, 200);
    let code = approved["code"].as_str().unwrap().to_string();
    socket
        .send(Message::Text(pair_msg(2, &code)))
        .await
        .unwrap();
    let paired = next_text(&mut socket).await;
    let token = paired["body"]["token"].as_str().unwrap().to_string();
    socket.close(None).await.unwrap();

    let (status, _) = http(addr, "POST", "/api/v1/frames/panel-c/revoke", Some("{}")).await;
    assert_eq!(status, 200);

    let mut socket = connect(addr).await;
    socket
        .send(Message::Text(hello(1, "panel-c", false, Some(&token))))
        .await
        .unwrap();
    let error = next_text(&mut socket).await;
    assert_eq!(error["body"]["code"], "not_paired");
    expect_close(&mut socket).await;
}
