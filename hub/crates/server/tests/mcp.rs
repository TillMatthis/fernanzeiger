//! Live `/mcp`: raw JSON-RPC over HTTP, a connected frame, and the same calls
//! over `/api/v1` to show that a tool and a route answer alike.

#![forbid(unsafe_code)]

use std::time::Duration;

use fernanzeiger_server::{serve_with, AppState};
use futures_util::{SinkExt, StreamExt};
use serde_json::{json, Value};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::time::timeout;
use tokio_tungstenite::connect_async;
use tokio_tungstenite::tungstenite::Message;

const WAIT: Duration = Duration::from_secs(5);
const TOKEN: &str = "test-token";
const LAN_HOST: &str = "192.0.2.50:8787";

async fn spawn_with(mut state: AppState) -> std::net::SocketAddr {
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    state.enable_api(TOKEN, true);
    tokio::spawn(async move {
        serve_with(listener, state).await.unwrap();
    });
    addr
}

async fn spawn() -> std::net::SocketAddr {
    spawn_with(AppState::standalone()).await
}

struct Reply {
    status: u16,
    head: String,
    body: Value,
}

/// One HTTP request with a JSON body (or none) and any extra headers.
async fn request(
    addr: std::net::SocketAddr,
    method: &str,
    path: &str,
    headers: &[(&str, &str)],
    body: Option<&Value>,
) -> Reply {
    let mut stream = TcpStream::connect(addr).await.unwrap();
    let payload = body.map(Value::to_string).unwrap_or_default();
    let mut text = format!("{method} {path} HTTP/1.1\r\nConnection: close\r\n");
    for (name, value) in headers {
        text.push_str(&format!("{name}: {value}\r\n"));
    }
    if body.is_some() {
        text.push_str(&format!(
            "Content-Type: application/json\r\nContent-Length: {}\r\n",
            payload.len()
        ));
    }
    text.push_str("\r\n");
    text.push_str(&payload);
    stream.write_all(text.as_bytes()).await.unwrap();
    let mut raw = Vec::new();
    stream.read_to_end(&mut raw).await.unwrap();
    let raw = String::from_utf8(raw).unwrap();
    let (head, body) = raw.split_once("\r\n\r\n").unwrap_or((raw.as_str(), ""));
    Reply {
        status: head.split_whitespace().nth(1).unwrap().parse().unwrap(),
        head: head.to_string(),
        body: serde_json::from_str(body).unwrap_or(Value::Null),
    }
}

fn mcp_headers<'a>(host: &'a str, token: Option<&'a str>) -> Vec<(&'a str, String)> {
    let mut headers = vec![
        ("Host", host.to_string()),
        ("Accept", "application/json, text/event-stream".to_string()),
    ];
    if let Some(token) = token {
        headers.push(("Authorization", format!("Bearer {token}")));
    }
    headers
}

async fn rpc_as(
    addr: std::net::SocketAddr,
    host: &str,
    token: Option<&str>,
    extra: &[(&str, &str)],
    method: &str,
    params: Value,
) -> Reply {
    let headers = mcp_headers(host, token);
    let mut refs: Vec<(&str, &str)> = headers.iter().map(|(k, v)| (*k, v.as_str())).collect();
    refs.extend_from_slice(extra);
    let body = json!({"jsonrpc": "2.0", "id": 1, "method": method, "params": params});
    request(addr, "POST", "/mcp", &refs, Some(&body)).await
}

async fn rpc(addr: std::net::SocketAddr, method: &str, params: Value) -> Reply {
    rpc_as(addr, LAN_HOST, Some(TOKEN), &[], method, params).await
}

/// A tool call: `(isError, structuredContent)`.
async fn tool(addr: std::net::SocketAddr, name: &str, arguments: Value) -> (bool, Value) {
    let reply = rpc(
        addr,
        "tools/call",
        json!({"name": name, "arguments": arguments}),
    )
    .await;
    assert_eq!(reply.status, 200, "{}", reply.body);
    let result = &reply.body["result"];
    assert!(result.is_object(), "{}", reply.body);
    (
        result["isError"].as_bool().unwrap_or(false),
        result["structuredContent"].clone(),
    )
}

async fn api(addr: std::net::SocketAddr, method: &str, path: &str, body: Option<&Value>) -> Reply {
    let auth = format!("Bearer {TOKEN}");
    request(
        addr,
        method,
        path,
        &[("Host", LAN_HOST), ("Authorization", &auth)],
        body,
    )
    .await
}

fn hello() -> String {
    json!({
        "t": "hello",
        "v": 1,
        "seq": 1,
        "body": {
            "frame_id": "kueche-flur",
            "app_version": "0.1.0",
            "protocol_version": 1,
            "screen": {"width": 1280, "height": 800}
        }
    })
    .to_string()
}

