//! Authenticated Home Assistant socket.
//!
//! Reconnect uses the same 1s, ×2, 30s backoff as the frame. A missing
//! configuration is not this task's problem: the hub simply does not spawn it.

use std::collections::{BTreeMap, HashMap};
use std::sync::{Arc, RwLock};
use std::time::Duration;

use futures_util::{SinkExt, StreamExt};
use serde_json::{json, Value};
use tokio::net::TcpStream;
use tokio::sync::{mpsc, oneshot, watch};
use tokio::time::timeout;
use tokio_tungstenite::tungstenite::Message;
use tokio_tungstenite::{connect_async, MaybeTlsStream, WebSocketStream};

use crate::backoff::Backoff;
use crate::config::HaConfig;
use crate::entities::{Book, HaEntity, HaNotice, WeatherNow};
use crate::{CALL_TIMEOUT, UNAVAILABLE};

const AUTH_WAIT: Duration = Duration::from_secs(10);
const PING_INTERVAL: Duration = Duration::from_secs(20);
const SUBSCRIBE_ID: u64 = 1;

type Socket = WebSocketStream<MaybeTlsStream<TcpStream>>;

enum CallKind {
    Service {
        domain: String,
        service: String,
        entity_ids: Vec<String>,
        data: Value,
        return_response: bool,
    },
    /// Home Assistant Assist: `conversation/process` with plain text.
    Conversation { text: String, language: String },
}

struct Call {
    kind: CallKind,
    reply: oneshot::Sender<Result<Value, String>>,
}

enum SessionEnd {
    Retry,
    AuthRejected,
}

/// Cloneable handle for `call_service`. The socket task owns the connection.
#[derive(Clone)]
pub struct HaHandle {
    commands: watch::Receiver<Option<mpsc::Sender<Call>>>,
    weather: Arc<RwLock<Vec<WeatherNow>>>,
}

impl HaHandle {
    pub async fn call_service(
        &self,
        domain: &str,
        service: &str,
        entity_id: &str,
        data: Value,
    ) -> Result<(), String> {
        self.dispatch(CallKind::Service {
            domain: domain.to_string(),
            service: service.to_string(),
            entity_ids: vec![entity_id.to_string()],
            data,
            return_response: false,
        })
        .await
        .map(|_| ())
    }

    /// `call_service` with `return_response`. The value is `result.response`.
    pub async fn call_service_response(
        &self,
        domain: &str,
        service: &str,
        entity_ids: &[&str],
        data: Value,
    ) -> Result<Value, String> {
        self.dispatch(CallKind::Service {
            domain: domain.to_string(),
            service: service.to_string(),
            entity_ids: entity_ids.iter().map(|id| (*id).to_string()).collect(),
            data,
            return_response: true,
        })
        .await
    }

    /// Run Assist on `text` (`conversation/process`).
    ///
    /// Returns the `result.response` object (with `response_type`, `speech`,
    /// `data`). Classify it with `fernanzeiger_voice::classify_conversation_response`
    /// for HouseBrain miss/success (plan Step 3).
    pub async fn conversation_response(
        &self,
        text: &str,
        language: &str,
    ) -> Result<Value, String> {
        self.dispatch(CallKind::Conversation {
            text: text.to_string(),
            language: language.to_string(),
        })
        .await
    }

    /// Run Assist on `text` (`conversation/process`). Returns the plain speech reply.
    pub async fn conversation_process(&self, text: &str, language: &str) -> Result<String, String> {
        let response = self.conversation_response(text, language).await?;
        Ok(speech_from_conversation(&response))
    }

    pub fn weather_now(&self) -> Vec<WeatherNow> {
        self.weather.read().expect("weather").clone()
    }

    async fn dispatch(&self, kind: CallKind) -> Result<Value, String> {
        let sender = self.commands.borrow().clone();
        let Some(sender) = sender else {
            return Err(UNAVAILABLE.to_string());
        };
        let (reply, result) = oneshot::channel();
        sender
            .send(Call { kind, reply })
            .await
            .map_err(|_| UNAVAILABLE.to_string())?;
        match timeout(CALL_TIMEOUT, result).await {
            Ok(Ok(outcome)) => outcome,
            Ok(Err(_)) => Err(UNAVAILABLE.to_string()),
            Err(_) => Err(crate::TIMEOUT.to_string()),
        }
    }
}

