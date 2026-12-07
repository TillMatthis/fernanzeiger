//! Reconnect delay. The first wait is 1s, then it doubles, and it stops at 30s.

#[derive(Debug, Clone)]
pub(crate) struct Backoff {
    current: u64,
    initial: u64,
    factor: u64,
    cap: u64,
}

impl Backoff {
    pub(crate) fn standard() -> Self {
        Self::new(1_000, 2, 30_000)
    }

    pub(crate) fn new(initial: u64, factor: u64, cap: u64) -> Self {
        Self {
            current: initial,
            initial,
            factor,
            cap,
        }
    }

    /// Delay to sleep now. The next call waits longer, up to the cap.
    pub(crate) fn next_delay_ms(&mut self) -> u64 {
        let delay = self.current;
        self.current = self.current.saturating_mul(self.factor).min(self.cap);
        delay
    }

    pub(crate) fn reset(&mut self) {
        self.current = self.initial;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn delay_doubles_until_the_cap_and_reset_starts_over() {
        let mut backoff = Backoff::standard();
        assert_eq!(backoff.next_delay_ms(), 1_000);
        assert_eq!(backoff.next_delay_ms(), 2_000);
        assert_eq!(backoff.next_delay_ms(), 4_000);
        backoff.reset();
        assert_eq!(backoff.next_delay_ms(), 1_000);

        let mut capped = Backoff::new(20_000, 2, 30_000);
        assert_eq!(capped.next_delay_ms(), 20_000);
        assert_eq!(capped.next_delay_ms(), 30_000);
        assert_eq!(capped.next_delay_ms(), 30_000);
    }
}