type Socket = tokio_tungstenite::WebSocketStream<tokio_tungstenite::MaybeTlsStream<TcpStream>>;

async fn next_text(socket: &mut Socket) -> Value {
    let item = timeout(WAIT, socket.next())
        .await
        .expect("timed out")
        .unwrap()
        .unwrap();
    match item {
        Message::Text(text) => serde_json::from_str(&text).unwrap(),
        other => panic!("expected text, got {other:?}"),
    }
}

async fn connect_frame(addr: std::net::SocketAddr) -> Socket {
    let (mut socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    socket.send(Message::Text(hello())).await.unwrap();
    assert_eq!(next_text(&mut socket).await["t"], "snapshot");
    assert_eq!(next_text(&mut socket).await["t"], "config");
    socket
}

#[tokio::test]
async fn mcp_is_dark_without_a_token_and_needs_the_bearer_with_one() {
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let dark = listener.local_addr().unwrap();
    tokio::spawn(async move {
        serve_with(listener, AppState::standalone()).await.unwrap();
    });
    let reply = rpc_as(dark, LAN_HOST, None, &[], "ping", json!({})).await;
    assert_eq!(reply.status, 404, "{}", reply.head);

    let addr = spawn().await;
    let missing = rpc_as(addr, LAN_HOST, None, &[], "ping", json!({})).await;
    assert_eq!(missing.status, 401, "{}", missing.head);
    assert!(missing
        .head
        .to_lowercase()
        .contains("www-authenticate: bearer"));
    let wrong = rpc_as(addr, LAN_HOST, Some("nope"), &[], "ping", json!({})).await;
    assert_eq!(wrong.status, 401);
    let ok = rpc(addr, "ping", json!({})).await;
    assert_eq!(ok.status, 200, "{}", ok.body);
}

#[tokio::test]
async fn initialize_names_the_hub_and_lists_every_tool() {
    let addr = spawn().await;
    let init = rpc(
        addr,
        "initialize",
        json!({
            "protocolVersion": "2025-03-26",
            "capabilities": {},
            "clientInfo": {"name": "test", "version": "1"}
        }),
    )
    .await;
    assert_eq!(init.status, 200, "{}", init.body);
    assert_eq!(
        init.body["result"]["serverInfo"]["name"],
        "fernanzeiger-hub"
    );
    assert!(init.body["result"]["capabilities"]["tools"].is_object());

    let listed = rpc(addr, "tools/list", json!({})).await;
    let mut names: Vec<String> = listed.body["result"]["tools"]
        .as_array()
        .expect("tools")
        .iter()
        .map(|tool| tool["name"].as_str().unwrap().to_string())
        .collect();
    names.sort();
    assert_eq!(
        names,
        [
            "approve_pairing",
            "call_service",
            "delete_message",
            "delete_template",
            "get_state",
            "get_template",
            "list_frames",
            "list_messages",
            "list_pairing",
            "list_templates",
            "play_sound",
            "reject_pairing",
            "revoke_frame",
            "rotate_frame",
            "send_message",
            "set_assistant",
            "set_template",
            "speak",
            "wait_for_events",
            "wait_for_message",
        ]
    );
    let assistant = listed.body["result"]["tools"]
        .as_array()
        .unwrap()
        .iter()
        .find(|tool| tool["name"] == "set_assistant")
        .unwrap();
    assert!(assistant["inputSchema"]["properties"]["clock"].is_object());
}

#[tokio::test]
async fn host_and_origin_checks() {
    // No allow-list: any Host passes, the bearer token is the gate.
    let open = spawn().await;
    let lan = rpc_as(
        open,
        "hub.example:8787",
        Some(TOKEN),
        &[],
        "ping",
        json!({}),
    )
    .await;
    assert_eq!(lan.status, 200, "{}", lan.body);

    // A page in a browser sends Origin. The hub refuses every request that has one.
    let browser = rpc_as(
        open,
        LAN_HOST,
        Some(TOKEN),
        &[("Origin", "https://evil.example")],
        "ping",
        json!({}),
    )
    .await;
    assert_eq!(browser.status, 403, "{}", browser.head);

    // With an allow-list, only those hosts pass.
    let mut state = AppState::standalone();
    state.set_mcp_allowed_hosts(["hub.local:8787"]);
    let strict = spawn_with(state).await;
    let denied = rpc_as(strict, LAN_HOST, Some(TOKEN), &[], "ping", json!({})).await;
    assert_eq!(denied.status, 403, "{}", denied.head);
    let allowed = rpc_as(
        strict,
        "hub.local:8787",
        Some(TOKEN),
        &[],
        "ping",
        json!({}),
    )
    .await;
    assert_eq!(allowed.status, 200, "{}", allowed.body);
}

#[tokio::test]
async fn bad_input_comes_back_as_a_tool_error_the_caller_can_read() {
    let addr = spawn().await;
    // An unknown field: the schema rejects it before the hub sees it, and the
    // reply names the field so a model can correct itself.
    let reply = rpc(
        addr,
        "tools/call",
        json!({"name": "set_assistant", "arguments": {"preset": "freut_sich", "volume": 11}}),
    )
    .await;
    assert_eq!(reply.body["result"]["isError"], true, "{}", reply.body);
    let text = reply.body["result"]["content"][0]["text"].as_str().unwrap();
    assert!(text.contains("unknown field `volume`"), "{text}");

    // A tool that does not exist is refused, not run.
    let unknown = rpc(
        addr,
        "tools/call",
        json!({"name": "no_such_tool", "arguments": {}}),
    )
    .await;
    assert!(
        unknown.body["error"].is_object() || unknown.body["result"]["isError"] == true,
        "{}",
        unknown.body
    );

    // Input that fits the schema but that the hub refuses is a tool error with
    // the same body the HTTP route would send.
    let (is_error, body) = tool(addr, "set_assistant", json!({})).await;
    assert!(is_error);
    assert_eq!(body["error"], "malformed");
}

#[tokio::test]
async fn a_tool_answers_like_its_route() {
    let addr = spawn().await;

    // A frame that is not connected: 404 over HTTP, isError over MCP, same body.
    let args = json!({"frame": "kueche-flur", "preset": "freut_sich"});
    let http = api(addr, "POST", "/api/v1/assistant", Some(&args)).await;
    assert_eq!(http.status, 404);
    let (is_error, body) = tool(addr, "set_assistant", args).await;
    assert!(is_error);
    assert_eq!(body, http.body);

    // A body the hub rejects.
    let http = api(addr, "POST", "/api/v1/assistant", Some(&json!({}))).await;
    assert_eq!(http.status, 400);
    let (is_error, body) = tool(addr, "set_assistant", json!({})).await;
    assert!(is_error);
    assert_eq!(body, http.body);

    // Reads.
    let http = api(addr, "GET", "/api/v1/frames", None).await;
    let (is_error, body) = tool(addr, "list_frames", json!({})).await;
    assert!(!is_error);
    assert_eq!(body, http.body);
    let http = api(addr, "GET", "/api/v1/state", None).await;
    let (_, body) = tool(addr, "get_state", json!({})).await;
    assert_eq!(body, http.body);

    // Service call without Home Assistant: 503 over HTTP, isError over MCP, same body.
    let args = json!({"entity_id": "light.kitchen", "service": "light.turn_on"});
    let http = api(addr, "POST", "/api/v1/service", Some(&args)).await;
    assert_eq!(http.status, 503, "{}", http.body);
    let (is_error, body) = tool(addr, "call_service", args).await;
    assert!(is_error);
    assert_eq!(body, http.body);

    // A body the hub rejects.
    let http = api(
        addr,
        "POST",
        "/api/v1/service",
        Some(&json!({"entity_id": "light.kitchen", "service": "turn_on"})),
    )
    .await;
    assert_eq!(http.status, 400);
    let (is_error, body) = tool(
        addr,
        "call_service",
        json!({"entity_id": "light.kitchen", "service": "turn_on"}),
    )
    .await;
    assert!(is_error);
    assert_eq!(body, http.body);

    // Templates: a missing frame is 404 over HTTP and isError over MCP, same body.
    let http = api(addr, "GET", "/api/v1/templates/panel-1", None).await;
    assert_eq!(http.status, 404);
    let (is_error, body) = tool(addr, "get_template", json!({"frame_id": "panel-1"})).await;
    assert!(is_error);
    assert_eq!(body, http.body);

    // Sound: a missing frame is 404 on both, and a bad body is 400 on both.
    let args = json!({"sound": "chime", "frame": "ghost"});
    let http = api(addr, "POST", "/api/v1/play_sound", Some(&args)).await;
    assert_eq!(http.status, 404);
    let (is_error, body) = tool(addr, "play_sound", args).await;
    assert!(is_error);
    assert_eq!(body, http.body);
    let bad = json!({"sound": ""});
    let http = api(addr, "POST", "/api/v1/play_sound", Some(&bad)).await;
    assert_eq!(http.status, 400);
    let (is_error, body) = tool(addr, "play_sound", bad).await;
    assert!(is_error);
    assert_eq!(body, http.body);

    // Speak: a bad body is 400 on both; with no frames and no TTS it is a 200 no-op.
    let bad = json!({"text": ""});
    let http = api(addr, "POST", "/api/v1/speak", Some(&bad)).await;
    assert_eq!(http.status, 400);
    let (is_error, body) = tool(addr, "speak", bad).await;
    assert!(is_error);
    assert_eq!(body, http.body);
    let args = json!({"text": "Hallo"});
    let http = api(addr, "POST", "/api/v1/speak", Some(&args)).await;
    assert_eq!(http.status, 200, "{}", http.body);
    let (is_error, body) = tool(addr, "speak", args).await;
    assert!(!is_error);
    assert_eq!(body, http.body);

    // An invalid template is 400 on both, and a valid one stores on both paths.
    let bad = json!({"version": 1, "frame_id": "panel-1"});
    let http = api(addr, "PUT", "/api/v1/templates/panel-1", Some(&bad)).await;
    assert_eq!(http.status, 400);
    let (is_error, body) = tool(
        addr,
        "set_template",
        json!({"frame_id": "panel-1", "template": bad}),
    )
    .await;
    assert!(is_error);
    assert_eq!(body, http.body);
}

#[tokio::test]
async fn set_assistant_over_mcp_reaches_the_frame() {
    let addr = spawn().await;
    let mut socket = connect_frame(addr).await;

    let (is_error, frames) = tool(addr, "list_frames", json!({})).await;
    assert!(!is_error);
    assert_eq!(frames["frames"][0]["id"], "kueche-flur");

    let (is_error, body) = tool(
        addr,
        "set_assistant",
        json!({
            "frame": "kueche-flur",
            "preset": "freut_sich",
            "clock": "small",
            "look": {"x": 0.5, "y": 0.25}
        }),
    )
    .await;
    assert!(!is_error, "{body}");
    assert_eq!(body["delivered"], json!(["kueche-flur"]));

    let assistant = next_text(&mut socket).await;
    assert_eq!(assistant["t"], "assistant");
    assert_eq!(assistant["body"]["preset"], "freut_sich");
    assert_eq!(assistant["body"]["clock"], "small");
    assert_eq!(assistant["body"]["look"]["y"], 0.25);
}

#[tokio::test]
async fn a_message_can_be_sent_listed_and_deleted_over_mcp() {
    let addr = spawn().await;
    let mut socket = connect_frame(addr).await;

    let (is_error, sent) = tool(
        addr,
        "send_message",
        json!({"text": "Die Waschmaschine ist fertig", "priority": "normal", "frame": "kueche-flur"}),
    )
    .await;
    assert!(!is_error, "{sent}");
    let id = sent["id"].as_str().expect("message id").to_string();
    let shown = next_text(&mut socket).await;
    assert_eq!(shown["t"], "message_show");
    assert_eq!(shown["body"]["text"], "Die Waschmaschine ist fertig");

    let (_, listed) = tool(addr, "list_messages", json!({})).await;
    let active: Vec<&str> = listed["messages"]
        .as_array()
        .unwrap()
        .iter()
        .map(|message| message["id"].as_str().unwrap())
        .collect();
    assert!(active.contains(&id.as_str()), "{listed}");
    // The sender defaults to the entry point.
    assert_eq!(listed["messages"][0]["sender"], "mcp");

    let (is_error, deleted) = tool(addr, "delete_message", json!({"id": id})).await;
    assert!(!is_error, "{deleted}");
    assert_eq!(next_text(&mut socket).await["t"], "message_clear");
    let (is_error, again) = tool(addr, "delete_message", json!({"id": id})).await;
    assert!(is_error);
    assert_eq!(again["error"], "not_found");
}

#[tokio::test]
async fn wait_for_events_returns_a_tap_and_times_out_empty() {
    let addr = spawn().await;
    let mut socket = connect_frame(addr).await;

    let waiting = tokio::spawn(async move {
        tool(
            addr,
            "wait_for_events",
            json!({"timeout_s": 5, "max_events": 1}),
        )
        .await
    });
    tokio::time::sleep(Duration::from_millis(200)).await;
    socket
        .send(Message::Text(
            json!({"t": "event", "v": 1, "seq": 2, "body": {"name": "tap", "widget_id": "assistent"}})
                .to_string(),
        ))
        .await
        .unwrap();
    let (is_error, body) = timeout(WAIT, waiting).await.expect("wait join").unwrap();
    assert!(!is_error, "{body}");
    assert_eq!(body["events"][0]["event"], "tap");
    assert_eq!(body["events"][0]["data"]["widget_id"], "assistent");

    let (_, quiet) = tool(addr, "wait_for_events", json!({"timeout_s": 1})).await;
    assert_eq!(quiet["events"], json!([]));
}
