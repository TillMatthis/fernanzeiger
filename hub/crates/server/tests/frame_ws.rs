//! Live `/frame` socket. The client is tokio-tungstenite, not an in-process fake.

#![forbid(unsafe_code)]

use std::net::SocketAddr;
use std::time::Duration;

use fernanzeiger_server::serve_on;
use futures_util::{SinkExt, StreamExt};
use serde_json::{json, Value};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::time::timeout;
use tokio_tungstenite::tungstenite::Message;
use tokio_tungstenite::{connect_async, MaybeTlsStream, WebSocketStream};

const WAIT: Duration = Duration::from_secs(5);

async fn spawn_hub() -> SocketAddr {
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    tokio::spawn(async move {
        serve_on(listener).await.unwrap();
    });
    addr
}

async fn health(addr: SocketAddr) -> Value {
    let mut stream = TcpStream::connect(addr).await.unwrap();
    stream
        .write_all(b"GET /health HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n")
        .await
        .unwrap();
    let mut raw = Vec::new();
    stream.read_to_end(&mut raw).await.unwrap();
    let text = String::from_utf8(raw).unwrap();
    let start = text.find('{').expect("health json");
    serde_json::from_str(&text[start..]).unwrap()
}

fn hello(seq: u64) -> String {
    json!({
        "t": "hello",
        "v": 1,
        "seq": seq,
        "body": {
            "frame_id": "panel-kitchen",
            "app_version": "0.1.0",
            "protocol_version": 1,
            "screen": { "width": 1280, "height": 800 }
        }
    })
    .to_string()
}

fn command(seq: u64) -> String {
    json!({
        "t": "command",
        "v": 1,
        "seq": seq,
        "body": {
            "request_id": "req-9",
            "name": "call_service",
            "entity_id": "light.kitchen",
            "service": "light.turn_on",
            "data": {}
        }
    })
    .to_string()
}

type FrameSocket = WebSocketStream<MaybeTlsStream<TcpStream>>;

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

#[tokio::test]
async fn hello_gets_an_empty_snapshot_when_home_assistant_is_not_configured() {
    let addr = spawn_hub().await;
    assert_eq!(health(addr).await["frames"], 0);

    let mut socket = connect(addr).await;
    socket.send(Message::Text(hello(1))).await.unwrap();
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    assert_eq!(snapshot["v"], 1);
    assert_eq!(snapshot["seq"], 1);
    assert_eq!(snapshot["body"]["entities"], json!([]));
    assert_eq!(snapshot["body"]["layout"]["id"], "default");
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");
    assert_eq!(config["seq"], 2);
    assert_eq!(config["body"]["night_mode"], "auto");
    assert!(config["body"].get("template").is_none());
    assert_eq!(health(addr).await["frames"], 1);

    socket.send(Message::Text(command(2))).await.unwrap();
    let ack = next_text(&mut socket).await;
    assert_eq!(ack["t"], "ack");
    assert_eq!(ack["seq"], 3);
    assert_eq!(ack["body"]["request_id"], "req-9");
    assert_eq!(ack["body"]["ok"], false);
    assert_eq!(ack["body"]["error"], "home_assistant_not_configured");

    socket.close(None).await.unwrap();
    timeout(WAIT, async {
        loop {
            if health(addr).await["frames"] == 0 {
                break;
            }
            tokio::time::sleep(Duration::from_millis(20)).await;
        }
    })
    .await
    .expect("frame count did not return to 0");
}

#[tokio::test]
async fn a_bad_version_is_an_error_and_then_the_socket_closes() {
    let addr = spawn_hub().await;
    let mut socket = connect(addr).await;
    socket
        .send(Message::Text(
            r#"{"t":"hello","v":2,"seq":9,"body":{"ignored":true}}"#.to_string(),
        ))
        .await
        .unwrap();
    let error = next_text(&mut socket).await;
    assert_eq!(error["t"], "error");
    assert_eq!(error["v"], 1);
    assert_eq!(error["seq"], 1);
    assert_eq!(error["body"]["code"], "version_mismatch");
    assert_eq!(error["body"]["peer_v"], 2);
    expect_close(&mut socket).await;
}

#[tokio::test]
async fn a_hub_to_frame_message_closes_the_socket() {
    let addr = spawn_hub().await;
    let mut socket = connect(addr).await;
    socket
        .send(Message::Text(
            r#"{"t":"snapshot","v":1,"seq":1,"body":"nope"}"#.to_string(),
        ))
        .await
        .unwrap();
    let error = next_text(&mut socket).await;
    assert_eq!(error["body"]["code"], "wrong_direction");
    expect_close(&mut socket).await;
}

#[tokio::test]
async fn a_sequence_gap_closes_the_socket() {
    let addr = spawn_hub().await;
    let mut socket = connect(addr).await;
    socket.send(Message::Text(hello(1))).await.unwrap();
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");

    socket.send(Message::Text(hello(3))).await.unwrap();
    let error = next_text(&mut socket).await;
    assert_eq!(error["t"], "error");
    assert_eq!(error["body"]["code"], "seq_gap");
    assert_eq!(error["seq"], 3);
    expect_close(&mut socket).await;
}

#[tokio::test]
async fn a_malformed_message_does_not_close_the_socket() {
    let addr = spawn_hub().await;
    let mut socket = connect(addr).await;
    socket
        .send(Message::Text("not-json".to_string()))
        .await
        .unwrap();
    let error = next_text(&mut socket).await;
    assert_eq!(error["body"]["code"], "malformed");
    assert_eq!(error["seq"], 1);

    socket.send(Message::Text(hello(1))).await.unwrap();
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    assert_eq!(snapshot["seq"], 2);
}

#[tokio::test]
async fn a_service_without_a_domain_is_rejected() {
    let addr = spawn_hub().await;
    let mut socket = connect(addr).await;
    socket.send(Message::Text(hello(1))).await.unwrap();
    let _ = next_text(&mut socket).await;
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");
    socket
        .send(Message::Text(
            json!({
                "t": "command",
                "v": 1,
                "seq": 2,
                "body": {
                    "request_id": "req-bad",
                    "name": "call_service",
                    "entity_id": "light.kitchen",
                    "service": "turn_on",
                    "data": {}
                }
            })
            .to_string(),
        ))
        .await
        .unwrap();
    let ack = next_text(&mut socket).await;
    assert_eq!(ack["body"]["ok"], false);
    assert_eq!(ack["body"]["error"], "invalid_service");
    assert_eq!(ack["body"]["request_id"], "req-bad");
}
