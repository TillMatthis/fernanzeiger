//! One task per connected frame.
//!
//! The reader never waits on the outbound queue. A full queue drops the
//! session instead of deadlocking against the writer.

use std::borrow::Cow;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Arc;

use axum::extract::ws::{CloseFrame, Message, WebSocket};
use fernanzeiger_proto::{
    accept_inbound, Accept, Ack, Decoded, Envelope, ErrorBody, ErrorCode, Layout, Message as Proto,
    SeqGate, Snapshot, PROTOCOL_VERSION, SEQ_GAP_TEXT,
};
use futures_util::{SinkExt, StreamExt};
use tokio::sync::mpsc;

/// Outbound texts waiting on a slow frame. Pings share this bound.
pub(crate) const OUTBOUND_QUEUE: usize = 16;

const PROTOCOL_CLOSE: u16 = 1008;

enum Outbound {
    Text(String),
    Pong(Vec<u8>),
    Close,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Step {
    Continue,
    Stop,
}

struct FrameCount(Arc<AtomicUsize>);

impl FrameCount {
    fn new(frames: Arc<AtomicUsize>) -> Self {
        frames.fetch_add(1, Ordering::Relaxed);
        Self(frames)
    }
}

impl Drop for FrameCount {
    fn drop(&mut self) {
        self.0.fetch_sub(1, Ordering::Relaxed);
    }
}

struct Session {
    tx: mpsc::Sender<Outbound>,
    inbound: SeqGate,
    outbound: SeqGate,
}

impl Session {
    fn on_text(&mut self, text: &str) -> Step {
        match accept_inbound(text, self.outbound.peek()) {
            Accept::Reject(envelope) => self.reject(envelope),
            Accept::Message(decoded) => {
                if !self.inbound.observe(decoded.seq) {
                    return self.fail(ErrorCode::SeqGap, SEQ_GAP_TEXT, None);
                }
                self.reply(decoded.message)
            }
        }
    }

    fn reject(&mut self, envelope: Envelope) -> Step {
        let fatal = closes(&envelope);
        let _ = self.outbound.issue();
        if !self.send_envelope(&envelope) {
            return Step::Stop;
        }
        if fatal {
            self.close_after_error()
        } else {
            Step::Continue
        }
    }

    fn reply(&mut self, message: Proto) -> Step {
        let response = match message {
            Proto::Hello(_) => Proto::Snapshot(Snapshot {
                entities: Vec::new(),
                layout: Layout {
                    id: "default".to_string(),
                },
            }),
            Proto::Command(command) => Proto::Ack(Ack {
                request_id: command.request_id,
                ok: false,
                error: Some("not_implemented".to_string()),
            }),
            _ => return Step::Continue,
        };
        let envelope = Decoded {
            v: PROTOCOL_VERSION,
            seq: self.outbound.issue(),
            message: response,
        }
        .to_envelope();
        if self.send_envelope(&envelope) {
            Step::Continue
        } else {
            Step::Stop
        }
    }

    fn fail(&mut self, code: ErrorCode, text: &str, peer_v: Option<u32>) -> Step {
        let envelope = Decoded::error(
            self.outbound.issue(),
            ErrorBody {
                code,
                text: text.to_string(),
                peer_v,
            },
        )
        .to_envelope();
        let _ = self.send_envelope(&envelope);
        self.close_after_error()
    }

    fn close_after_error(&self) -> Step {
        let _ = self.tx.try_send(Outbound::Close);
        Step::Stop
    }

    fn send_envelope(&self, envelope: &Envelope) -> bool {
        let text = serde_json::to_string(envelope).expect("envelope is json");
        self.tx.try_send(Outbound::Text(text)).is_ok()
    }

    fn pong(&self, payload: Vec<u8>) -> Step {
        if self.tx.try_send(Outbound::Pong(payload)).is_ok() {
            Step::Continue
        } else {
            Step::Stop
        }
    }
}

fn closes(envelope: &Envelope) -> bool {
    envelope
        .body
        .as_ref()
        .and_then(|body| body.get("code"))
        .and_then(|code| serde_json::from_value::<ErrorCode>(code.clone()).ok())
        .is_some_and(ErrorCode::closes_session)
}

pub(crate) async fn run(socket: WebSocket, frames: Arc<AtomicUsize>) {
    let _count = FrameCount::new(frames);
    let (mut sink, mut stream) = socket.split();
    let (tx, mut rx) = mpsc::channel(OUTBOUND_QUEUE);
    let writer = tokio::spawn(async move {
        while let Some(item) = rx.recv().await {
            let close = matches!(item, Outbound::Close);
            let message = match item {
                Outbound::Text(text) => Message::Text(text),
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

    let mut session = Session {
        tx,
        inbound: SeqGate::new(),
        outbound: SeqGate::new(),
    };
    while let Some(incoming) = stream.next().await {
        let step = match incoming {
            Ok(Message::Text(text)) => session.on_text(&text),
            Ok(Message::Ping(payload)) => session.pong(payload),
            Ok(Message::Close(_)) | Err(_) => Step::Stop,
            Ok(Message::Binary(_) | Message::Pong(_)) => Step::Continue,
        };
        if step == Step::Stop {
            break;
        }
    }
    drop(session);
    let _ = writer.await;
}
