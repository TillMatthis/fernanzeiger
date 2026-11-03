//! `Session` port: listen state, quiet hours, chat follow-ups (barge-in later).
//!
//! One session per frame. Step 9 will hang barge-in / full-duplex off this port.
//! See `docs/voice-plan.md` Schritt 5 / 9.

use std::time::{Duration, Instant};

use crate::chat::ChatMessage;
use crate::tools::ToolCall;

/// Default quiet window (same shape as panel night quiet).
pub const DEFAULT_QUIET_FROM_MINUTES: u32 = 22 * 60; // 22:00
pub const DEFAULT_QUIET_TO_MINUTES: u32 = 7 * 60; // 07:00

/// How long after a ChatBrain answer the next utterance stays in chat mode.
pub const DEFAULT_CHAT_FOLLOWUP: Duration = Duration::from_secs(20);

/// Spoken when keyword alone opens a chat follow-up.
pub const CHAT_PROMPT_DE: &str = "Ja?";

/// Hörzustand for one frame's voice path.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum ListenState {
    #[default]
    Idle,
    Listening,
    Thinking,
    Speaking,
    /// Waiting for ja/nein after a confidence / critical confirm.
    AwaitingConfirm,
    /// Open chat follow-up window (no keyword needed).
    ChatFollowUp,
}

/// Clock window when non-house chat follow-ups stay closed.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct QuietHours {
    /// Minutes from midnight, inclusive start.
    pub from_minutes: u32,
    /// Minutes from midnight, exclusive end (wraps overnight when from > to).
    pub to_minutes: u32,
}

impl Default for QuietHours {
    fn default() -> Self {
        Self {
            from_minutes: DEFAULT_QUIET_FROM_MINUTES,
            to_minutes: DEFAULT_QUIET_TO_MINUTES,
        }
    }
}

impl QuietHours {
    pub fn new(from_minutes: u32, to_minutes: u32) -> Self {
        Self {
            from_minutes: from_minutes % (24 * 60),
            to_minutes: to_minutes % (24 * 60),
        }
    }

    /// Parse `HH:MM` pairs (env). Invalid → default.
    pub fn from_hm(from: &str, to: &str) -> Self {
        match (parse_hhmm(from), parse_hhmm(to)) {
            (Some(f), Some(t)) if f != t => Self::new(f, t),
            _ => Self::default(),
        }
    }

    pub fn contains_minutes(&self, minutes: u32) -> bool {
        let m = minutes % (24 * 60);
        if self.from_minutes == self.to_minutes {
            return false;
        }
        if self.from_minutes < self.to_minutes {
            m >= self.from_minutes && m < self.to_minutes
        } else {
            m >= self.from_minutes || m < self.to_minutes
        }
    }
}

fn parse_hhmm(text: &str) -> Option<u32> {
    let (h, m) = text.trim().split_once(':')?;
    let h: u32 = h.parse().ok()?;
    let m: u32 = m.parse().ok()?;
    if h > 23 || m > 59 {
        return None;
    }
    Some(h * 60 + m)
}

/// Per-frame voice session (listen / quiet / confirm / chat history).
#[derive(Debug, Clone)]
pub struct VoiceSession {
    pub frame_id: String,
    pub listen: ListenState,
    pub quiet: QuietHours,
    pub chat_followup: Duration,
    pub chat_history: Vec<ChatMessage>,
    follow_up_until: Option<Instant>,
    pending_confirm: Option<ToolCall>,
}

impl VoiceSession {
    pub fn new(frame_id: impl Into<String>) -> Self {
        Self {
            frame_id: frame_id.into(),
            listen: ListenState::Idle,
            quiet: QuietHours::default(),
            chat_followup: DEFAULT_CHAT_FOLLOWUP,
            chat_history: Vec::new(),
            follow_up_until: None,
            pending_confirm: None,
        }
    }

    pub fn with_quiet(mut self, quiet: QuietHours) -> Self {
        self.quiet = quiet;
        self
    }

    pub fn with_chat_followup(mut self, duration: Duration) -> Self {
        self.chat_followup = duration;
        self
    }

    pub fn set_listen(&mut self, state: ListenState) {
        self.listen = state;
    }

    /// Mic capture started (`/audio` `start`). Preserves confirm / chat follow-up.
    pub fn begin_capture(&mut self) {
        match self.listen {
            ListenState::AwaitingConfirm | ListenState::ChatFollowUp => {}
            _ => self.listen = ListenState::Listening,
        }
    }

    /// Panel sent `end_of_speech`; STT/route about to run. Preserves confirm / chat follow-up.
    pub fn mark_thinking(&mut self) {
        if self.listen == ListenState::Listening {
            self.listen = ListenState::Thinking;
        }
    }

    /// TTS playback about to start. Preserves confirm / chat follow-up.
    pub fn mark_speaking(&mut self) {
        match self.listen {
            ListenState::Listening | ListenState::Thinking => {
                self.listen = ListenState::Speaking;
            }
            _ => {}
        }
    }

    /// Playback finished; clear leftover capture/think/speak without dropping confirm / chat.
    pub fn settle_after_playback(&mut self) {
        match self.listen {
            ListenState::Listening | ListenState::Thinking | ListenState::Speaking => {
                self.listen = ListenState::Idle;
            }
            _ => {}
        }
    }

