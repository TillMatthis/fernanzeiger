//! Connected frames and the outbound event stream.
//!
//! A frame is listed after a valid `hello`. Assistant cues are `try_send`s on
//! that session's channel so a slow panel cannot block the API task.

use std::collections::BTreeMap;
use std::sync::{Arc, RwLock};
use std::time::{SystemTime, UNIX_EPOCH};

use fernanzeiger_core::FrameTarget;
use fernanzeiger_proto::{Assistant, Config, Hello, MessageClear, MessageShow, PlaySound, Screen};
use serde_json::{json, Value};
use tokio::sync::{broadcast, mpsc};

const EVENT_CAP: usize = 64;

#[derive(Clone)]
pub(crate) struct FrameDirectory {
    inner: Arc<RwLock<State>>,
    events: broadcast::Sender<HubEvent>,
}

struct State {
    frames: BTreeMap<String, LiveFrame>,
    next_gen: u64,
}

struct LiveFrame {
    info: FrameInfo,
    generation: u64,
    tx: mpsc::Sender<FrameCue>,
}

#[derive(Debug, Clone)]
pub(crate) enum FrameCue {
    Assistant(Assistant),
    Show(MessageShow),
    Clear(MessageClear),
    /// A new `config` (template) pushed by the API.
    Config(Config),
    /// Play a built-in sound on the frame's speaker.
    PlaySound(PlaySound),
    /// Start a spoken announcement; `SpeakPcm` chunks and `SpeakDone` follow.
    SpeakStart(fernanzeiger_proto::SpeakStart),
    /// One binary PCM chunk (s16le, 16 kHz, mono) of a `speak_start` announcement.
    SpeakPcm(Vec<u8>),
    SpeakDone(fernanzeiger_proto::SpeakDone),
}