/// Running client. Dropping it does not stop the background task.
pub struct HaClient {
    handle: HaHandle,
    notices: tokio::sync::broadcast::Sender<HaNotice>,
    entities: Arc<RwLock<BTreeMap<String, HaEntity>>>,
}

impl HaClient {
    pub fn spawn(config: HaConfig) -> Self {
        Self::start(config, Backoff::standard())
    }

    pub(crate) fn start(config: HaConfig, backoff: Backoff) -> Self {
        let (notices, _) = tokio::sync::broadcast::channel(64);
        let entities = Arc::new(RwLock::new(BTreeMap::new()));
        let weather = Arc::new(RwLock::new(Vec::new()));
        let (commands, watch_rx) = watch::channel(None);
        let task_notices = notices.clone();
        let task_entities = Arc::clone(&entities);
        let task_weather = Arc::clone(&weather);
        tokio::spawn(async move {
            run(
                config,
                backoff,
                commands,
                task_notices,
                task_entities,
                task_weather,
            )
            .await;
        });
        Self {
            handle: HaHandle {
                commands: watch_rx,
                weather,
            },
            notices,
            entities,
        }
    }

    pub fn handle(&self) -> HaHandle {
        self.handle.clone()
    }

    pub fn subscribe(&self) -> tokio::sync::broadcast::Receiver<HaNotice> {
        self.notices.subscribe()
    }

    pub fn entities(&self) -> Vec<HaEntity> {
        self.entities
            .read()
            .expect("entity map")
            .values()
            .cloned()
            .collect()
    }
}

async fn run(
    config: HaConfig,
    mut backoff: Backoff,
    commands: watch::Sender<Option<mpsc::Sender<Call>>>,
    notices: tokio::sync::broadcast::Sender<HaNotice>,
    entities: Arc<RwLock<BTreeMap<String, HaEntity>>>,
    weather: Arc<RwLock<Vec<WeatherNow>>>,
) {
    loop {
        let end = match connect_async(&config.url).await {
            Ok((socket, _)) => {
                session(
                    socket,
                    &config,
                    &commands,
                    &notices,
                    &entities,
                    &weather,
                    &mut backoff,
                )
                .await
            }
            Err(_) => SessionEnd::Retry,
        };
        let _ = commands.send(None);
        if matches!(end, SessionEnd::AuthRejected) {
            eprintln!("home assistant rejected the access token");
        }
        let delay = backoff.next_delay_ms();
        tokio::time::sleep(Duration::from_millis(delay)).await;
    }
}

