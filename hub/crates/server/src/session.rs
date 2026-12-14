//! One task per connected frame.
//!
//! The reader never waits on the outbound queue. A full queue drops the
//! session instead of deadlocking against the writer. `call_service` is
//! awaited in this task; the Home Assistant timeout is shorter than the
//! frame's ping interval.

use std::borrow::Cow;
use std::collections::HashSet;

use axum::extract::ws::{CloseFrame, Message, WebSocket};
use fernanzeiger_core::Backend;
use fernanzeiger_ha::{INVALID_SERVICE, NOT_CONFIGURED};
use fernanzeiger_proto::{
    accept_inbound, Accept, Ack, Command, Decoded, EntityState, Envelope, ErrorBody, ErrorCode,
    Hello, Message as Proto, Pair, Paired, PairingExpired, PairingFailed, PairingPending, SeqGate,
    FEATURE_ENTITY_UNITS, PROTOCOL_VERSION, SEQ_GAP_TEXT,
};
use futures_util::{SinkExt, StreamExt};
use serde_json::json;
use tokio::sync::{broadcast, mpsc};

use crate::catalog::{Catalog, CatalogEvent};
use crate::feeds::Feeds;
use crate::frames::{FrameCue, FrameDirectory};
use crate::inbox::Inbox;
use crate::layout::Layouts;
use crate::pairing::{PairCheck, Pairing};

/// Outbound texts waiting on a slow frame. Pings share this bound.
pub(crate) const OUTBOUND_QUEUE: usize = 16;

const PROTOCOL_CLOSE: u16 = 1008;

/// Ack error for a critical service call sent without `confirm`.
pub(crate) const CRITICAL_NEEDS_CONFIRM: &str = "critical_needs_confirm";

/// Critical house actions: locks, alarms, garage doors, vehicles. A raw
/// `command` for one of these needs `confirm: true` (the frame showed the user
/// a confirmation), mirroring the voice gate in `fernanzeiger_voice::router`.
pub(crate) fn is_critical_service_call(command: &Command) -> bool {
    let domain = command
        .service
        .split_once('.')
        .map(|(d, _)| d)
        .unwrap_or("");
    if matches!(domain, "lock" | "alarm_control_panel") {
        return true;
    }
    let entity = command.entity_id.trim().to_ascii_lowercase();
    if entity.starts_with("lock.")
        || entity.starts_with("alarm_control_panel.")
        || entity.contains("garage")
        || entity.contains("auto.")
        || entity.contains("fahrzeug")
        || entity.contains("tor.")
    {
        return true;
    }
    if domain == "cover" {
        if entity.contains("tor") {
            return true;
        }
        if command
            .data
            .get("device_class")
            .and_then(|v| v.as_str())
            .is_some_and(|c| c.eq_ignore_ascii_case("garage"))
        {
            return true;
        }
    }
    false
}

enum Outbound {
    Text(String),
    /// Raw PCM of a speak announcement (between speak_start and speak_done).
    Binary(Vec<u8>),
    Pong(Vec<u8>),
    Close,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Step {
    Continue,
    Stop,
}

enum Action {
    Continue,
    Stop,
    Call(Command),
}

pub(crate) struct SessionContext {
    pub(crate) directory: FrameDirectory,
    pub(crate) inbox: Inbox,
    pub(crate) catalog: Catalog,
    pub(crate) backend: Option<std::sync::Arc<dyn Backend>>,
    pub(crate) layouts: Layouts,
    pub(crate) feeds: Feeds,
    pub(crate) pairing: Pairing,
}

struct Session {
    tx: mpsc::Sender<Outbound>,
    inbound: SeqGate,
    outbound: SeqGate,
    catalog: Catalog,
    backend: Option<std::sync::Arc<dyn Backend>>,
    layouts: Layouts,
    feeds: Feeds,
    directory: FrameDirectory,
    inbox: Inbox,
    cues: mpsc::Sender<FrameCue>,
    frame_id: Option<String>,
    generation: Option<u64>,
    ready: bool,
    pairing: Pairing,
    /// The unpaired `hello` waiting for a `pair` answer, when pairing.
    pending_hello: Option<Hello>,
    /// The frame listed `entity_units`: its entities carry `unit` and `device_class`.
    units: bool,
    /// When set, Snapshot / EntityDelta only include these ids (template live set).
    /// `None` means no template — keep legacy full catalog for that session.
    entity_allow: Option<HashSet<String>>,
    seen: u64,
    feed_seen: u64,
}

impl Session {
    fn on_text(&mut self, text: &str) -> Action {
        match accept_inbound(text, self.outbound.peek()) {
            Accept::Reject(envelope) => self.reject(envelope),
            Accept::Message(decoded) => {
                if !self.inbound.observe(decoded.seq) {
                    return self.fail(ErrorCode::SeqGap, SEQ_GAP_TEXT);
                }
                self.reply(decoded.message)
            }
        }
    }

