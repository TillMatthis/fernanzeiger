//! Frame session against a mocked Home Assistant WebSocket.

#![forbid(unsafe_code)]

use std::net::SocketAddr;
use std::time::Duration;

use fernanzeiger_server::{serve_with, AppState, HaConfig};
use futures_util::{SinkExt, StreamExt};
use serde_json::{json, Value};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::{TcpListener, TcpStream};
use tokio::time::timeout;
use tokio_tungstenite::tungstenite::Message;
use tokio_tungstenite::{accept_async, connect_async, MaybeTlsStream, WebSocketStream};

const WAIT: Duration = Duration::from_secs(5);

type HaSocket = WebSocketStream<TcpStream>;
type FrameSocket = WebSocketStream<MaybeTlsStream<TcpStream>>;

async fn next_text<S>(socket: &mut WebSocketStream<S>) -> Value
where
    S: tokio::io::AsyncRead + tokio::io::AsyncWrite + Unpin,
{
    loop {
        let item = timeout(WAIT, socket.next()).await.expect("timed out");
        match item.expect("socket closed").unwrap() {
            Message::Text(text) => return serde_json::from_str(&text).unwrap(),
            Message::Ping(_) | Message::Pong(_) => {}
            other => panic!("expected text, got {other:?}"),
        }
    }
}

async fn mock_home_assistant(listener: TcpListener, calls: tokio::sync::mpsc::Sender<Value>) {
    let (stream, _) = listener.accept().await.unwrap();
    let mut socket: HaSocket = accept_async(stream).await.unwrap();
    socket
        .send(Message::Text(
            r#"{"type":"auth_required","ha_version":"2024.1.0"}"#.to_string(),
        ))
        .await
        .unwrap();
    let auth = next_text(&mut socket).await;
    assert_eq!(auth["access_token"], "test-token");
    socket
        .send(Message::Text(
            r#"{"type":"auth_ok","ha_version":"2024.1.0"}"#.to_string(),
        ))
        .await
        .unwrap();
    let subscribe = next_text(&mut socket).await;
    assert_eq!(subscribe["type"], "subscribe_entities");
    socket
        .send(Message::Text(
            r#"{"id":1,"type":"result","success":true,"result":null}"#.to_string(),
        ))
        .await
        .unwrap();
    socket
        .send(Message::Text(
            r#"{"id":1,"type":"event","event":{"a":{"light.kitchen":{"s":"on","a":{"friendly_name":"Kitchen"}},"cover.kuche":{"s":"open","a":{"friendly_name":"Rollo Küche","current_position":70}},"scene.film":{"s":"unknown","a":{"friendly_name":"Film"}},"sensor.hall":{"s":"21.5","a":{"friendly_name":"Hall"}},"person.till":{"s":"home","a":{"friendly_name":"Till"}}}}}"#
                .to_string(),
        ))
        .await
        .unwrap();

    let call = next_text(&mut socket).await;
    calls.send(call.clone()).await.unwrap();
    let id = call["id"].clone();
    socket
        .send(Message::Text(
            json!({ "id": id, "type": "result", "success": true, "result": {} }).to_string(),
        ))
        .await
        .unwrap();
    socket
        .send(Message::Text(
            r#"{"id":1,"type":"event","event":{"c":{"light.kitchen":{"+":{"s":"off"}}}}}"#
                .to_string(),
        ))
        .await
        .unwrap();
    let _ = timeout(Duration::from_secs(2), socket.next()).await;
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

#[tokio::test]
async fn snapshot_and_command_follow_home_assistant() {
    let ha_listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let ha_addr = ha_listener.local_addr().unwrap();
    let (calls_tx, mut calls) = tokio::sync::mpsc::channel(1);
    tokio::spawn(mock_home_assistant(ha_listener, calls_tx));

    let config = HaConfig::from_parts(&format!("ws://{ha_addr}/api/websocket"), "test-token")
        .expect("config");
    let state = AppState::with_home_assistant(config);
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    tokio::spawn(async move {
        serve_with(listener, state).await.unwrap();
    });

    timeout(WAIT, async {
        loop {
            if health(addr).await["entities"] == 4 {
                break;
            }
            tokio::time::sleep(Duration::from_millis(20)).await;
        }
    })
    .await
    .expect("entities did not arrive");

    let (socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    let mut socket: FrameSocket = socket;
    socket
        .send(Message::Text(
            json!({
                "t": "hello",
                "v": 1,
                "seq": 1,
                "body": {
                    "frame_id": "panel-kitchen",
                    "app_version": "0.1.0",
                    "protocol_version": 1,
                    "screen": { "width": 1280, "height": 800 }
                }
            })
            .to_string(),
        ))
        .await
        .unwrap();
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    let entities = snapshot["body"]["entities"].as_array().unwrap();
    assert_eq!(entities.len(), 4);
    assert_eq!(entities[0]["id"], "cover.kuche");
    assert_eq!(entities[0]["kind"], "cover");
    assert_eq!(entities[0]["state"], "open");
    assert_eq!(entities[0]["position"], 70);
    assert_eq!(entities[1]["id"], "light.kitchen");
    assert_eq!(entities[1]["kind"], "light");
    assert_eq!(entities[1]["name"], "Kitchen");
    assert_eq!(entities[1]["state"], "on");
    assert!(entities[1].get("position").is_none());
    assert_eq!(entities[2]["id"], "scene.film");
    assert_eq!(entities[2]["kind"], "scene");
    assert_eq!(entities[3]["id"], "sensor.hall");
    assert_eq!(entities[3]["kind"], "sensor");
    assert!(entities.iter().all(|entity| entity["id"] != "person.till"));
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");

    socket
        .send(Message::Text(
            json!({
                "t": "command",
                "v": 1,
                "seq": 2,
                "body": {
                    "request_id": "req-9",
                    "name": "call_service",
                    "entity_id": "light.kitchen",
                    "service": "light.turn_on",
                    "data": { "brightness": 80 }
                }
            })
            .to_string(),
        ))
        .await
        .unwrap();
    let ack = next_text(&mut socket).await;
    assert_eq!(ack["t"], "ack");
    assert_eq!(ack["body"]["request_id"], "req-9");
    assert_eq!(ack["body"]["ok"], true);
    assert!(ack["body"]["error"].is_null());

    let call = timeout(WAIT, calls.recv()).await.unwrap().unwrap();
    assert_eq!(call["type"], "call_service");
    assert_eq!(call["domain"], "light");
    assert_eq!(call["service"], "turn_on");
    assert_eq!(call["target"]["entity_id"], "light.kitchen");
    assert_eq!(call["service_data"]["brightness"], 80);

    let delta = next_text(&mut socket).await;
    assert_eq!(delta["t"], "entity_delta");
    assert_eq!(delta["body"]["entities"][0]["id"], "light.kitchen");
    assert_eq!(delta["body"]["entities"][0]["state"], "off");
}