async fn session(
    mut socket: Socket,
    config: &HaConfig,
    commands: &watch::Sender<Option<mpsc::Sender<Call>>>,
    notices: &tokio::sync::broadcast::Sender<HaNotice>,
    entities: &RwLock<BTreeMap<String, HaEntity>>,
    weather: &RwLock<Vec<WeatherNow>>,
    backoff: &mut Backoff,
) -> SessionEnd {
    let Some(text) = read_text(&mut socket, AUTH_WAIT).await else {
        return SessionEnd::Retry;
    };
    if !is_type(&text, "auth_required") {
        return SessionEnd::Retry;
    }
    let auth = json!({ "type": "auth", "access_token": &config.token });
    if socket.send(Message::Text(auth.to_string())).await.is_err() {
        return SessionEnd::Retry;
    }
    let Some(text) = read_text(&mut socket, AUTH_WAIT).await else {
        return SessionEnd::Retry;
    };
    if is_type(&text, "auth_invalid") {
        return SessionEnd::AuthRejected;
    }
    if !is_type(&text, "auth_ok") {
        return SessionEnd::Retry;
    }
    backoff.reset();

    let subscribe = json!({ "id": SUBSCRIBE_ID, "type": "subscribe_entities" });
    if socket
        .send(Message::Text(subscribe.to_string()))
        .await
        .is_err()
    {
        return SessionEnd::Retry;
    }

    let (call_tx, mut call_rx) = mpsc::channel(16);
    let _ = commands.send(Some(call_tx));
    let mut pending: HashMap<u64, oneshot::Sender<Result<Value, String>>> = HashMap::new();
    let mut next_id = SUBSCRIBE_ID + 1;
    let mut book = Book::default();
    let mut first_event = true;
    let mut ping = tokio::time::interval(PING_INTERVAL);
    ping.set_missed_tick_behavior(tokio::time::MissedTickBehavior::Skip);
    ping.tick().await;

    let end = loop {
        tokio::select! {
            incoming = socket.next() => {
                match incoming {
                    Some(Ok(Message::Text(text))) => {
                        if handle_text(
                            &text,
                            &mut book,
                            &mut first_event,
                            &mut pending,
                            notices,
                            entities,
                            weather,
                        ) == Step::Stop {
                            break SessionEnd::Retry;
                        }
                    }
                    Some(Ok(Message::Ping(payload))) => {
                        if socket.send(Message::Pong(payload)).await.is_err() {
                            break SessionEnd::Retry;
                        }
                    }
                    Some(Ok(Message::Pong(_) | Message::Frame(_))) => {}
                    Some(Ok(Message::Binary(_) | Message::Close(_))) | Some(Err(_)) | None => {
                        break SessionEnd::Retry;
                    }
                }
            }
            call = call_rx.recv() => {
                let Some(call) = call else {
                    break SessionEnd::Retry;
                };
                if send_call(&mut socket, &mut pending, &mut next_id, call).await.is_err() {
                    break SessionEnd::Retry;
                }
            }
            _ = ping.tick() => {
                if socket.send(Message::Ping(Vec::new())).await.is_err() {
                    break SessionEnd::Retry;
                }
            }
        }
    };
    for (_, reply) in pending.drain() {
        let _ = reply.send(Err(UNAVAILABLE.to_string()));
    }
    end
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Step {
    Continue,
    Stop,
}

fn handle_text(
    text: &str,
    book: &mut Book,
    first_event: &mut bool,
    pending: &mut HashMap<u64, oneshot::Sender<Result<Value, String>>>,
    notices: &tokio::sync::broadcast::Sender<HaNotice>,
    entities: &RwLock<BTreeMap<String, HaEntity>>,
    weather: &RwLock<Vec<WeatherNow>>,
) -> Step {
    let Ok(value) = serde_json::from_str::<Value>(text) else {
        return Step::Continue;
    };
    match value.get("type").and_then(Value::as_str) {
        Some("result") => {
            let id = value.get("id").and_then(Value::as_u64);
            if id == Some(SUBSCRIBE_ID) && result_failed(&value) {
                return Step::Stop;
            }
            if let Some(id) = id {
                if let Some(reply) = pending.remove(&id) {
                    let _ = reply.send(interpret_result(&value));
                }
            }
        }
        Some("event") => {
            let Some(event) = value.get("event") else {
                return Step::Continue;
            };
            let notice = book.apply_event(event, *first_event);
            *first_event = false;
            publish(book, entities, weather, notices, notice);
        }
        _ => {}
    }
    Step::Continue
}

fn publish(
    book: &Book,
    entities: &RwLock<BTreeMap<String, HaEntity>>,
    weather: &RwLock<Vec<WeatherNow>>,
    notices: &tokio::sync::broadcast::Sender<HaNotice>,
    notice: HaNotice,
) {
    if let HaNotice::Update { upserts, removes } = &notice {
        if upserts.is_empty() && removes.is_empty() {
            return;
        }
    }
    let mut map = BTreeMap::new();
    for entity in book.project() {
        map.insert(entity.id.clone(), entity);
    }
    *entities.write().expect("entity map") = map;
    *weather.write().expect("weather") = book.weather_now();
    let _ = notices.send(notice);
}

async fn send_call(
    socket: &mut Socket,
    pending: &mut HashMap<u64, oneshot::Sender<Result<Value, String>>>,
    next_id: &mut u64,
    call: Call,
) -> Result<(), ()> {
    let id = *next_id;
    *next_id = next_id.saturating_add(1);
    let body = match call.kind {
        CallKind::Service {
            domain,
            service,
            entity_ids,
            data,
            return_response,
        } => {
            let entity_id = if entity_ids.len() == 1 {
                Value::String(entity_ids[0].clone())
            } else {
                Value::Array(entity_ids.into_iter().map(Value::String).collect())
            };
            let mut body = json!({
                "id": id,
                "type": "call_service",
                "domain": domain,
                "service": service,
                "target": { "entity_id": entity_id },
                "service_data": data,
            });
            if return_response {
                body["return_response"] = Value::Bool(true);
            }
            body
        }
        CallKind::Conversation { text, language } => json!({
            "id": id,
            "type": "conversation/process",
            "language": language,
            "text": text,
        }),
    };
    if socket.send(Message::Text(body.to_string())).await.is_err() {
        let _ = call.reply.send(Err(UNAVAILABLE.to_string()));
        return Err(());
    }
    pending.insert(id, call.reply);
    Ok(())
}

/// Plain speech from a `conversation/process` `result.response` object.
fn speech_from_conversation(response: &Value) -> String {
    response
        .get("speech")
        .and_then(|speech| speech.get("plain"))
        .and_then(|plain| plain.get("speech"))
        .and_then(Value::as_str)
        .map(str::trim)
        .filter(|text| !text.is_empty())
        .unwrap_or("")
        .to_string()
}

fn interpret_result(value: &Value) -> Result<Value, String> {
    if value.get("success").and_then(Value::as_bool) == Some(true) {
        return Ok(value
            .get("result")
            .and_then(|result| result.get("response"))
            .cloned()
            .unwrap_or(Value::Null));
    }
    let error = value.get("error");
    let message = error
        .and_then(|item| item.get("message"))
        .and_then(Value::as_str)
        .filter(|text| !text.is_empty());
    let code = error
        .and_then(|item| item.get("code"))
        .and_then(Value::as_str)
        .filter(|text| !text.is_empty());
    Err(message
        .or(code)
        .unwrap_or("call_service failed")
        .to_string())
}

fn is_type(text: &str, expected: &str) -> bool {
    let Ok(value) = serde_json::from_str::<Value>(text) else {
        return false;
    };
    value.get("type").and_then(Value::as_str) == Some(expected)
}

fn result_failed(value: &Value) -> bool {
    value.get("success").and_then(Value::as_bool) == Some(false)
}

async fn read_text(socket: &mut Socket, wait: Duration) -> Option<String> {
    let deadline = tokio::time::Instant::now() + wait;
    loop {
        let remaining = deadline.saturating_duration_since(tokio::time::Instant::now());
        if remaining.is_zero() {
            return None;
        }
        match timeout(remaining, socket.next()).await {
            Ok(Some(Ok(Message::Text(text)))) => return Some(text),
            Ok(Some(Ok(Message::Ping(payload)))) => {
                if socket.send(Message::Pong(payload)).await.is_err() {
                    return None;
                }
            }
            Ok(Some(Ok(Message::Pong(_) | Message::Frame(_)))) => {}
            _ => return None,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::config::HaConfig;
    use tokio::net::TcpListener;
    use tokio_tungstenite::accept_async;

    async fn next_text<S>(socket: &mut WebSocketStream<S>) -> Value
    where
        S: tokio::io::AsyncRead + tokio::io::AsyncWrite + Unpin,
    {
        loop {
            match timeout(Duration::from_secs(3), socket.next())
                .await
                .expect("timed out")
                .expect("closed")
                .expect("socket error")
            {
                Message::Text(text) => return serde_json::from_str(&text).unwrap(),
                Message::Ping(_) | Message::Pong(_) | Message::Frame(_) => {}
                other => panic!("expected text, got {other:?}"),
            }
        }
    }

    async fn scripted(listener: TcpListener, fail_call: bool) {
        let (stream, _) = listener.accept().await.unwrap();
        let mut socket = accept_async(stream).await.unwrap();
        socket
            .send(Message::Text(
                r#"{"type":"auth_required","ha_version":"2024.1.0"}"#.to_string(),
            ))
            .await
            .unwrap();
        let auth = next_text(&mut socket).await;
        assert_eq!(auth["type"], "auth");
        assert_eq!(auth["access_token"], "test-token");
        socket
            .send(Message::Text(
                r#"{"type":"auth_ok","ha_version":"2024.1.0"}"#.to_string(),
            ))
            .await
            .unwrap();
        let subscribe = next_text(&mut socket).await;
        assert_eq!(subscribe["type"], "subscribe_entities");
        assert_eq!(subscribe["id"], 1);
        socket
            .send(Message::Text(
                r#"{"id":1,"type":"result","success":true,"result":null}"#.to_string(),
            ))
            .await
            .unwrap();
        socket
            .send(Message::Text(
                r#"{"id":1,"type":"event","event":{"a":{"light.kitchen":{"s":"on","a":{"friendly_name":"Kitchen"}},"person.till":{"s":"home","a":{"friendly_name":"Till"}}}}}"#
                    .to_string(),
            ))
            .await
            .unwrap();
        let call = next_text(&mut socket).await;
        assert_eq!(call["type"], "call_service");
        assert_eq!(call["domain"], "light");
        assert_eq!(call["service"], "turn_on");
        assert_eq!(call["target"]["entity_id"], "light.kitchen");
        if !fail_call {
            assert_eq!(call["service_data"]["brightness"], 40);
        }
        let id = call["id"].clone();
        if fail_call {
            socket
                .send(Message::Text(
                    json!({
                        "id": id,
                        "type": "result",
                        "success": false,
                        "error": { "code": "unauthorized", "message": "not allowed" }
                    })
                    .to_string(),
                ))
                .await
                .unwrap();
        } else {
            socket
                .send(Message::Text(
                    json!({ "id": id, "type": "result", "success": true, "result": {} })
                        .to_string(),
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
            socket
                .send(Message::Text(
                    r#"{"id":1,"type":"event","event":{"r":["light.kitchen"]}}"#.to_string(),
                ))
                .await
                .unwrap();
        }
        let _ = timeout(Duration::from_secs(2), socket.next()).await;
    }

    fn test_config(addr: std::net::SocketAddr) -> HaConfig {
        HaConfig::from_parts(&format!("ws://{addr}/api/websocket"), "test-token").unwrap()
    }

    #[tokio::test]
    async fn subscribe_projects_entities_and_call_service_returns_the_result() {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        tokio::spawn(scripted(listener, false));
        let client = HaClient::start(test_config(addr), Backoff::new(20, 2, 100));
        let mut notices = client.subscribe();
        let reset = timeout(Duration::from_secs(3), notices.recv())
            .await
            .expect("reset timed out")
            .unwrap();
        let HaNotice::Reset(entities) = reset else {
            panic!("expected reset, got {reset:?}");
        };
        assert_eq!(entities.len(), 1);
        assert_eq!(entities[0].id, "light.kitchen");

        client
            .handle()
            .call_service(
                "light",
                "turn_on",
                "light.kitchen",
                json!({ "brightness": 40 }),
            )
            .await
            .unwrap();

        let changed = timeout(Duration::from_secs(3), notices.recv())
            .await
            .unwrap()
            .unwrap();
        let HaNotice::Update { upserts, removes } = changed else {
            panic!("expected update");
        };
        assert!(removes.is_empty());
        assert_eq!(upserts[0].state, "off");

        let removed = timeout(Duration::from_secs(3), notices.recv())
            .await
            .unwrap()
            .unwrap();
        let HaNotice::Update { removes, .. } = removed else {
            panic!("expected removal");
        };
        assert_eq!(removes, vec!["light.kitchen".to_string()]);
        assert!(client.entities().is_empty());
    }

    #[tokio::test]
    async fn a_failed_result_uses_the_home_assistant_message() {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        tokio::spawn(scripted(listener, true));
        let client = HaClient::start(test_config(addr), Backoff::new(20, 2, 100));
        let mut notices = client.subscribe();
        timeout(Duration::from_secs(3), notices.recv())
            .await
            .unwrap()
            .unwrap();
        let error = client
            .handle()
            .call_service("light", "turn_on", "light.kitchen", json!({}))
            .await
            .unwrap_err();
        assert_eq!(error, "not allowed");
    }

    #[tokio::test]
    async fn auth_failure_waits_before_the_next_attempt() {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        let server = tokio::spawn(async move {
            let mut seen = 0;
            let mut gap = Duration::ZERO;
            let mut previous = None;
            for _ in 0..2 {
                let (stream, _) = listener.accept().await.unwrap();
                let started = tokio::time::Instant::now();
                if let Some(last) = previous {
                    gap = started.saturating_duration_since(last);
                }
                previous = Some(started);
                seen += 1;
                let mut socket = accept_async(stream).await.unwrap();
                socket
                    .send(Message::Text(r#"{"type":"auth_required"}"#.to_string()))
                    .await
                    .unwrap();
                let _ = next_text(&mut socket).await;
                socket
                    .send(Message::Text(
                        r#"{"type":"auth_invalid","message":"invalid access token"}"#.to_string(),
                    ))
                    .await
                    .unwrap();
            }
            (seen, gap)
        });
        let _client = HaClient::start(test_config(addr), Backoff::new(40, 2, 80));
        let (seen, gap) = timeout(Duration::from_secs(3), server)
            .await
            .expect("reconnect timed out")
            .unwrap();
        assert_eq!(seen, 2);
        assert!(gap >= Duration::from_millis(30), "gap was {gap:?}");
    }

    #[tokio::test]
    async fn call_service_without_a_socket_is_unavailable() {
        let (_tx, rx) = watch::channel(None);
        let handle = HaHandle {
            commands: rx,
            weather: Arc::new(RwLock::new(Vec::new())),
        };
        let error = handle
            .call_service("light", "turn_on", "light.kitchen", json!({}))
            .await
            .unwrap_err();
        assert_eq!(error, UNAVAILABLE);
    }

    #[test]
    fn speech_is_read_from_conversation_response() {
        let response = json!({
            "speech": { "plain": { "speech": " Licht ist aus " } },
            "response_type": "action_done"
        });
        assert_eq!(speech_from_conversation(&response), "Licht ist aus");
        assert_eq!(speech_from_conversation(&json!({})), "");
    }

    #[test]
    fn conversation_response_doc_shape_keeps_response_type() {
        // HouseBrain (voice) reads these fields; keep the fixture honest.
        let response = json!({
            "response_type": "error",
            "data": { "code": "no_valid_targets" },
            "speech": { "plain": { "speech": "Kein Gerät" } }
        });
        assert_eq!(response["response_type"], "error");
        assert_eq!(response["data"]["code"], "no_valid_targets");
        assert_eq!(speech_from_conversation(&response), "Kein Gerät");
    }

    async fn scripted_conversation(listener: TcpListener) {
        let (stream, _) = listener.accept().await.unwrap();
        let mut socket = accept_async(stream).await.unwrap();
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
                r#"{"id":1,"type":"event","event":{"a":{}}}"#.to_string(),
            ))
            .await
            .unwrap();
        let call = next_text(&mut socket).await;
        assert_eq!(call["type"], "conversation/process");
        assert_eq!(call["text"], "Licht Küche aus");
        assert_eq!(call["language"], "de");
        let id = call["id"].clone();
        socket
            .send(Message::Text(
                json!({
                    "id": id,
                    "type": "result",
                    "success": true,
                    "result": {
                        "response": {
                            "response_type": "action_done",
                            "speech": { "plain": { "speech": "Okay" } },
                            "data": { "success": [], "failed": [] }
                        }
                    }
                })
                .to_string(),
            ))
            .await
            .unwrap();
        let _ = timeout(Duration::from_secs(2), socket.next()).await;
    }

    async fn scripted_conversation_miss(listener: TcpListener) {
        let (stream, _) = listener.accept().await.unwrap();
        let mut socket = accept_async(stream).await.unwrap();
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
                r#"{"id":1,"type":"event","event":{"a":{}}}"#.to_string(),
            ))
            .await
            .unwrap();
        let call = next_text(&mut socket).await;
        assert_eq!(call["type"], "conversation/process");
        let id = call["id"].clone();
        socket
            .send(Message::Text(
                json!({
                    "id": id,
                    "type": "result",
                    "success": true,
                    "result": {
                        "response": {
                            "response_type": "error",
                            "data": { "code": "no_intent_match" },
                            "speech": {
                                "plain": {
                                    "speech": "Entschuldigung, das habe ich nicht verstanden"
                                }
                            }
                        }
                    }
                })
                .to_string(),
            ))
            .await
            .unwrap();
        let _ = timeout(Duration::from_secs(2), socket.next()).await;
    }

    #[tokio::test]
    async fn conversation_process_returns_plain_speech() {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        tokio::spawn(scripted_conversation(listener));
        let client = HaClient::start(test_config(addr), Backoff::new(20, 2, 100));
        let mut notices = client.subscribe();
        timeout(Duration::from_secs(3), notices.recv())
            .await
            .unwrap()
            .unwrap();
        let speech = client
            .handle()
            .conversation_process("Licht Küche aus", "de")
            .await
            .unwrap();
        assert_eq!(speech, "Okay");
    }

    #[tokio::test]
    async fn conversation_response_exposes_miss_code() {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        tokio::spawn(scripted_conversation_miss(listener));
        let client = HaClient::start(test_config(addr), Backoff::new(20, 2, 100));
        let mut notices = client.subscribe();
        timeout(Duration::from_secs(3), notices.recv())
            .await
            .unwrap()
            .unwrap();
        let response = client
            .handle()
            .conversation_response("irgendwas Unsinniges", "de")
            .await
            .unwrap();
        assert_eq!(response["response_type"], "error");
        assert_eq!(response["data"]["code"], "no_intent_match");
        assert_eq!(
            speech_from_conversation(&response),
            "Entschuldigung, das habe ich nicht verstanden"
        );
    }
}