    fn reject(&mut self, envelope: Envelope) -> Action {
        let fatal = closes(&envelope);
        let _ = self.outbound.issue();
        if !self.send_envelope(&envelope) {
            return Action::Stop;
        }
        if fatal {
            self.close_after_error()
        } else {
            Action::Continue
        }
    }

    fn reply(&mut self, message: Proto) -> Action {
        match message {
            Proto::Hello(hello) => self.on_hello(hello),
            Proto::Pair(pair) => self.on_pair(pair),
            Proto::Command(command) => {
                // A command is only valid on an authenticated, registered session.
                if !self.ready {
                    return self.fail(ErrorCode::NotPaired, "hello (and pairing) first");
                }
                if is_critical_service_call(&command) && !command.confirm {
                    if let Some(frame_id) = &self.frame_id {
                        self.directory.publish_ack(
                            frame_id,
                            &command.request_id,
                            false,
                            Some(CRITICAL_NEEDS_CONFIRM),
                        );
                    }
                    let ack = Ack {
                        request_id: command.request_id.clone(),
                        ok: false,
                        error: Some(CRITICAL_NEEDS_CONFIRM.to_string()),
                    };
                    return step_action(self.send_message(Proto::Ack(ack)));
                }
                if let Some(frame_id) = &self.frame_id {
                    self.directory.publish_command(
                        frame_id,
                        &command.request_id,
                        &command.entity_id,
                        &command.service,
                    );
                }
                Action::Call(command)
            }
            Proto::MessageAck(ack) => {
                if let Some(frame_id) = &self.frame_id {
                    self.inbox.ack(&ack.id, frame_id, ack.action.clone());
                }
                Action::Continue
            }
            Proto::Event(event) => {
                if let Some(frame_id) = &self.frame_id {
                    self.directory.publish_tap(frame_id, &event.widget_id);
                }
                Action::Continue
            }
            _ => Action::Continue,
        }
    }

    /// A `hello` decides whether this session is a paired frame, a pairing
    /// request, or (in legacy open mode) a plain connection.
    fn on_hello(&mut self, hello: Hello) -> Action {
        if let Some(token) = hello.token.clone() {
            if self.pairing.token_valid(&hello.frame_id, &token) {
                return self.complete_hello(hello);
            }
            return self.fail(ErrorCode::NotPaired, "unknown or revoked token");
        }
        if self.pairing.requires_token() {
            if !hello.pair {
                return self.fail(ErrorCode::NotPaired, "pairing required");
            }
            let pending = self.pairing.begin_pending(
                &hello.frame_id,
                &hello.app_version,
                hello.screen.width,
                hello.screen.height,
            );
            return match pending {
                Some(expires_in_s) => {
                    self.pending_hello = Some(hello);
                    step_action(
                        self.send_message(Proto::PairingPending(PairingPending { expires_in_s })),
                    )
                }
                None => self.fail(ErrorCode::NotPaired, "already paired; present its token"),
            };
        }
        self.complete_hello(hello)
    }

