//! Live `/frame` socket. The client is tokio-tungstenite, not an in-process fake.

#![forbid(unsafe_code)]

use std::collections::BTreeMap;
use std::net::SocketAddr;
use std::path::PathBuf;
use std::time::Duration;

use fernanzeiger_server::{load_template, parse_template, serve_on, serve_with, AppState, Layouts};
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

const SEVEN_INCH: &str = r#"{
    "version": 1,
    "frame_id": "wohnen",
    "profile": "wall-1024x600",
    "pages": [{"id": "home", "title": "Home", "type": "grid", "widgets": [
        {"id": "bar", "kind": "scene_bar", "entity_id": null, "col": 0, "row": 2, "w": 5, "h": 1}
    ]}],
    "rail": [{"page": "home", "icon": "house", "label": "Home"}],
    "idle": {"home_page": "home"},
    "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30}
}"#;

fn hello_for(frame_id: &str, width: u32, height: u32) -> String {
    hello_with(frame_id, width, height, json!(null))
}

/// `features` null leaves the field out, as the Android frame does.
fn hello_with(frame_id: &str, width: u32, height: u32, features: Value) -> String {
    let mut body = json!({
        "frame_id": frame_id,
        "app_version": "0.1.0",
        "protocol_version": 1,
        "screen": { "width": width, "height": height }
    });
    if !features.is_null() {
        body["features"] = features;
    }
    json!({ "t": "hello", "v": 1, "seq": 1, "body": body }).to_string()
}

/// Two frames with their own templates, and a third that gets the fallback.
async fn spawn_hub_with_templates() -> SocketAddr {
    let family = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("../../../protocol/templates/kueche-flur.json");

    let mut frames = BTreeMap::new();
    frames.insert("wohnen".to_string(), parse_template(SEVEN_INCH).unwrap());
    let layouts = Layouts::new(load_template(&family).unwrap(), frames);

    let mut state = AppState::standalone();
    state.set_layouts(layouts);
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    tokio::spawn(async move {
        serve_with(listener, state).await.unwrap();
    });
    addr
}

async fn config_after_hello(addr: SocketAddr, hello: String) -> Value {
    let mut socket = connect(addr).await;
    socket.send(Message::Text(hello)).await.unwrap();
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");
    config
}

#[tokio::test]
async fn each_frame_gets_the_template_written_for_it() {
    let addr = spawn_hub_with_templates().await;

    // Its own file, on the profile it names. `profile` is never sent: the
    // frame parser rejects fields it does not know.
    let wohnen = config_after_hello(addr, hello_for("wohnen", 1024, 600)).await;
    let template = &wohnen["body"]["template"];
    assert_eq!(template["frame_id"], "wohnen");
    assert!(template.get("profile").is_none(), "{template}");
    assert_eq!(template["pages"][0]["widgets"][0]["w"], 5);

    // No file of its own: the fallback, on the profile every frame had.
    let kitchen = config_after_hello(addr, hello_for("kueche-flur", 1280, 800)).await;
    assert_eq!(kitchen["body"]["template"]["frame_id"], "kueche-flur");

    // A screen with no profile keeps getting the template, as before.
    let tablet = config_after_hello(addr, hello_for("kueche-flur", 1366, 768)).await;
    assert_eq!(tablet["body"]["template"]["frame_id"], "kueche-flur");
}

#[tokio::test]
async fn a_template_for_another_profile_is_left_out_of_config() {
    let addr = spawn_hub_with_templates().await;

    // The fallback is written for 1280x800; this frame is 1024x600.
    let config = config_after_hello(addr, hello_for("irgendein-panel", 1024, 600)).await;
    assert_eq!(config["body"]["night_mode"], "auto");
    assert!(config["body"].get("template").is_none(), "{config}");

    // wohnen.json is written for 1024x600; this frame says 1280x800.
    let config = config_after_hello(addr, hello_for("wohnen", 1280, 800)).await;
    assert!(config["body"].get("template").is_none(), "{config}");
}

#[tokio::test]
async fn the_profile_is_sent_only_to_a_frame_that_listed_layout_profile() {
    let addr = spawn_hub_with_templates().await;

    // The Android frame sends no features and its parser rejects unknown fields.
    let plain = config_after_hello(addr, hello_for("wohnen", 1024, 600)).await;
    assert!(plain["body"].get("profile").is_none(), "{plain}");

    let asked = config_after_hello(
        addr,
        hello_with("wohnen", 1024, 600, json!(["layout_profile"])),
    )
    .await;
    assert_eq!(asked["body"]["profile"], "wall-1024x600");
    assert_eq!(asked["body"]["template"]["frame_id"], "wohnen");

    // A feature the hub does not know is accepted and ignored.
    let other =
        config_after_hello(addr, hello_with("wohnen", 1024, 600, json!(["sparkles"]))).await;
    assert!(other["body"].get("profile").is_none(), "{other}");
}

#[tokio::test]
async fn a_malformed_feature_list_is_rejected_and_the_socket_stays_open() {
    let addr = spawn_hub_with_templates().await;
    for features in [json!(["a", "a"]), json!([""]), json!("layout_profile")] {
        let mut socket = connect(addr).await;
        socket
            .send(Message::Text(hello_with(
                "wohnen",
                1024,
                600,
                features.clone(),
            )))
            .await
            .unwrap();
        let reply = next_text(&mut socket).await;
        assert_eq!(reply["t"], "error", "{features}");
        assert_eq!(reply["body"]["code"], "malformed", "{features}");
    }
}
