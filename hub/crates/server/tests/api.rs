//! Live API: a frame hello, then an assistant cue and a tap on the event stream.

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

/// A hub whose quiet hours are decided here, not by the clock of the machine.
async fn spawn_quiet(quiet: bool) -> std::net::SocketAddr {
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let mut state = AppState::standalone();
    state.enable_api(TOKEN, true);
    state.set_quiet_hours(move || quiet);
    tokio::spawn(async move {
        serve_with(listener, state).await.unwrap();
    });
    addr
}

async fn spawn() -> std::net::SocketAddr {
    spawn_quiet(false).await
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

fn tap() -> String {
    json!({
        "t": "event",
        "v": 1,
        "seq": 2,
        "body": {"name": "tap", "widget_id": "assistent"}
    })
    .to_string()
}

async fn http(
    addr: std::net::SocketAddr,
    method: &str,
    path: &str,
    token: Option<&str>,
    body: Option<&str>,
) -> (u16, String) {
    let mut stream = TcpStream::connect(addr).await.unwrap();
    let auth = token
        .map(|token| format!("Authorization: Bearer {token}\r\n"))
        .unwrap_or_default();
    let payload = body.unwrap_or("");
    let length = payload.len();
    let extra = if body.is_some() {
        format!("Content-Type: application/json\r\nContent-Length: {length}\r\n")
    } else {
        String::new()
    };
    let request = format!(
        "{method} {path} HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n{auth}{extra}\r\n{payload}"
    );
    stream.write_all(request.as_bytes()).await.unwrap();
    let mut raw = Vec::new();
    stream.read_to_end(&mut raw).await.unwrap();
    let text = String::from_utf8(raw).unwrap();
    let status = text.split_whitespace().nth(1).unwrap().parse().unwrap();
    (status, text)
}

#[tokio::test]
async fn assistant_cue_reaches_the_frame_and_a_tap_is_an_event() {
    let addr = spawn().await;
    let (mut socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    socket.send(Message::Text(hello())).await.unwrap();
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");

    let (status, frames) = http(addr, "GET", "/api/v1/frames", Some(TOKEN), None).await;
    assert_eq!(status, 200);
    assert!(frames.contains("kueche-flur"), "{frames}");

    let (status, _) = http(
        addr,
        "POST",
        "/api/v1/assistant",
        Some(TOKEN),
        Some(r#"{"frame":"kueche-flur","preset":"freut_sich","clock":"small","look":{"x":0.5,"y":0.25}}"#),
    )
    .await;
    assert_eq!(status, 200);
    let assistant = next_text(&mut socket).await;
    assert_eq!(assistant["t"], "assistant");
    assert_eq!(assistant["body"]["preset"], "freut_sich");
    assert_eq!(assistant["body"]["clock"], "small");
    assert_eq!(assistant["body"]["look"]["x"], 0.5);

    let events = tokio::spawn(async move { read_events(addr).await });
    tokio::time::sleep(Duration::from_millis(50)).await;
    socket.send(Message::Text(tap())).await.unwrap();
    let stream = timeout(WAIT, events).await.expect("sse join").unwrap();
    assert!(
        stream.contains("\"type\":\"tap\"") || stream.contains("\"type\": \"tap\""),
        "{stream}"
    );
    assert!(stream.contains("assistent"), "{stream}");

    let (status, state) = http(addr, "GET", "/api/v1/state", Some(TOKEN), None).await;
    assert_eq!(status, 200);
    assert!(state.contains("\"entities\""), "{state}");
}

#[tokio::test]
async fn a_message_is_shown_on_the_frame_and_an_ack_clears_it() {
    let addr = spawn().await;
    let (mut socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    socket.send(Message::Text(hello())).await.unwrap();
    let _ = next_text(&mut socket).await;
    let _ = next_text(&mut socket).await;

    let (status, body) = http(
        addr,
        "POST",
        "/api/v1/messages",
        Some(TOKEN),
        Some(r#"{"text":"The doorbell rang","title":"Door","priority":"normal","frame":"kueche-flur"}"#),
    )
    .await;
    assert_eq!(status, 200, "{body}");
    assert!(body.contains("\"id\""), "{body}");
    let shown = next_text(&mut socket).await;
    assert_eq!(shown["t"], "message_show");
    assert_eq!(shown["body"]["surface"], "bubble");
    assert_eq!(shown["body"]["text"], "The doorbell rang");
    let id = shown["body"]["id"].as_str().unwrap();

    socket
        .send(Message::Text(
            json!({
                "t": "message_ack",
                "v": 1,
                "seq": 2,
                "body": {"id": id}
            })
            .to_string(),
        ))
        .await
        .unwrap();
    let cleared = next_text(&mut socket).await;
    assert_eq!(cleared["t"], "message_clear");
    assert_eq!(cleared["body"]["reason"], "ack");

    let (status, listed) = http(addr, "GET", "/api/v1/messages", Some(TOKEN), None).await;
    assert_eq!(status, 200, "{listed}");
    assert!(listed.contains("acked"), "{listed}");
}

#[tokio::test]
async fn a_posted_message_can_be_deleted_over_http() {
    let addr = spawn().await;
    let (status, posted) = http(
        addr,
        "POST",
        "/api/v1/messages",
        Some(TOKEN),
        Some(r#"{"text":"Pizza ist da","priority":"normal"}"#),
    )
    .await;
    assert_eq!(status, 200, "{posted}");
    let body = posted.split("\r\n\r\n").nth(1).unwrap_or_default();
    let id = serde_json::from_str::<Value>(body).unwrap()["id"]
        .as_str()
        .expect("message id")
        .to_string();

    let path = format!("/api/v1/messages/{id}");
    let (status, deleted) = http(addr, "DELETE", &path, Some(TOKEN), None).await;
    assert_eq!(status, 200, "{deleted}");
    let (status, again) = http(addr, "DELETE", &path, Some(TOKEN), None).await;
    assert_eq!(status, 404, "{again}");
    assert!(again.contains("not_found"), "{again}");
}

async fn read_events(addr: std::net::SocketAddr) -> String {
    let mut stream = TcpStream::connect(addr).await.unwrap();
    let request = format!(
        "GET /api/v1/events HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer {TOKEN}\r\nAccept: text/event-stream\r\n\r\n"
    );
    stream.write_all(request.as_bytes()).await.unwrap();
    let mut buf = Vec::new();
    let deadline = tokio::time::Instant::now() + WAIT;
    while tokio::time::Instant::now() < deadline {
        let mut chunk = [0u8; 1024];
        match timeout(Duration::from_millis(200), stream.read(&mut chunk)).await {
            Ok(Ok(0)) | Err(_) => {}
            Ok(Ok(n)) => {
                buf.extend_from_slice(&chunk[..n]);
                let text = String::from_utf8_lossy(&buf);
                if text.contains("assistent") {
                    return text.into_owned();
                }
            }
            Ok(Err(_)) => break,
        }
    }
    String::from_utf8_lossy(&buf).into_owned()
}

async fn next_text(
    socket: &mut tokio_tungstenite::WebSocketStream<tokio_tungstenite::MaybeTlsStream<TcpStream>>,
) -> Value {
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

#[tokio::test]
async fn a_normal_message_is_only_a_badge_in_quiet_hours() {
    let addr = spawn_quiet(true).await;
    let (mut socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    socket.send(Message::Text(hello())).await.unwrap();
    let _ = next_text(&mut socket).await;
    let _ = next_text(&mut socket).await;

    let (status, body) = http(
        addr,
        "POST",
        "/api/v1/messages",
        Some(TOKEN),
        Some(r#"{"text":"The doorbell rang","title":"Door","priority":"normal","frame":"kueche-flur"}"#),
    )
    .await;
    assert_eq!(status, 200, "{body}");
    let shown = next_text(&mut socket).await;
    assert_eq!(shown["t"], "message_show");
    assert_eq!(shown["body"]["surface"], "badge");
}

#[tokio::test]
async fn a_template_put_reaches_the_connected_frame_and_delete_falls_back() {
    let addr = spawn().await;
    let (mut socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    socket.send(Message::Text(hello())).await.unwrap();
    let snapshot = next_text(&mut socket).await;
    assert_eq!(snapshot["t"], "snapshot");
    let config = next_text(&mut socket).await;
    assert_eq!(config["t"], "config");
    // The standalone hub has no template file: no template in config.
    assert!(config["body"].get("template").is_none());

    let template = r#"{
        "version": 1,
        "frame_id": "kueche-flur",
        "pages": [{"id": "home", "title": "Home", "type": "grid", "widgets": [
            {"id": "licht", "kind": "light", "entity_id": "light.kitchen", "col": 0, "row": 0, "w": 1, "h": 1}
        ]}],
        "rail": [{"page": "home", "icon": "house", "label": "Home"}],
        "idle": {"home_page": "home"},
        "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30}
    }"#;
    let (status, body) = http(
        addr,
        "PUT",
        "/api/v1/templates/kueche-flur",
        Some(TOKEN),
        Some(template),
    )
    .await;
    assert_eq!(status, 200, "{body}");
    assert!(body.contains("\"delivered\":[\"kueche-flur\"]"), "{body}");

    // The frame gets the new template as a fresh config message.
    let pushed = next_text(&mut socket).await;
    assert_eq!(pushed["t"], "config");
    assert_eq!(pushed["body"]["template"]["frame_id"], json!("kueche-flur"));

    let (status, _) = http(
        addr,
        "GET",
        "/api/v1/templates/kueche-flur",
        Some(TOKEN),
        None,
    )
    .await;
    assert_eq!(status, 200);

    let (status, _) = http(
        addr,
        "DELETE",
        "/api/v1/templates/kueche-flur",
        Some(TOKEN),
        None,
    )
    .await;
    assert_eq!(status, 200);
    // Fallback again: config without a template.
    let pushed = next_text(&mut socket).await;
    assert_eq!(pushed["t"], "config");
    assert!(pushed["body"].get("template").is_none());
}

#[tokio::test]
async fn wait_for_message_returns_the_acked_action_and_times_out() {
    let addr = spawn().await;
    let (mut socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    socket.send(Message::Text(hello())).await.unwrap();
    let _ = next_text(&mut socket).await;
    let _ = next_text(&mut socket).await;

    // Unknown id is 404.
    let (status, _) = http(
        addr,
        "GET",
        "/api/v1/messages/nope/wait?timeout_s=1",
        Some(TOKEN),
        None,
    )
    .await;
    assert_eq!(status, 404);

    let (status, body) = http(
        addr,
        "POST",
        "/api/v1/messages",
        Some(TOKEN),
        Some(r#"{"text":"Shall I open the blinds?","priority":"normal","frame":"kueche-flur"}"#),
    )
    .await;
    assert_eq!(status, 200, "{body}");
    let parsed: serde_json::Value = serde_json::from_str(&body[body.find('{').unwrap()..]).unwrap();
    let id = parsed["id"].as_str().expect("id in body").to_string();

    // While it is still showing, the wait times out with finished=false.
    let (status, body) = http(
        addr,
        "GET",
        &format!("/api/v1/messages/{id}/wait?timeout_s=1"),
        Some(TOKEN),
        None,
    )
    .await;
    assert_eq!(status, 200, "{body}");
    let parsed: serde_json::Value = serde_json::from_str(&body[body.find('{').unwrap()..]).unwrap();
    assert_eq!(parsed["finished"], false, "{body}");

    // The frame acks with an action; the wait now returns finished with it.
    let ack = json!({
        "t": "message_ack",
        "v": 1,
        "seq": 2,
        "body": {"id": id, "action": "yes"}
    });
    socket.send(Message::Text(ack.to_string())).await.unwrap();

    let (status, body) = http(
        addr,
        "GET",
        &format!("/api/v1/messages/{id}/wait?timeout_s=5"),
        Some(TOKEN),
        None,
    )
    .await;
    assert_eq!(status, 200, "{body}");
    let parsed: serde_json::Value = serde_json::from_str(&body[body.find('{').unwrap()..]).unwrap();
    assert_eq!(parsed["finished"], true, "{body}");
    assert_eq!(parsed["message"]["status"], "acked");
    assert_eq!(parsed["message"]["action"], "yes");
}

#[tokio::test]
async fn play_sound_reaches_the_connected_frame_and_validates_the_body() {
    let addr = spawn().await;
    let (mut socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    let hello_audio = json!({
        "t": "hello",
        "v": 1,
        "seq": 1,
        "body": {
            "frame_id": "kueche-flur",
            "app_version": "0.1.0",
            "protocol_version": 1,
            "screen": {"width": 1280, "height": 800},
            "features": ["audio_out"]
        }
    });
    socket
        .send(Message::Text(hello_audio.to_string()))
        .await
        .unwrap();
    let _ = next_text(&mut socket).await;
    let _ = next_text(&mut socket).await;

    // Bad bodies are 400.
    for body in [
        r#"{"sound": ""}}"#,
        r#"{"sound": 5}"#,
        r#"{"frame": "kueche-flur"}}"#,
        r#"{"sound": "chime", "priority": "loud"}"#,
        r#"{"sound": "chime", "extra": 1}"#,
    ] {
        let (status, _) = http(addr, "POST", "/api/v1/play_sound", Some(TOKEN), Some(body)).await;
        assert_eq!(status, 400, "body: {body}");
    }

    // Unknown frame is 404.
    let (status, _) = http(
        addr,
        "POST",
        "/api/v1/play_sound",
        Some(TOKEN),
        Some(r#"{"sound": "chime", "frame": "ghost"}"#),
    )
    .await;
    assert_eq!(status, 404);

    // A connected frame without the audio_out feature is refused.
    let (status, _) = http(
        addr,
        "POST",
        "/api/v1/play_sound",
        Some(TOKEN),
        Some(r#"{"sound": "chime", "frame": "plain-panel"}"#),
    )
    .await;
    assert_eq!(status, 404); // not connected at all
    let (mut plain, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    let hello_plain = json!({
        "t": "hello", "v": 1, "seq": 1,
        "body": {
            "frame_id": "plain-panel",
            "app_version": "0.1.0",
            "protocol_version": 1,
            "screen": {"width": 1280, "height": 800}
        }
    });
    plain
        .send(Message::Text(hello_plain.to_string()))
        .await
        .unwrap();
    let _ = next_text(&mut plain).await;
    let _ = next_text(&mut plain).await;
    let (status, body) = http(
        addr,
        "POST",
        "/api/v1/play_sound",
        Some(TOKEN),
        Some(r#"{"sound": "chime", "frame": "plain-panel"}"#),
    )
    .await;
    assert_eq!(status, 400, "{body}");
    assert!(body.contains("frame_has_no_audio_out"), "{body}");
    // ...and "all" skips it instead of failing.
    let (status, body) = http(
        addr,
        "POST",
        "/api/v1/play_sound",
        Some(TOKEN),
        Some(r#"{"sound": "tick"}"#),
    )
    .await;
    assert_eq!(status, 200, "{body}");
    assert!(body.contains(r#""delivered":["kueche-flur"]"#), "{body}");
    assert!(body.contains(r#""skipped":["plain-panel"]"#), "{body}");
    // The "all" call already sent "tick" to the audio frame; drain it.
    let tick = next_text(&mut socket).await;
    assert_eq!(tick["t"], "play_sound");
    assert_eq!(tick["body"]["sound"], "tick");

    // Valid call: the frame receives a play_sound message.
    let (status, body) = http(
        addr,
        "POST",
        "/api/v1/play_sound",
        Some(TOKEN),
        Some(r#"{"sound": "chime", "frame": "kueche-flur", "priority": "important"}"#),
    )
    .await;
    assert_eq!(status, 200, "{body}");
    let sound = next_text(&mut socket).await;
    assert_eq!(sound["t"], "play_sound");
    assert_eq!(sound["body"]["sound"], "chime");
    assert_eq!(sound["body"]["priority"], "important");
}

/// A fake Wyoming TTS: answers `synthesize` with a fixed 4096-byte PCM chunk at 16 kHz.
async fn fake_wyoming_tts(
    listener: tokio::net::TcpListener,
    got_text: tokio::sync::mpsc::Sender<String>,
) {
    use tokio::io::{AsyncReadExt, AsyncWriteExt};
    let (mut stream, _) = listener.accept().await.unwrap();
    let mut line = String::new();
    let mut reader = stream.split();
    // Read the synthesize header line.
    let mut buf = Vec::new();
    loop {
        let mut byte = [0u8; 1];
        let n = tokio::io::AsyncReadExt::read(&mut reader.0, &mut byte)
            .await
            .unwrap();
        if n == 0 || byte[0] == b'\n' {
            break;
        }
        buf.push(byte[0]);
    }
    line = String::from_utf8(buf).unwrap();
    let header: serde_json::Value = serde_json::from_str(&line).unwrap();
    assert_eq!(header["type"], "synthesize");
    let text = header["data"]["text"].as_str().unwrap().to_string();
    got_text.send(text).await.unwrap();
    let pcm = vec![0x01u8; 4096];
    let mut out = Vec::new();
    out.extend_from_slice(
        format!(
            "{{\"type\":\"audio-start\",\"data\":{{\"rate\":16000,\"width\":2,\"channels\":1}}}}\n"
        )
        .as_bytes(),
    );
    out.extend_from_slice(
        format!(
            "{{\"type\":\"audio-chunk\",\"data\":{{\"rate\":16000}},\"payload_length\":4096}}\n"
        )
        .as_bytes(),
    );
    out.extend_from_slice(&pcm);
    out.extend_from_slice(b"{\"type\":\"audio-stop\",\"data\":{}}\n");
    stream.write_all(&out).await.unwrap();
    let _ = stream.shutdown().await;
}

/// A frame socket read that also reports binary frames.
async fn next_frame(
    socket: &mut tokio_tungstenite::WebSocketStream<
        tokio_tungstenite::MaybeTlsStream<tokio::net::TcpStream>,
    >,
) -> (bool, Vec<u8>) {
    loop {
        let item = timeout(WAIT, socket.next()).await.expect("timed out");
        match item.expect("socket closed").unwrap() {
            Message::Text(text) => return (false, text.into_bytes()),
            Message::Binary(bytes) => return (true, bytes),
            Message::Ping(_) | Message::Pong(_) => {}
            other => panic!("expected text or binary, got {other:?}"),
        }
    }
}

#[tokio::test]
async fn speak_streams_speak_start_pcm_and_speak_done_to_the_frame() {
    let tts_listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let tts_addr = tts_listener.local_addr().unwrap();
    let (got_tx, mut got_rx) = tokio::sync::mpsc::channel(1);
    tokio::spawn(fake_wyoming_tts(tts_listener, got_tx));

    let mut state = AppState::standalone();
    state.enable_api(TOKEN, true);
    // Never quiet: this test asserts delivery, and the default quiet hours made it fail whenever
    // CI ran inside 22:00-07:00. Muting is covered by the test below.
    state.set_quiet_hours(|| false);
    state.enable_voice(fernanzeiger_server::HubVoiceConfig {
        asr_host: "127.0.0.1".into(),
        asr_port: 1,
        tts_host: "127.0.0.1".into(),
        tts_port: tts_addr.port(),
        audio_token: "audio".into(),
        language: "de".into(),
        whistle_weights: None,
        needle_weights: None,
        stt_backend: fernanzeiger_voice::SttBackend::Parakeet,
        tinyasr_model: None,
        tinyasr_vad: None,
        tinyasr_threads: 1,
        stt_correction: true,
        chat: None,
        quiet: fernanzeiger_voice::QuietHours::new(0, 0),
        chat_followup: std::time::Duration::from_secs(20),
    });
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    tokio::spawn(async move {
        serve_with(listener, state).await.unwrap();
    });

    let (mut socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    let hello_audio = json!({
        "t": "hello", "v": 1, "seq": 1,
        "body": {
            "frame_id": "kueche-flur",
            "app_version": "0.1.0",
            "protocol_version": 1,
            "screen": {"width": 1280, "height": 800},
            "features": ["audio_out"]
        }
    });
    socket
        .send(Message::Text(hello_audio.to_string()))
        .await
        .unwrap();
    let _ = next_text(&mut socket).await;
    let _ = next_text(&mut socket).await;

    let (status, body) = http(
        addr,
        "POST",
        "/api/v1/speak",
        Some(TOKEN),
        Some(r#"{"text":"In der Speisekammer ist das Licht noch an","frame":"kueche-flur"}"#),
    )
    .await;
    assert_eq!(status, 200, "{body}");
    assert!(body.contains("\"delivered\":[\"kueche-flur\"]"), "{body}");
    assert!(body.contains("\"samples\":2048"), "{body}");
    assert!(body.contains("\"rate\":16000"), "{body}");

    // The TTS engine got the text.
    let text = timeout(WAIT, got_rx.recv()).await.unwrap().unwrap();
    assert_eq!(text, "In der Speisekammer ist das Licht noch an");

    // The frame got speak_start, one binary PCM frame, speak_done.
    let (is_bin, bytes) = next_frame(&mut socket).await;
    assert!(!is_bin);
    let start: serde_json::Value = serde_json::from_slice(&bytes).unwrap();
    assert_eq!(start["t"], "speak_start");
    assert_eq!(
        start["body"]["text"],
        "In der Speisekammer ist das Licht noch an"
    );
    let (is_bin, bytes) = next_frame(&mut socket).await;
    assert!(is_bin, "PCM must arrive as a binary frame");
    assert_eq!(bytes.len(), 4096);
    let (is_bin, bytes) = next_frame(&mut socket).await;
    assert!(!is_bin);
    let done: serde_json::Value = serde_json::from_slice(&bytes).unwrap();
    assert_eq!(done["t"], "speak_done");
}

#[tokio::test]
async fn speak_is_muted_in_quiet_hours_and_503_without_tts() {
    // No voice configured: a connected audio_out frame gets 503.
    let addr = spawn().await;
    let (mut socket, _) = connect_async(format!("ws://{addr}/frame")).await.unwrap();
    let hello_audio = json!({
        "t": "hello", "v": 1, "seq": 1,
        "body": {
            "frame_id": "kueche-flur",
            "app_version": "0.1.0",
            "protocol_version": 1,
            "screen": {"width": 1280, "height": 800},
            "features": ["audio_out"]
        }
    });
    socket
        .send(Message::Text(hello_audio.to_string()))
        .await
        .unwrap();
    let _ = next_text(&mut socket).await;
    let _ = next_text(&mut socket).await;
    let (status, body) = http(
        addr,
        "POST",
        "/api/v1/speak",
        Some(TOKEN),
        Some(r#"{"text":"Hallo","frame":"kueche-flur"}"#),
    )
    .await;
    assert_eq!(status, 503, "{body}");
    assert!(body.contains("tts_not_configured"), "{body}");

    // Quiet hours: muted, nothing sent, even without TTS.
    let quiet_addr = spawn_quiet(true).await;
    let (mut qsocket, _) = connect_async(format!("ws://{quiet_addr}/frame"))
        .await
        .unwrap();
    qsocket
        .send(Message::Text(hello_audio.to_string()))
        .await
        .unwrap();
    let _ = next_text(&mut qsocket).await;
    let _ = next_text(&mut qsocket).await;
    let (status, body) = http(
        quiet_addr,
        "POST",
        "/api/v1/speak",
        Some(TOKEN),
        Some(r#"{"text":"Hallo","frame":"kueche-flur"}"#),
    )
    .await;
    assert_eq!(status, 200, "{body}");
    assert!(body.contains("\"muted\":true"), "{body}");
    assert!(body.contains("\"delivered\":[]"), "{body}");
}

#[tokio::test]
async fn firmware_endpoints_serve_manifest_and_image() {
    let dir = std::env::temp_dir().join(format!("fz-firmware-test-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).unwrap();
    std::fs::write(dir.join("esp32-p4.bin"), b"fake-firmware-image").unwrap();
    std::fs::write(
        dir.join("esp32-p4.json"),
        r#"{"version":"0.2.0","sha256":"abc123"}"#,
    )
    .unwrap();
    std::env::set_var("FERNANZEIGER_FIRMWARE_DIR", &dir);

    let addr = spawn().await;
    // No token configured on this hub state would 404 the whole API; spawn() enables it.
    let (status, list) = http(addr, "GET", "/api/v1/firmware", Some(TOKEN), None).await;
    assert_eq!(status, 200, "{list}");
    let list: Value = serde_json::from_str(list.split("\r\n\r\n").nth(1).unwrap()).unwrap();
    assert_eq!(list["boards"][0]["board"], "esp32-p4");
    assert_eq!(list["boards"][0]["version"], "0.2.0");
    assert_eq!(list["boards"][0]["sha256"], "abc123");
    assert_eq!(list["boards"][0]["size"], 19);

    let (status, meta) = http(addr, "GET", "/api/v1/firmware/esp32-p4", Some(TOKEN), None).await;
    assert_eq!(status, 200, "{meta}");
    let meta: Value = serde_json::from_str(meta.split("\r\n\r\n").nth(1).unwrap()).unwrap();
    assert_eq!(meta["version"], "0.2.0");
    assert_eq!(meta["bin_url"], "/api/v1/firmware/esp32-p4/bin");

    let (status, bin) = http(
        addr,
        "GET",
        "/api/v1/firmware/esp32-p4/bin",
        Some(TOKEN),
        None,
    )
    .await;
    assert_eq!(status, 200, "{bin}");
    assert!(bin.ends_with("fake-firmware-image"), "{bin}");
    assert!(bin.contains("application/octet-stream"), "{bin}");

    let (status, unknown) = http(addr, "GET", "/api/v1/firmware/esp32-s3", Some(TOKEN), None).await;
    assert_eq!(status, 404, "{unknown}");
    let (status, traversal) = http(
        addr,
        "GET",
        "/api/v1/firmware/..%2F..%2Fetc",
        Some(TOKEN),
        None,
    )
    .await;
    assert_eq!(status, 404, "{traversal}");

    let (status, noauth) = http(addr, "GET", "/api/v1/firmware", None, None).await;
    assert_eq!(status, 401, "{noauth}");

    let _ = std::fs::remove_dir_all(&dir);
    std::env::remove_var("FERNANZEIGER_FIRMWARE_DIR");
}