    /// A `pair` answer to `pairing_pending`: verify the code, issue the token.
    fn on_pair(&mut self, pair: Pair) -> Action {
        let Some(hello) = self.pending_hello.clone() else {
            return self.fail(ErrorCode::NotPaired, "pair before hello");
        };
        match self.pairing.verify_pair(&hello.frame_id, &pair.code) {
            Ok(token) => {
                if self.send_message(Proto::Paired(Paired { token })) == Step::Stop {
                    return Action::Stop;
                }
                self.complete_hello(hello)
            }
            Err(err) => {
                if err.kind == PairCheck::WrongCode {
                    return step_action(self.send_message(Proto::PairingFailed(PairingFailed {
                        reason: "wrong_code".to_string(),
                        attempts_left: err.attempts_left,
                    })));
                }
                let _ = self.send_message(Proto::PairingExpired(PairingExpired {}));
                Action::Stop
            }
        }
    }

    /// Authenticated `hello`: register the frame and send snapshot + config.
    fn complete_hello(&mut self, hello: Hello) -> Action {
        self.register(&hello);
        let config = self.layouts.config_for(&hello);
        self.entity_allow = config.template.as_ref().map(|template| {
            template
                .live_set_entity_ids()
                .into_iter()
                .collect::<HashSet<_>>()
        });
        if let (Some(frame_id), Some(allow)) = (&self.frame_id, &self.entity_allow) {
            eprintln!(
                "frame {frame_id}: live-set snapshot scoped to {} entities",
                allow.len()
            );
        }
        let (generation, mut snapshot) = self.catalog.snapshot_parts();
        filter_live_set(&mut snapshot.entities, self.entity_allow.as_ref());
        self.seen = generation;
        self.ready = true;
        if self.send_message(Proto::Snapshot(snapshot)) == Step::Stop {
            return Action::Stop;
        }
        if self.send_message(Proto::Config(config)) == Step::Stop {
            return Action::Stop;
        }
        step_action(self.send_feeds())
    }

    fn on_catalog(&mut self, event: CatalogEvent) -> Step {
        if !self.ready || event.generation() <= self.seen {
            return Step::Continue;
        }
        if let CatalogEvent::Registry(generation) = event {
            // Registry changes carry no entity payload for frames; voice
            // keyword/tool refresh listens to the same catalog events.
            self.seen = generation;
            return Step::Continue;
        }
        if let CatalogEvent::Delta {
            generation,
            entities,
        } = &event
        {
            if *generation == self.catalog.generation() {
                let mut entities = entities.clone();
                filter_live_set(&mut entities, self.entity_allow.as_ref());
                if entities.is_empty() {
                    self.seen = *generation;
                    return Step::Continue;
                }
                self.seen = *generation;
                return self.send_message(Proto::EntityDelta(Catalog::delta_message(entities)));
            }
        }
        self.send_current_snapshot()
    }

    fn on_lagged(&mut self) -> Step {
        if !self.ready {
            return Step::Continue;
        }
        self.send_current_snapshot()
    }

    fn send_feeds(&mut self) -> Step {
        let (generation, forecast, calendar) = self.feeds.current();
        if generation == 0 || generation <= self.feed_seen {
            return Step::Continue;
        }
        self.feed_seen = generation;
        if self.send_message(Proto::Forecast(forecast)) == Step::Stop {
            return Step::Stop;
        }
        self.send_message(Proto::Calendar(calendar))
    }

    fn send_current_snapshot(&mut self) -> Step {
        let (generation, mut snapshot) = self.catalog.snapshot_parts();
        if generation <= self.seen {
            return Step::Continue;
        }
        filter_live_set(&mut snapshot.entities, self.entity_allow.as_ref());
        self.seen = generation;
        self.send_message(Proto::Snapshot(snapshot))
    }

    async fn call(&mut self, command: Command) -> Step {
        let request_id = command.request_id.clone();
        let ack = match prepare_call(&command) {
            Err(error) => Ack {
                request_id,
                ok: false,
                error: Some(error),
            },
            Ok((domain, service, data)) => {
                let result = match &self.backend {
                    None => Err(NOT_CONFIGURED.to_string()),
                    Some(backend) => {
                        backend
                            .call_service(domain, service, &command.entity_id, data)
                            .await
                    }
                };
                Ack {
                    request_id,
                    ok: result.is_ok(),
                    error: result.err(),
                }
            }
        };
        if let Some(frame_id) = &self.frame_id {
            self.directory
                .publish_ack(frame_id, &ack.request_id, ack.ok, ack.error.as_deref());
        }
        self.send_message(Proto::Ack(ack))
    }