    pub fn pending_confirm(&self) -> Option<&ToolCall> {
        self.pending_confirm.as_ref()
    }

    pub fn take_pending_confirm(&mut self) -> Option<ToolCall> {
        let call = self.pending_confirm.take();
        if self.listen == ListenState::AwaitingConfirm {
            self.listen = ListenState::Idle;
        }
        call
    }

    pub fn await_confirm(&mut self, call: ToolCall) {
        self.pending_confirm = Some(call);
        self.listen = ListenState::AwaitingConfirm;
        self.clear_chat_followup();
    }

    pub fn clear_confirm(&mut self) {
        self.pending_confirm = None;
        if self.listen == ListenState::AwaitingConfirm {
            self.listen = ListenState::Idle;
        }
    }

    /// Quiet hours block opening / extending chat follow-ups (house commands still ok).
    pub fn allows_chat(&self, now_minutes: u32) -> bool {
        !self.quiet.contains_minutes(now_minutes)
    }

    pub fn in_chat_followup(&self, now: Instant) -> bool {
        self.listen == ListenState::ChatFollowUp
            && self
                .follow_up_until
                .is_some_and(|until| now < until)
    }

    pub fn open_chat_followup(&mut self, now: Instant) {
        self.listen = ListenState::ChatFollowUp;
        self.follow_up_until = Some(now + self.chat_followup);
    }

    pub fn bump_chat_followup(&mut self, now: Instant) {
        if self.listen == ListenState::ChatFollowUp || self.follow_up_until.is_some() {
            self.listen = ListenState::ChatFollowUp;
            self.follow_up_until = Some(now + self.chat_followup);
        }
    }

    pub fn clear_chat_followup(&mut self) {
        self.follow_up_until = None;
        if self.listen == ListenState::ChatFollowUp {
            self.listen = ListenState::Idle;
        }
        self.chat_history.clear();
    }

    pub fn expire_followup_if_needed(&mut self, now: Instant) {
        if let Some(until) = self.follow_up_until {
            if now >= until {
                self.clear_chat_followup();
            }
        }
    }

    pub fn push_chat(&mut self, message: ChatMessage) {
        self.chat_history.push(message);
    }

    /// Barge-in hook for Step 9 — no-op in V1 half-duplex.
    pub fn on_barge_in(&mut self) {
        // Step 9: stop playback, flip listen state. Intentionally empty now.
    }
}

/// Minutes from midnight for a civil time (test / hub clock injection).
pub fn minutes_from_hms(hour: u32, minute: u32) -> u32 {
    (hour % 24) * 60 + (minute % 60)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn quiet_hours_overnight() {
        let q = QuietHours::default();
        assert!(q.contains_minutes(minutes_from_hms(22, 0)));
        assert!(q.contains_minutes(minutes_from_hms(3, 0)));
        assert!(!q.contains_minutes(minutes_from_hms(7, 0)));
        assert!(!q.contains_minutes(minutes_from_hms(21, 59)));
    }

    #[test]
    fn confirm_roundtrip() {
        let mut s = VoiceSession::new("frame-a");
        let call = ToolCall::new("light_set", serde_json::json!({"on": true}));
        s.await_confirm(call.clone());
        assert_eq!(s.listen, ListenState::AwaitingConfirm);
        assert_eq!(s.take_pending_confirm(), Some(call));
        assert_eq!(s.listen, ListenState::Idle);
    }

    #[test]
    fn chat_followup_expires() {
        let mut s = VoiceSession::new("f").with_chat_followup(Duration::from_millis(10));
        let now = Instant::now();
        s.open_chat_followup(now);
        assert!(s.in_chat_followup(now));
        s.expire_followup_if_needed(now + Duration::from_millis(20));
        assert!(!s.in_chat_followup(Instant::now()));
        assert!(s.chat_history.is_empty());
    }

    #[test]
    fn quiet_blocks_chat_flag() {
        let s = VoiceSession::new("f");
        assert!(!s.allows_chat(minutes_from_hms(23, 0)));
        assert!(s.allows_chat(minutes_from_hms(12, 0)));
    }

    #[test]
    fn parses_hhmm() {
        let q = QuietHours::from_hm("23:30", "06:00");
        assert_eq!(q.from_minutes, 23 * 60 + 30);
        assert_eq!(q.to_minutes, 6 * 60);
    }

    #[test]
    fn capture_listen_preserves_confirm_and_chat() {
        let mut s = VoiceSession::new("f");
        s.begin_capture();
        assert_eq!(s.listen, ListenState::Listening);
        s.mark_thinking();
        assert_eq!(s.listen, ListenState::Thinking);
        s.mark_speaking();
        assert_eq!(s.listen, ListenState::Speaking);
        s.settle_after_playback();
        assert_eq!(s.listen, ListenState::Idle);

        s.await_confirm(ToolCall::new("light_set", serde_json::json!({"on": true})));
        s.begin_capture();
        assert_eq!(s.listen, ListenState::AwaitingConfirm);
        s.mark_thinking();
        assert_eq!(s.listen, ListenState::AwaitingConfirm);

        let now = Instant::now();
        s.clear_confirm();
        s.open_chat_followup(now);
        s.begin_capture();
        assert_eq!(s.listen, ListenState::ChatFollowUp);
        s.settle_after_playback();
        assert_eq!(s.listen, ListenState::ChatFollowUp);
    }
}
