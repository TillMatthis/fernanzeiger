/// Per-direction sequence counter.
///
/// The first accepted or issued value is `1`. A gap or a replay does not move
/// the counter. `0` is rejected before a message reaches the gate.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SeqGate {
    next: u64,
}

/// Text of a `seq_gap` error.
pub const SEQ_GAP_TEXT: &str = "sequence gap";

impl Default for SeqGate {
    fn default() -> Self {
        Self::new()
    }
}

impl SeqGate {
    pub fn new() -> Self {
        Self { next: 1 }
    }

    pub fn peek(&self) -> u64 {
        self.next
    }

    /// Take the next outbound sequence number.
    pub fn issue(&mut self) -> u64 {
        let seq = self.next;
        self.next = self.next.saturating_add(1);
        seq
    }

    /// Accept `seq` only when it is exactly the next expected value.
    pub fn observe(&mut self, seq: u64) -> bool {
        if seq == self.next {
            self.next = self.next.saturating_add(1);
            true
        } else {
            false
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn counts_start_at_one_and_step_by_one() {
        let mut gate = SeqGate::new();
        assert_eq!(gate.peek(), 1);
        assert!(gate.observe(1));
        assert!(gate.observe(2));
        assert_eq!(gate.issue(), 3);
        assert_eq!(gate.peek(), 4);
    }

    #[test]
    fn a_gap_or_replay_does_not_advance() {
        let mut gate = SeqGate::new();
        assert!(gate.observe(1));
        assert!(!gate.observe(3));
        assert_eq!(gate.peek(), 2);
        assert!(!gate.observe(1));
        assert!(gate.observe(2));
    }
}