/// Rebuild the `hello` facts of a connected frame, to compute its `config` again
/// when its template changes.
pub(crate) fn hello_of(info: &FrameInfo) -> Hello {
    Hello {
        frame_id: info.id.clone(),
        app_version: info.app_version.clone(),
        protocol_version: info.protocol_version,
        screen: Screen {
            width: info.width,
            height: info.height,
        },
        features: info.features.clone(),
        token: None,
        pair: false,
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub(crate) struct FrameInfo {
    pub id: String,
    pub app_version: String,
    pub protocol_version: u32,
    pub width: u32,
    pub height: u32,
    pub features: Vec<String>,
    pub connected_at_ms: i64,
}

impl FrameInfo {
    pub fn has_feature(&self, name: &str) -> bool {
        self.features.iter().any(|f| f == name)
    }
}

#[derive(Debug, Clone, PartialEq)]
pub(crate) struct HubEvent {
    pub name: String,
    pub data: Value,
}

pub(crate) enum AssistDelivery {
    Missing,
    Sent {
        delivered: Vec<String>,
        failed: Vec<String>,
    },
}

impl FrameDirectory {
    pub(crate) fn new() -> Self {
        let (events, _) = broadcast::channel(EVENT_CAP);
        Self {
            inner: Arc::new(RwLock::new(State {
                frames: BTreeMap::new(),
                next_gen: 1,
            })),
            events,
        }
    }

    pub(crate) fn len(&self) -> usize {
        self.inner.read().expect("frames").frames.len()
    }

    pub(crate) fn list(&self) -> Vec<FrameInfo> {
        self.inner
            .read()
            .expect("frames")
            .frames
            .values()
            .map(|live| live.info.clone())
            .collect()
    }

    pub(crate) fn subscribe(&self) -> broadcast::Receiver<HubEvent> {
        self.events.subscribe()
    }

    /// Replace any previous session with the same id. Returns the generation to unregister.
    pub(crate) fn frame_ids(&self) -> Vec<String> {
        self.inner
            .read()
            .expect("frames")
            .frames
            .keys()
            .cloned()
            .collect()
    }

    pub(crate) fn register(&self, hello: &Hello, tx: mpsc::Sender<FrameCue>) -> u64 {
        let info = FrameInfo {
            id: hello.frame_id.clone(),
            app_version: hello.app_version.clone(),
            protocol_version: hello.protocol_version,
            width: hello.screen.width,
            height: hello.screen.height,
            features: hello.features.clone(),
            connected_at_ms: now_ms(),
        };
        let mut state = self.inner.write().expect("frames");
        let generation = state.next_gen;
        state.next_gen = state.next_gen.saturating_add(1);
        state.frames.insert(
            info.id.clone(),
            LiveFrame {
                info: info.clone(),
                generation,
                tx,
            },
        );
        drop(state);
        self.publish(HubEvent {
            name: "connect".to_string(),
            data: json!({
                "type": "connect",
                "frame_id": info.id,
                "app_version": info.app_version,
                "protocol_version": info.protocol_version,
                "screen": {"width": info.width, "height": info.height},
                "at_ms": info.connected_at_ms,
            }),
        });
        generation
    }

    pub(crate) fn unregister(&self, id: &str, generation: u64) {
        let mut state = self.inner.write().expect("frames");
        let current = state
            .frames
            .get(id)
            .is_some_and(|live| live.generation == generation);
        if !current {
            return;
        }
        state.frames.remove(id);
        drop(state);
        self.publish(HubEvent {
            name: "disconnect".to_string(),
            data: json!({
                "type": "disconnect",
                "frame_id": id,
                "at_ms": now_ms(),
            }),
        });
    }

    pub(crate) fn send_assistant(&self, target: &FrameTarget, cue: Assistant) -> AssistDelivery {
        self.send_cue(target, FrameCue::Assistant(cue))
    }

    /// Push a new `config` to one connected frame.
    pub(crate) fn send_config(&self, frame_id: &str, config: Config) -> AssistDelivery {
        self.send_cue(
            &FrameTarget::One(frame_id.to_string()),
            FrameCue::Config(config),
        )
    }

    pub(crate) fn send_cue(&self, target: &FrameTarget, cue: FrameCue) -> AssistDelivery {
        let state = self.inner.read().expect("frames");
        let ids: Vec<String> = match target {
            FrameTarget::All => state.frames.keys().cloned().collect(),
            FrameTarget::One(id) => {
                if !state.frames.contains_key(id) {
                    return AssistDelivery::Missing;
                }
                vec![id.clone()]
            }
        };
        let mut delivered = Vec::new();
        let mut failed = Vec::new();
        for id in ids {
            let Some(live) = state.frames.get(&id) else {
                failed.push(id);
                continue;
            };
            match live.tx.try_send(cue.clone()) {
                Ok(()) => delivered.push(id),
                Err(_) => failed.push(id),
            }
        }
        AssistDelivery::Sent { delivered, failed }
    }

    pub(crate) fn publish(&self, event: HubEvent) {
        let _ = self.events.send(event);
    }

    pub(crate) fn publish_tap(&self, frame_id: &str, widget_id: &str) {
        self.publish(HubEvent {
            name: "tap".to_string(),
            data: json!({
                "type": "tap",
                "frame_id": frame_id,
                "widget_id": widget_id,
                "at_ms": now_ms(),
            }),
        });
    }

    pub(crate) fn publish_command(
        &self,
        frame_id: &str,
        request_id: &str,
        entity_id: &str,
        service: &str,
    ) {
        self.publish(HubEvent {
            name: "tap".to_string(),
            data: json!({
                "type": "tap",
                "frame_id": frame_id,
                "request_id": request_id,
                "entity_id": entity_id,
                "service": service,
                "at_ms": now_ms(),
            }),
        });
    }

    pub(crate) fn publish_ack(
        &self,
        frame_id: &str,
        request_id: &str,
        ok: bool,
        error: Option<&str>,
    ) {
        let mut data = json!({
            "type": "ack",
            "frame_id": frame_id,
            "request_id": request_id,
            "ok": ok,
            "at_ms": now_ms(),
        });
        if let Some(error) = error {
            data["error"] = json!(error);
        }
        self.publish(HubEvent {
            name: "ack".to_string(),
            data,
        });
    }
}

pub(crate) fn now_ms() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|duration| duration.as_millis() as i64)
        .unwrap_or(0)
}

#[cfg(test)]
mod tests {
    use super::*;
    use fernanzeiger_proto::Screen;

    fn hello(id: &str) -> Hello {
        Hello {
            frame_id: id.to_string(),
            app_version: "0.1.0".to_string(),
            protocol_version: 1,
            screen: Screen {
                width: 1280,
                height: 800,
            },
            features: Vec::new(),
            token: None,
            pair: false,
        }
    }

    #[test]
    fn register_lists_the_frame_and_a_stale_generation_does_not_remove_it() {
        let directory = FrameDirectory::new();
        let (tx, _rx) = mpsc::channel(1);
        let first = directory.register(&hello("kueche"), tx.clone());
        let second = directory.register(&hello("kueche"), tx);
        assert_eq!(directory.len(), 1);
        directory.unregister("kueche", first);
        assert_eq!(directory.len(), 1);
        directory.unregister("kueche", second);
        assert_eq!(directory.len(), 0);
    }
}
