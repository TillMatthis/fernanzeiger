//! In-memory message queue. One bubble or takeover per frame; badges can stack.
//!
//! Ordering is priority, then age. The same `dedupe_key` replaces text in place.
//! Quiet hours keep info, normal, and important as badges. Critical still takes over.

use std::collections::{BTreeMap, VecDeque};

/// How loud a message is, and therefore how it is shown.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub enum Priority {
    Info = 0,
    Normal = 1,
    Important = 2,
    Critical = 3,
}

impl Priority {
    pub fn as_wire(self) -> &'static str {
        match self {
            Self::Info => "info",
            Self::Normal => "normal",
            Self::Important => "important",
            Self::Critical => "critical",
        }
    }

    pub fn parse(value: &str) -> Option<Self> {
        match value {
            "info" => Some(Self::Info),
            "normal" => Some(Self::Normal),
            "important" => Some(Self::Important),
            "critical" => Some(Self::Critical),
            _ => None,
        }
    }

    fn rank(self) -> u8 {
        self as u8
    }
}

/// What the frame should draw.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Surface {
    Badge,
    Bubble,
    Takeover,
}

impl Surface {
    pub fn as_wire(self) -> &'static str {
        match self {
            Self::Badge => "badge",
            Self::Bubble => "bubble",
            Self::Takeover => "takeover",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ClearReason {
    Ack,
    Expired,
    Deleted,
    Replaced,
}

impl ClearReason {
    pub fn as_wire(self) -> &'static str {
        match self {
            Self::Ack => "ack",
            Self::Expired => "expired",
            Self::Deleted => "deleted",
            Self::Replaced => "replaced",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Finish {
    Acked,
    Expired,
    Deleted,
}

/// Tunables taken from `assistant-motion.json` → `messaging`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct QueueConfig {
    pub rate_limit: u32,
    pub rate_window_ms: i64,
    pub important_wait_ms: i64,
    pub repeat_after_ms: i64,
    pub normal_show_ms: u64,
    pub important_show_ms: u64,
    pub max_active: usize,
    pub history_limit: usize,
    pub title_max: usize,
    pub quiet_start_hour: u32,
    pub quiet_end_hour: u32,
}

impl Default for QueueConfig {
    fn default() -> Self {
        Self {
            rate_limit: 8,
            rate_window_ms: 60_000,
            important_wait_ms: 4_000,
            repeat_after_ms: 600_000,
            normal_show_ms: 12_000,
            important_show_ms: 30_000,
            max_active: 64,
            history_limit: 40,
            title_max: 40,
            quiet_start_hour: 22,
            quiet_end_hour: 7,
        }
    }
}

/// `start` inclusive, `end` exclusive. A window that passes midnight wraps.
pub fn in_quiet_hours(hour: u32, start: u32, end: u32) -> bool {
    if start == end || hour > 23 {
        return false;
    }
    if start < end {
        hour >= start && hour < end
    } else {
        hour >= start || hour < end
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct NewMessage {
    pub text: String,
    pub title: Option<String>,
    pub priority: Priority,
    pub ttl_s: Option<u64>,
    pub sender: String,
    pub frame: Option<String>,
    pub dedupe_key: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum QueueError {
    EmptyText,
    TitleTooLong,
    RateLimited,
    Full,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct EnqueueResult {
    pub id: String,
    pub replaced: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Show {
    pub frame_id: String,
    pub id: String,
    pub text: String,
    pub title: Option<String>,
    pub priority: Priority,
    pub surface: Surface,
    pub sender: String,
    pub show_ms: Option<u64>,
    pub unread: u32,
    pub eyes: Option<String>,
    pub coalesced: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Effect {
    Show(Show),
    Clear {
        frame_id: String,
        id: String,
        reason: ClearReason,
    },
    Shown {
        id: String,
        frame_id: String,
        priority: Priority,
    },
    Acked {
        id: String,
        frame_id: String,
        action: Option<String>,
    },
    Expired {
        id: String,
    },
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ListedMessage {
    pub id: String,
    pub text: String,
    pub title: Option<String>,
    pub priority: Priority,
    pub sender: String,
    pub frame: Option<String>,
    pub dedupe_key: Option<String>,
    pub status: String,
    pub action: Option<String>,
    pub created_ms: i64,
    pub expires_ms: Option<i64>,
}

#[derive(Clone, Copy)]
struct Face {
    surface: Surface,
    since_ms: i64,
}

struct Item {
    id: String,
    text: String,
    title: Option<String>,
    priority: Priority,
    sender: String,
    frame: Option<String>,
    dedupe_key: Option<String>,
    created_ms: i64,
    expires_ms: Option<i64>,
    faces: BTreeMap<String, Face>,
    finish: Option<Finish>,
    /// The action the user tapped, when the message was acked with one.
    action: Option<String>,
}

pub struct MessageQueue {
    config: QueueConfig,
    next_id: u64,
    items: Vec<Item>,
    history: VecDeque<ListedMessage>,
    hits: BTreeMap<String, VecDeque<i64>>,
}

impl MessageQueue {
    pub fn new(config: QueueConfig) -> Self {
        Self {
            config,
            next_id: 1,
            items: Vec::new(),
            history: VecDeque::new(),
            hits: BTreeMap::new(),
        }
    }

    pub fn enqueue(
        &mut self,
        message: NewMessage,
        now_ms: i64,
        connected: &[String],
        quiet: bool,
    ) -> Result<(EnqueueResult, Vec<Effect>), QueueError> {
        let text = message.text.trim().to_string();
        if text.is_empty() {
            return Err(QueueError::EmptyText);
        }
        if message
            .title
            .as_ref()
            .is_some_and(|title| title.chars().count() > self.config.title_max)
        {
            return Err(QueueError::TitleTooLong);
        }
        let sender = {
            let trimmed = message.sender.trim();
            if trimmed.is_empty() {
                "api".to_string()
            } else {
                trimmed.to_string()
            }
        };
        if let Some(key) = message
            .dedupe_key
            .as_ref()
            .map(|key| key.trim().to_string())
            .filter(|key| !key.is_empty())
        {
            if let Some(index) = self.items.iter().position(|item| {
                item.finish.is_none() && item.dedupe_key.as_deref() == Some(key.as_str())
            }) {
                let id = self.items[index].id.clone();
                self.items[index].text = text;
                self.items[index].title = message.title;
                self.items[index].priority = message.priority;
                self.items[index].expires_ms = expiry(now_ms, message.ttl_s, message.priority);
                let effects = self.coalesce_shows(index);
                let more = self.present(now_ms, connected, quiet);
                let mut effects = effects;
                effects.extend(more);
                return Ok((EnqueueResult { id, replaced: true }, effects));
            }
        }
        self.prune_hits(sender.as_str(), now_ms);
        let recent = self
            .hits
            .get(sender.as_str())
            .map(|hits| hits.len())
            .unwrap_or(0);
        if recent >= self.config.rate_limit as usize {
            return Err(QueueError::RateLimited);
        }
        if self.items.len() >= self.config.max_active {
            return Err(QueueError::Full);
        }
        self.hits
            .entry(sender.clone())
            .or_default()
            .push_back(now_ms);
        let id = format!("m{}", self.next_id);
        self.next_id = self.next_id.saturating_add(1);
        self.items.push(Item {
            id: id.clone(),
            text,
            title: message.title,
            priority: message.priority,
            sender,
            frame: message
                .frame
                .filter(|frame| !frame.is_empty() && frame != "all"),
            dedupe_key: message.dedupe_key.filter(|key| !key.trim().is_empty()),
            created_ms: now_ms,
            expires_ms: expiry(now_ms, message.ttl_s, message.priority),
            faces: BTreeMap::new(),
            finish: None,
            action: None,
        });
        let effects = self.present(now_ms, connected, quiet);
        Ok((
            EnqueueResult {
                id,
                replaced: false,
            },
            effects,
        ))
    }

    pub fn delete(
        &mut self,
        id: &str,
        now_ms: i64,
        connected: &[String],
        quiet: bool,
    ) -> Option<Vec<Effect>> {
        let _ = (now_ms, connected, quiet);
        let index = self
            .items
            .iter()
            .position(|item| item.id == id && item.finish.is_none())?;
        Some(self.finish(index, Finish::Deleted, ClearReason::Deleted))
    }

    pub fn ack(
        &mut self,
        id: &str,
        frame_id: &str,
        action: Option<String>,
        now_ms: i64,
        connected: &[String],
        quiet: bool,
    ) -> Option<Vec<Effect>> {
        let index = self
            .items
            .iter()
            .position(|item| item.id == id && item.finish.is_none())?;
        if !self.items[index].targets(frame_id) && self.items[index].faces.contains_key(frame_id) {
            // A frame that was showing it may still ack.
        }
        self.items[index].action = action.clone();
        let mut effects = self.finish(index, Finish::Acked, ClearReason::Ack);
        effects.push(Effect::Acked {
            id: id.to_string(),
            frame_id: frame_id.to_string(),
            action,
        });
        effects.extend(self.present(now_ms, connected, quiet));
        Some(effects)
    }

    pub fn tick(&mut self, now_ms: i64, connected: &[String], quiet: bool) -> Vec<Effect> {
        self.present(now_ms, connected, quiet)
    }

    pub fn list(&self) -> (Vec<ListedMessage>, Vec<ListedMessage>) {
        let active = self.items.iter().map(Item::listed).collect();
        let history = self.history.iter().cloned().collect();
        (active, history)
    }

    fn present(&mut self, now_ms: i64, connected: &[String], quiet: bool) -> Vec<Effect> {
        let mut effects = self.expire(now_ms);
        for frame in connected {
            effects.extend(self.advance_frame(frame, now_ms, quiet));
        }
        effects
    }

    fn expire(&mut self, now_ms: i64) -> Vec<Effect> {
        let mut effects = Vec::new();
        let expired: Vec<usize> = self
            .items
            .iter()
            .enumerate()
            .filter(|(_, item)| {
                item.finish.is_none() && item.expires_ms.is_some_and(|at| at <= now_ms)
            })
            .map(|(index, _)| index)
            .collect();
        for index in expired.into_iter().rev() {
            let id = self.items[index].id.clone();
            effects.extend(self.finish(index, Finish::Expired, ClearReason::Expired));
            effects.push(Effect::Expired { id });
        }
        effects
    }

    fn advance_frame(&mut self, frame: &str, now_ms: i64, quiet: bool) -> Vec<Effect> {
        let mut effects = Vec::new();
        if let Some(id) = self.occupying_id(frame).map(|id| id.to_string()) {
            if let Some(index) = self.index_of(&id) {
                let face = self.items[index].faces.get(frame).copied();
                let priority = self.items[index].priority;
                if let Some(face) = face {
                    let age = now_ms.saturating_sub(face.since_ms);
                    let preempt_critical = self.waiting_rank(frame) == Some(Priority::Critical)
                        && priority != Priority::Critical;
                    let preempt_important = self.waiting_rank(frame) == Some(Priority::Important)
                        && priority < Priority::Important
                        && age >= self.config.important_wait_ms
                        && face.surface == Surface::Bubble;
                    let done = show_limit(priority, face.surface, &self.config)
                        .is_some_and(|limit| age >= limit as i64);
                    let bubble_finished = done && face.surface == Surface::Bubble;
                    let held = face.surface == Surface::Takeover && !preempt_critical;
                    if (preempt_critical || preempt_important || bubble_finished) && !held {
                        effects.extend(self.demote(index, frame));
                    }
                }
            }
        }
        if self.occupying_id(frame).is_none() {
            if let Some(index) = self.repeat_index(frame, now_ms) {
                effects.extend(self.open(index, frame, now_ms, quiet, false));
            } else if let Some(index) = self.pick(frame) {
                effects.extend(self.open(index, frame, now_ms, quiet, false));
            }
        }
        effects
    }

    fn demote(&mut self, index: usize, frame: &str) -> Vec<Effect> {
        if let Some(face) = self.items[index].faces.get_mut(frame) {
            face.surface = Surface::Badge;
        }
        self.show_effect(index, frame, false)
    }

    fn open(
        &mut self,
        index: usize,
        frame: &str,
        now_ms: i64,
        quiet: bool,
        coalesced: bool,
    ) -> Vec<Effect> {
        let priority = self.items[index].priority;
        let surface = surface_for(priority, quiet);
        let eyes = if quiet && priority == Priority::Important {
            Some("doest".to_string())
        } else {
            None
        };
        self.items[index].faces.insert(
            frame.to_string(),
            Face {
                surface,
                since_ms: now_ms,
            },
        );
        let mut effects = self.show_effect_with(index, frame, coalesced, eyes);
        if !coalesced {
            effects.push(Effect::Shown {
                id: self.items[index].id.clone(),
                frame_id: frame.to_string(),
                priority,
            });
        }
        effects
    }

    fn show_effect(&mut self, index: usize, frame: &str, coalesced: bool) -> Vec<Effect> {
        self.show_effect_with(index, frame, coalesced, None)
    }

    fn show_effect_with(
        &self,
        index: usize,
        frame: &str,
        coalesced: bool,
        eyes: Option<String>,
    ) -> Vec<Effect> {
        let item = &self.items[index];
        let surface = item
            .faces
            .get(frame)
            .map(|face| face.surface)
            .unwrap_or(Surface::Badge);
        vec![Effect::Show(Show {
            frame_id: frame.to_string(),
            id: item.id.clone(),
            text: item.text.clone(),
            title: item.title.clone(),
            priority: item.priority,
            surface,
            sender: item.sender.clone(),
            show_ms: show_limit(item.priority, surface, &self.config),
            unread: self.unread(frame),
            eyes,
            coalesced,
        })]
    }

    fn coalesce_shows(&self, index: usize) -> Vec<Effect> {
        let frames: Vec<String> = self.items[index].faces.keys().cloned().collect();
        let mut effects = Vec::new();
        for frame in frames {
            effects.extend(self.show_effect_with(index, &frame, true, None));
        }
        effects
    }

    fn finish(&mut self, index: usize, finish: Finish, reason: ClearReason) -> Vec<Effect> {
        let mut effects = Vec::new();
        let frames: Vec<String> = self.items[index].faces.keys().cloned().collect();
        let id = self.items[index].id.clone();
        for frame in frames {
            effects.push(Effect::Clear {
                frame_id: frame,
                id: id.clone(),
                reason,
            });
        }
        self.items[index].finish = Some(finish);
        self.items[index].faces.clear();
        let listed = self.items[index].listed();
        self.history.push_back(listed);
        while self.history.len() > self.config.history_limit {
            self.history.pop_front();
        }
        self.items.remove(index);
        effects
    }

    fn occupying_id(&self, frame: &str) -> Option<&str> {
        self.items.iter().find_map(|item| {
            item.faces.get(frame).and_then(|face| match face.surface {
                Surface::Bubble | Surface::Takeover => Some(item.id.as_str()),
                Surface::Badge => None,
            })
        })
    }

    fn waiting_rank(&self, frame: &str) -> Option<Priority> {
        self.pick(frame).map(|index| self.items[index].priority)
    }

    fn pick(&self, frame: &str) -> Option<usize> {
        let mut best: Option<(usize, u8, i64)> = None;
        for (index, item) in self.items.iter().enumerate() {
            if item.finish.is_some() || !item.targets(frame) || item.faces.contains_key(frame) {
                continue;
            }
            let rank = item.priority.rank();
            let older = best.is_none_or(|(_, best_rank, created)| {
                rank > best_rank || (rank == best_rank && item.created_ms < created)
            });
            if older {
                best = Some((index, rank, item.created_ms));
            }
        }
        best.map(|(index, _, _)| index)
    }

    fn repeat_index(&self, frame: &str, now_ms: i64) -> Option<usize> {
        self.items.iter().position(|item| {
            item.finish.is_none()
                && item.priority == Priority::Important
                && item.targets(frame)
                && item.faces.get(frame).is_some_and(|face| {
                    face.surface == Surface::Badge
                        && now_ms.saturating_sub(face.since_ms) >= self.config.repeat_after_ms
                })
        })
    }

    fn unread(&self, frame: &str) -> u32 {
        self.items
            .iter()
            .filter(|item| item.finish.is_none() && item.targets(frame))
            .count() as u32
    }

    fn index_of(&self, id: &str) -> Option<usize> {
        self.items.iter().position(|item| item.id == id)
    }

    fn prune_hits(&mut self, sender: &str, now_ms: i64) {
        let Some(hits) = self.hits.get_mut(sender) else {
            return;
        };
        let window = self.config.rate_window_ms;
        while hits
            .front()
            .is_some_and(|at| now_ms.saturating_sub(*at) >= window)
        {
            hits.pop_front();
        }
    }
}

impl Item {
    fn targets(&self, frame: &str) -> bool {
        self.frame.as_deref().is_none_or(|target| target == frame)
    }

    fn listed(&self) -> ListedMessage {
        let status = if let Some(finish) = self.finish {
            match finish {
                Finish::Acked => "acked",
                Finish::Expired => "expired",
                Finish::Deleted => "deleted",
            }
        } else if self
            .faces
            .values()
            .any(|face| matches!(face.surface, Surface::Bubble | Surface::Takeover))
        {
            "showing"
        } else if self
            .faces
            .values()
            .any(|face| face.surface == Surface::Badge)
        {
            "badge"
        } else {
            "waiting"
        };
        ListedMessage {
            id: self.id.clone(),
            text: self.text.clone(),
            title: self.title.clone(),
            priority: self.priority,
            sender: self.sender.clone(),
            frame: self.frame.clone(),
            dedupe_key: self.dedupe_key.clone(),
            status: status.to_string(),
            action: self.action.clone(),
            created_ms: self.created_ms,
            expires_ms: self.expires_ms,
        }
    }
}

fn expiry(now_ms: i64, ttl_s: Option<u64>, priority: Priority) -> Option<i64> {
    let ttl = ttl_s.or(match priority {
        Priority::Info => Some(3600),
        Priority::Normal => Some(21_600),
        Priority::Important | Priority::Critical => None,
    })?;
    Some(now_ms.saturating_add((ttl as i64).saturating_mul(1000)))
}

fn surface_for(priority: Priority, quiet: bool) -> Surface {
    if quiet && priority != Priority::Critical {
        return Surface::Badge;
    }
    match priority {
        Priority::Info => Surface::Badge,
        Priority::Normal | Priority::Important => Surface::Bubble,
        Priority::Critical => Surface::Takeover,
    }
}

fn show_limit(priority: Priority, surface: Surface, config: &QueueConfig) -> Option<u64> {
    match surface {
        Surface::Badge | Surface::Takeover => None,
        Surface::Bubble => Some(match priority {
            Priority::Important => config.important_show_ms,
            _ => config.normal_show_ms,
        }),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn queue() -> MessageQueue {
        MessageQueue::new(QueueConfig {
            rate_limit: 2,
            rate_window_ms: 60_000,
            important_wait_ms: 4_000,
            repeat_after_ms: 1_000,
            normal_show_ms: 12_000,
            important_show_ms: 30_000,
            ..QueueConfig::default()
        })
    }

    fn msg(text: &str, priority: Priority) -> NewMessage {
        NewMessage {
            text: text.to_string(),
            title: None,
            priority,
            ttl_s: None,
            sender: "bot".to_string(),
            frame: Some("kueche".to_string()),
            dedupe_key: None,
        }
    }

    fn frames() -> Vec<String> {
        vec!["kueche".to_string()]
    }

    fn shows(effects: &[Effect]) -> Vec<&Show> {
        effects
            .iter()
            .filter_map(|effect| match effect {
                Effect::Show(show) => Some(show),
                _ => None,
            })
            .collect()
    }

    #[test]
    fn higher_priority_is_shown_before_an_older_normal() {
        let mut queue = queue();
        queue
            .enqueue(msg("later", Priority::Normal), 1, &frames(), false)
            .unwrap();
        let (_result, effects) = queue
            .enqueue(msg("now", Priority::Critical), 2, &frames(), false)
            .unwrap();
        let shown: Vec<_> = effects
            .iter()
            .filter_map(|effect| match effect {
                Effect::Shown { id, priority, .. } => Some((id.as_str(), *priority)),
                _ => None,
            })
            .collect();
        assert!(shown
            .iter()
            .any(|(_, priority)| *priority == Priority::Critical));
        let visible = shows(&effects);
        assert_eq!(visible.last().unwrap().priority, Priority::Critical);
        assert_eq!(visible.last().unwrap().surface, Surface::Takeover);
    }

    #[test]
    fn dedupe_keeps_the_id_and_does_not_restart() {
        let mut queue = queue();
        let (first, _) = queue
            .enqueue(
                NewMessage {
                    dedupe_key: Some("door".to_string()),
                    ..msg("one", Priority::Normal)
                },
                0,
                &frames(),
                false,
            )
            .unwrap();
        let (second, effects) = queue
            .enqueue(
                NewMessage {
                    text: "two".to_string(),
                    dedupe_key: Some("door".to_string()),
                    ..msg("two", Priority::Normal)
                },
                50,
                &frames(),
                false,
            )
            .unwrap();
        assert!(second.replaced);
        assert_eq!(first.id, second.id);
        assert!(effects.iter().any(|effect| matches!(
            effect,
            Effect::Show(show) if show.coalesced && show.text == "two"
        )));
        assert!(!effects
            .iter()
            .any(|effect| matches!(effect, Effect::Shown { .. })));
    }

    #[test]
    fn rate_limit_is_per_sender() {
        let mut queue = queue();
        queue
            .enqueue(msg("a", Priority::Info), 0, &frames(), false)
            .unwrap();
        queue
            .enqueue(msg("b", Priority::Info), 10, &frames(), false)
            .unwrap();
        let err = queue
            .enqueue(msg("c", Priority::Info), 20, &frames(), false)
            .unwrap_err();
        assert_eq!(err, QueueError::RateLimited);
        let other = queue.enqueue(
            NewMessage {
                sender: "other".to_string(),
                ..msg("d", Priority::Info)
            },
            30,
            &frames(),
            false,
        );
        assert!(other.is_ok());
    }

    #[test]
    fn quiet_hours_hold_normal_as_a_badge_and_let_critical_through() {
        assert!(in_quiet_hours(22, 22, 7));
        assert!(in_quiet_hours(6, 22, 7));
        assert!(!in_quiet_hours(7, 22, 7));
        assert!(!in_quiet_hours(21, 22, 7));
        let mut queue = queue();
        let (_, effects) = queue
            .enqueue(msg("hi", Priority::Normal), 0, &frames(), true)
            .unwrap();
        assert_eq!(shows(&effects)[0].surface, Surface::Badge);
        let (_, effects) = queue
            .enqueue(msg("alarm", Priority::Critical), 10, &frames(), true)
            .unwrap();
        assert_eq!(shows(&effects).last().unwrap().surface, Surface::Takeover);
    }

    #[test]
    fn ttl_expires_without_an_ack() {
        let mut queue = queue();
        let (result, _) = queue
            .enqueue(
                NewMessage {
                    ttl_s: Some(1),
                    ..msg("soon", Priority::Info)
                },
                0,
                &frames(),
                false,
            )
            .unwrap();
        let effects = queue.tick(1_000, &frames(), false);
        assert!(effects.iter().any(|effect| matches!(
            effect,
            Effect::Expired { id } if id == &result.id
        )));
        let (active, history) = queue.list();
        assert!(active.is_empty());
        assert_eq!(history[0].status, "expired");
    }

    #[test]
    fn important_waits_four_seconds_then_a_bubble_becomes_a_badge() {
        let mut queue = queue();
        queue
            .enqueue(msg("chat", Priority::Normal), 0, &frames(), false)
            .unwrap();
        queue
            .enqueue(msg("hey", Priority::Important), 1, &frames(), false)
            .unwrap();
        let early = queue.tick(2_000, &frames(), false);
        assert!(shows(&early)
            .iter()
            .all(|show| show.priority != Priority::Important || show.surface != Surface::Bubble));
        let later = queue.tick(4_001, &frames(), false);
        assert!(shows(&later).iter().any(|show| {
            show.priority == Priority::Important && show.surface == Surface::Bubble
        }));
    }
}
