//! Applies the in-memory queue to connected frames and the event stream.

use std::sync::{Arc, Mutex};

use fernanzeiger_core::{
    in_quiet_hours, ClearReason, Effect, EnqueueResult, ListedMessage, MessageQueue, NewMessage,
    Priority, QueueConfig, QueueError, Surface,
};
use fernanzeiger_proto::{
    ClearReason as WireReason, MessageClear, MessagePriority, MessageShow, MessageSurface,
};

use crate::frames::{FrameCue, FrameDirectory, HubEvent};

/// Whether it is quiet hours right now.
pub(crate) type QuietCheck = Arc<dyn Fn() -> bool + Send + Sync>;

#[derive(Clone)]
pub(crate) struct Inbox {
    queue: Arc<Mutex<MessageQueue>>,
    directory: FrameDirectory,
    quiet: QuietCheck,
}

impl Inbox {
    /// An inbox that reads quiet hours (22:00 to 07:00) from the machine's clock.
    pub(crate) fn new(directory: FrameDirectory) -> Self {
        Self {
            queue: Arc::new(Mutex::new(MessageQueue::new(QueueConfig::default()))),
            directory,
            quiet: Arc::new(quiet_now),
        }
    }

    /// The same inbox and queue with another way to tell quiet hours.
    pub(crate) fn with_quiet(mut self, quiet: QuietCheck) -> Self {
        self.quiet = quiet;
        self
    }

    pub(crate) fn post(&self, message: NewMessage) -> Result<EnqueueResult, QueueError> {
        let now = crate::frames::now_ms();
        let connected = self.directory.frame_ids();
        let mut queue = self.queue.lock().expect("messages");
        let (result, effects) = queue.enqueue(message, now, &connected, (self.quiet)())?;
        drop(queue);
        self.apply(effects);
        Ok(result)
    }

    pub(crate) fn delete(&self, id: &str) -> bool {
        let now = crate::frames::now_ms();
        let connected = self.directory.frame_ids();
        let mut queue = self.queue.lock().expect("messages");
        let Some(effects) = queue.delete(id, now, &connected, (self.quiet)()) else {
            return false;
        };
        drop(queue);
        self.apply(effects);
        true
    }

    pub(crate) fn ack(&self, id: &str, frame_id: &str) -> bool {
        let now = crate::frames::now_ms();
        let connected = self.directory.frame_ids();
        let mut queue = self.queue.lock().expect("messages");
        let Some(effects) = queue.ack(id, frame_id, now, &connected, (self.quiet)()) else {
            return false;
        };
        drop(queue);
        self.apply(effects);
        true
    }

    pub(crate) fn tick(&self) {
        let now = crate::frames::now_ms();
        let connected = self.directory.frame_ids();
        let mut queue = self.queue.lock().expect("messages");
        let effects = queue.tick(now, &connected, (self.quiet)());
        drop(queue);
        self.apply(effects);
    }

    pub(crate) fn list(&self) -> (Vec<ListedMessage>, Vec<ListedMessage>) {
        self.queue.lock().expect("messages").list()
    }

    fn apply(&self, effects: Vec<Effect>) {
        for effect in effects {
            match effect {
                Effect::Show(show) => {
                    let wire = MessageShow {
                        id: show.id,
                        text: show.text,
                        title: show.title,
                        priority: match show.priority {
                            Priority::Info => MessagePriority::Info,
                            Priority::Normal => MessagePriority::Normal,
                            Priority::Important => MessagePriority::Important,
                            Priority::Critical => MessagePriority::Critical,
                        },
                        surface: match show.surface {
                            Surface::Badge => MessageSurface::Badge,
                            Surface::Bubble => MessageSurface::Bubble,
                            Surface::Takeover => MessageSurface::Takeover,
                        },
                        sender: show.sender,
                        show_ms: show.show_ms,
                        unread: show.unread,
                        eyes: show.eyes,
                        coalesced: show.coalesced,
                    };
                    let _ = self.directory.send_cue(
                        &fernanzeiger_core::FrameTarget::One(show.frame_id.clone()),
                        FrameCue::Show(wire),
                    );
                }
                Effect::Clear {
                    frame_id,
                    id,
                    reason,
                } => {
                    let _ = self.directory.send_cue(
                        &fernanzeiger_core::FrameTarget::One(frame_id),
                        FrameCue::Clear(MessageClear {
                            id,
                            reason: match reason {
                                ClearReason::Ack => WireReason::Ack,
                                ClearReason::Expired => WireReason::Expired,
                                ClearReason::Deleted => WireReason::Deleted,
                                ClearReason::Replaced => WireReason::Replaced,
                            },
                        }),
                    );
                }
                Effect::Shown {
                    id,
                    frame_id,
                    priority,
                } => self.directory.publish(HubEvent {
                    name: "message".to_string(),
                    data: serde_json::json!({
                        "type": "message",
                        "action": "shown",
                        "id": id,
                        "frame_id": frame_id,
                        "priority": priority.as_wire(),
                        "at_ms": crate::frames::now_ms(),
                    }),
                }),
                Effect::Acked { id, frame_id } => self.directory.publish(HubEvent {
                    name: "message".to_string(),
                    data: serde_json::json!({
                        "type": "message",
                        "action": "acked",
                        "id": id,
                        "frame_id": frame_id,
                        "at_ms": crate::frames::now_ms(),
                    }),
                }),
                Effect::Expired { id } => self.directory.publish(HubEvent {
                    name: "message".to_string(),
                    data: serde_json::json!({
                        "type": "message",
                        "action": "expired",
                        "id": id,
                        "at_ms": crate::frames::now_ms(),
                    }),
                }),
            }
        }
    }
}

fn quiet_now() -> bool {
    in_quiet_hours(local_hour(), 22, 7)
}

/// Local hour from `date`, cached for half a minute. The queue itself is tested
/// with an explicit quiet flag; this is only the server's clock.
fn local_hour() -> u32 {
    use std::sync::Mutex;
    use std::time::{SystemTime, UNIX_EPOCH};
    struct Cache {
        at: u64,
        hour: u32,
    }
    static CACHE: Mutex<Cache> = Mutex::new(Cache { at: 0, hour: 12 });
    let secs = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|duration| duration.as_secs())
        .unwrap_or(0);
    let mut cache = CACHE.lock().expect("hour");
    if cache.at != 0 && secs.saturating_sub(cache.at) < 30 {
        return cache.hour;
    }
    let hour = std::process::Command::new("date")
        .arg("+%H")
        .output()
        .ok()
        .and_then(|output| String::from_utf8(output.stdout).ok())
        .and_then(|text| text.trim().parse().ok())
        .unwrap_or(cache.hour);
    cache.at = secs;
    cache.hour = hour;
    hour
}