    fn register(&mut self, hello: &Hello) {
        self.units = hello.has_feature(FEATURE_ENTITY_UNITS);
        if let Some(generation) = self.generation.take() {
            if let Some(id) = self.frame_id.take() {
                self.directory.unregister(&id, generation);
            }
        }
        let generation = self.directory.register(hello, self.cues.clone());
        self.frame_id = Some(hello.frame_id.clone());
        self.generation = Some(generation);
        self.inbox.tick();
    }

    fn unregister(&mut self) {
        if let (Some(id), Some(generation)) = (self.frame_id.take(), self.generation.take()) {
            self.directory.unregister(&id, generation);
        }
    }

    fn fail(&mut self, code: ErrorCode, text: &str) -> Action {
        let envelope = Decoded::error(
            self.outbound.issue(),
            ErrorBody {
                code,
                text: text.to_string(),
                peer_v: None,
            },
        )
        .to_envelope();
        let _ = self.send_envelope(&envelope);
        self.close_after_error()
    }

    fn close_after_error(&self) -> Action {
        let _ = self.tx.try_send(Outbound::Close);
        Action::Stop
    }

    fn send_message(&mut self, mut message: Proto) -> Step {
        // A frame parser rejects fields it does not know: unit and device class go only to a frame
        // that listed `entity_units`.
        if !self.units {
            match &mut message {
                Proto::Snapshot(snapshot) => snapshot.entities.iter_mut().for_each(strip_units),
                Proto::EntityDelta(delta) => delta.entities.iter_mut().for_each(strip_units),
                _ => {}
            }
        }
        let envelope = Decoded {
            v: PROTOCOL_VERSION,
            seq: self.outbound.issue(),
            message,
        }
        .to_envelope();
        if self.send_envelope(&envelope) {
            Step::Continue
        } else {
            Step::Stop
        }
    }

    fn send_envelope(&self, envelope: &Envelope) -> bool {
        let text = serde_json::to_string(envelope).expect("envelope is json");
        self.tx.try_send(Outbound::Text(text)).is_ok()
    }

    fn send_binary(&self, bytes: Vec<u8>) -> Step {
        if self.tx.try_send(Outbound::Binary(bytes)).is_ok() {
            Step::Continue
        } else {
            Step::Stop
        }
    }

    fn pong(&self, payload: Vec<u8>) -> Step {
        if self.tx.try_send(Outbound::Pong(payload)).is_ok() {
            Step::Continue
        } else {
            Step::Stop
        }
    }
}

fn prepare_call(command: &Command) -> Result<(&str, &str, serde_json::Value), String> {
    parse_service_parts(&command.service, &command.data)
}

/// Split `domain.service` and normalise `data`, shared by the frame `command`
/// path and the HTTP/MCP service route so both validate alike.
pub(crate) fn parse_service_parts<'a>(
    service: &'a str,
    data: &'a serde_json::Value,
) -> Result<(&'a str, &'a str, serde_json::Value), String> {
    let (domain, service) = service
        .split_once('.')
        .filter(|(domain, service)| !domain.is_empty() && !service.is_empty())
        .ok_or_else(|| INVALID_SERVICE.to_string())?;
    if !(data.is_null() || data.is_object()) {
        return Err(INVALID_SERVICE.to_string());
    }
    let data = if data.is_object() {
        data.clone()
    } else {
        json!({})
    };
    Ok((domain, service, data))
}

fn closes(envelope: &Envelope) -> bool {
    envelope
        .body
        .as_ref()
        .and_then(|body| body.get("code"))
        .and_then(|code| serde_json::from_value::<ErrorCode>(code.clone()).ok())
        .is_some_and(ErrorCode::closes_session)
}

fn step_action(step: Step) -> Action {
    match step {
        Step::Continue => Action::Continue,
        Step::Stop => Action::Stop,
    }
}

pub(crate) async fn run(socket: WebSocket, ctx: SessionContext) {
    let SessionContext {
        directory,
        inbox,
        catalog,
        backend,
        layouts,
        feeds,
        pairing,
    } = ctx;
    let (mut sink, mut stream) = socket.split();
    let (tx, mut rx) = mpsc::channel(OUTBOUND_QUEUE);
    let (cues, mut cue_rx) = mpsc::channel(OUTBOUND_QUEUE);
    let writer = tokio::spawn(async move {
        while let Some(item) = rx.recv().await {
            let close = matches!(item, Outbound::Close);
            let message = match item {
                Outbound::Text(text) => Message::Text(text),
                Outbound::Binary(bytes) => Message::Binary(bytes),
                Outbound::Pong(payload) => Message::Pong(payload),
                Outbound::Close => Message::Close(Some(CloseFrame {
                    code: PROTOCOL_CLOSE,
                    reason: Cow::Borrowed("protocol"),
                })),
            };
            if sink.send(message).await.is_err() {
                break;
            }
            if close {
                break;
            }
        }
    });

    let mut notices = catalog.subscribe();
    let mut feed_notes = feeds.subscribe();
    let mut session = Session {
        tx,
        inbound: SeqGate::new(),
        outbound: SeqGate::new(),
        catalog,
        backend,
        layouts,
        feeds,
        directory,
        inbox,
        cues,
        frame_id: None,
        generation: None,
        ready: false,
        pairing,
        pending_hello: None,
        units: false,
        entity_allow: None,
        seen: 0,
        feed_seen: 0,
    };
    loop {
        tokio::select! {
            incoming = stream.next() => {
                let step = match incoming {
                    Some(Ok(Message::Text(text))) => match session.on_text(&text) {
                        Action::Call(command) => session.call(command).await,
                        Action::Continue => Step::Continue,
                        Action::Stop => Step::Stop,
                    },
                    Some(Ok(Message::Ping(payload))) => session.pong(payload),
                    Some(Ok(Message::Close(_))) | Some(Err(_)) | None => Step::Stop,
                    Some(Ok(Message::Binary(_) | Message::Pong(_))) => Step::Continue,
                };
                if step == Step::Stop {
                    break;
                }
            }
            event = notices.recv() => {
                let step = match event {
                    Ok(event) => session.on_catalog(event),
                    Err(broadcast::error::RecvError::Lagged(_)) => session.on_lagged(),
                    Err(broadcast::error::RecvError::Closed) => Step::Continue,
                };
                if step == Step::Stop {
                    break;
                }
            }
            note = feed_notes.recv() => {
                let step = match note {
                    Ok(_) | Err(broadcast::error::RecvError::Lagged(_)) => session.send_feeds(),
                    Err(broadcast::error::RecvError::Closed) => Step::Continue,
                };
                if step == Step::Stop {
                    break;
                }
            }
            cue = cue_rx.recv() => {
                let step = match cue {
                    Some(FrameCue::Assistant(cue)) => session.send_message(Proto::Assistant(cue)),
                    Some(FrameCue::Show(show)) => session.send_message(Proto::MessageShow(show)),
                    Some(FrameCue::Clear(clear)) => session.send_message(Proto::MessageClear(clear)),
                    Some(FrameCue::Config(config)) => session.send_message(Proto::Config(config)),
                    Some(FrameCue::PlaySound(sound)) => {
                        session.send_message(Proto::PlaySound(sound))
                    }
                    Some(FrameCue::SpeakStart(start)) => {
                        session.send_message(Proto::SpeakStart(start))
                    }
                    Some(FrameCue::SpeakPcm(pcm)) => session.send_binary(pcm),
                    Some(FrameCue::SpeakDone(done)) => session.send_message(Proto::SpeakDone(done)),
                    None => Step::Continue,
                };
                if step == Step::Stop {
                    break;
                }
            }
        }
    }
    session.unregister();
    drop(session);
    let _ = writer.await;
}

fn strip_units(entity: &mut EntityState) {
    entity.unit = None;
    entity.device_class = None;
}

/// Keep only entities in the frame live set. `None` allow-list means no scoping (no template).
fn filter_live_set(entities: &mut Vec<EntityState>, allow: Option<&HashSet<String>>) {
    let Some(allow) = allow else {
        return;
    };
    entities.retain(|entity| allow.contains(&entity.id));
}
