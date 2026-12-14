//! TOFU pairing of frames: a frame joins only after the user approves it in
//! the admin frontend (`/api/v1/pairing` or the MCP tools) and types the shown
//! one-time code on the frame.
//!
//! Paired frames are persisted to a JSON file (`FERNANZEIGER_FRAMES_FILE`,
//! default `frames.json`) as SHA-256 token hashes, never plaintext tokens.
//! Pending entries live only in memory and expire.

use std::collections::{BTreeMap, HashMap};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};

/// How the hub treats a `hello` without a valid token.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum PairingMode {
    /// Legacy: any `hello` is accepted (current deployments). Pairing still
    /// works, and a presented token is still verified.
    Open,
    /// A frame must present the token issued at pairing; `hello` with
    /// `pair: true` starts the pending-approval flow.
    Required,
}

/// How long a pending entry lives after its `hello`.
pub(crate) const PENDING_TTL: Duration = Duration::from_secs(10 * 60);
/// How long an approved code stays valid (counted from approval).
pub(crate) const CODE_TTL: Duration = Duration::from_secs(10 * 60);
/// Wrong `pair` codes before the entry is dropped.
pub(crate) const MAX_PAIR_ATTEMPTS: u32 = 5;

#[derive(Debug, Clone, Serialize, Deserialize)]
struct PairedFrame {
    token_hash: String,
    approved_at_ms: i64,
    app_version: String,
    width: u32,
    height: u32,
}

#[derive(Debug, Default, Serialize, Deserialize)]
struct Store {
    frames: BTreeMap<String, PairedFrame>,
}

#[derive(Debug, Clone)]
pub(crate) struct PendingInfo {
    pub frame_id: String,
    pub app_version: String,
    pub width: u32,
    pub height: u32,
    pub created_at_ms: i64,
    pub expires_in_s: u64,
    pub approved: bool,
    pub attempts_left: u32,
}

#[derive(Debug, Clone)]
pub(crate) struct PairedInfo {
    pub frame_id: String,
    pub approved_at_ms: i64,
    pub app_version: String,
    pub width: u32,
    pub height: u32,
}

struct Pending {
    app_version: String,
    width: u32,
    height: u32,
    created_at: Instant,
    created_at_ms: i64,
    /// Set when the user approved; the code is valid until `code_deadline`.
    code_hash: Option<String>,
    code_deadline: Option<Instant>,
    attempts: u32,
}

impl Pending {
    fn expired(&self, now: Instant) -> bool {
        now.duration_since(self.created_at) >= PENDING_TTL
    }

    fn code_expired(&self, now: Instant) -> bool {
        self.code_deadline.is_some_and(|deadline| now >= deadline)
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum PairCheck {
    WrongCode,
    NoPending,
    Expired,
}

/// Failure of one `pair` attempt; `attempts_left` reaches 0 on lockout.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) struct PairError {
    pub kind: PairCheck,
    pub attempts_left: u32,
}

impl PairError {
    fn new(kind: PairCheck) -> Self {
        Self {
            kind,
            attempts_left: 0,
        }
    }
}

#[derive(Clone)]
pub(crate) struct Pairing {
    mode: PairingMode,
    store: Arc<Mutex<Store>>,
    pending: Arc<Mutex<HashMap<String, Pending>>>,
    file: Option<PathBuf>,
}

impl Pairing {
    /// In-memory store, legacy open mode (tests, standalone hub).
    pub(crate) fn open_in_memory() -> Self {
        Self {
            mode: PairingMode::Open,
            store: Arc::new(Mutex::new(Store::default())),
            pending: Arc::new(Mutex::new(HashMap::new())),
            file: None,
        }
    }

    pub(crate) fn new(mode: PairingMode, file: Option<PathBuf>) -> Self {
        let store = file
            .as_deref()
            .and_then(|path| load_store(path))
            .unwrap_or_default();
        Self {
            mode,
            store: Arc::new(Mutex::new(store)),
            pending: Arc::new(Mutex::new(HashMap::new())),
            file,
        }
    }

    pub(crate) fn mode(&self) -> PairingMode {
        self.mode
    }

    pub(crate) fn requires_token(&self) -> bool {
        self.mode == PairingMode::Required
    }

    /// A `hello` carried a token: is it the one issued for this frame?
    pub(crate) fn token_valid(&self, frame_id: &str, token: &str) -> bool {
        let store = self.store.lock().expect("pairing store");
        store.frames.get(frame_id).is_some_and(|frame| {
            constant_time_eq(frame.token_hash.as_bytes(), hash(token).as_bytes())
        })
    }

    /// A frame asked to pair (`hello` with `pair: true`). Returns the seconds
    /// the pending entry lives, or `None` when the frame is already paired or
    /// pairing is not required (legacy open mode never reaches this).
    pub(crate) fn begin_pending(
        &self,
        frame_id: &str,
        app_version: &str,
        width: u32,
        height: u32,
    ) -> Option<u64> {
        let now = Instant::now();
        let now_ms = now_ms();
        let mut pending = self.pending.lock().expect("pending");
        if self
            .store
            .lock()
            .expect("pairing store")
            .frames
            .contains_key(frame_id)
        {
            return None;
        }
        pending.insert(
            frame_id.to_string(),
            Pending {
                app_version: app_version.to_string(),
                width,
                height,
                created_at: now,
                created_at_ms: now_ms,
                code_hash: None,
                code_deadline: None,
                attempts: 0,
            },
        );
        Some(PENDING_TTL.as_secs())
    }

    /// The user approved a pending frame in the admin frontend. Returns the
    /// one-time code to show, valid for [`CODE_TTL`]. `None` when there is no
    /// pending entry for the frame.
    pub(crate) fn approve(&self, frame_id: &str) -> Option<(String, u64)> {
        let now = Instant::now();
        let mut pending = self.pending.lock().expect("pending");
        let entry = pending.get_mut(frame_id)?;
        if entry.expired(now) {
            pending.remove(frame_id);
            return None;
        }
        let code = new_code();
        entry.code_hash = Some(hash(&code));
        entry.code_deadline = Some(now + CODE_TTL);
        Some((code, CODE_TTL.as_secs()))
    }

    /// The user rejected a pending frame: it goes back to unpaired.
    pub(crate) fn reject(&self, frame_id: &str) -> bool {
        self.pending
            .lock()
            .expect("pending")
            .remove(frame_id)
            .is_some()
    }

    /// A `pair` message arrived. On success returns the new per-frame token
    /// (sent to the frame exactly once) and persists its hash. On failure the
    /// error carries the attempts left before the entry is dropped.
    pub(crate) fn verify_pair(&self, frame_id: &str, code: &str) -> Result<String, PairError> {
        let now = Instant::now();
        let mut pending = self.pending.lock().expect("pending");
        let Some(entry) = pending.get_mut(frame_id) else {
            return Err(PairError::new(PairCheck::NoPending));
        };
        if entry.expired(now) || entry.code_expired(now) {
            pending.remove(frame_id);
            return Err(PairError::new(PairCheck::Expired));
        }
        let Some(code_hash) = &entry.code_hash else {
            return Err(PairError::new(PairCheck::NoPending));
        };
        entry.attempts += 1;
        if !constant_time_eq(code_hash.as_bytes(), hash(code).as_bytes()) {
            let left = MAX_PAIR_ATTEMPTS.saturating_sub(entry.attempts);
            if left == 0 {
                pending.remove(frame_id);
                return Err(PairError::new(PairCheck::Expired));
            }
            return Err(PairError {
                kind: PairCheck::WrongCode,
                attempts_left: left,
            });
        }
        let (app_version, width, height) = (entry.app_version.clone(), entry.width, entry.height);
        pending.remove(frame_id);
        drop(pending);
        let token = new_token();
        let token_hash = hash(&token);
        self.insert_paired(frame_id, &token_hash, &app_version, width, height);
        Ok(token)
    }

    /// Persist a paired frame, replacing any previous token.
    fn insert_paired(
        &self,
        frame_id: &str,
        token_hash: &str,
        app_version: &str,
        width: u32,
        height: u32,
    ) {
        let mut store = self.store.lock().expect("pairing store");
        store.frames.insert(
            frame_id.to_string(),
            PairedFrame {
                token_hash: token_hash.to_string(),
                approved_at_ms: now_ms(),
                app_version: app_version.to_string(),
                width,
                height,
            },
        );
        if let Some(path) = &self.file {
            save_store(path, &store);
        }
    }

    pub(crate) fn list_pending(&self) -> Vec<PendingInfo> {
        let now = Instant::now();
        let pending = self.pending.lock().expect("pending");
        let mut out: Vec<PendingInfo> = pending
            .iter()
            .filter(|(_, entry)| !entry.expired(now))
            .map(|(id, entry)| PendingInfo {
                frame_id: id.clone(),
                app_version: entry.app_version.clone(),
                width: entry.width,
                height: entry.height,
                created_at_ms: entry.created_at_ms,
                expires_in_s: PENDING_TTL
                    .checked_sub(now.duration_since(entry.created_at))
                    .map(|d| d.as_secs())
                    .unwrap_or(0),
                approved: entry.code_hash.is_some(),
                attempts_left: MAX_PAIR_ATTEMPTS.saturating_sub(entry.attempts),
            })
            .collect();
        out.sort_by(|a, b| a.created_at_ms.cmp(&b.created_at_ms));
        out
    }

    pub(crate) fn list_paired(&self) -> Vec<PairedInfo> {
        let store = self.store.lock().expect("pairing store");
        store
            .frames
            .iter()
            .map(|(id, frame)| PairedInfo {
                frame_id: id.clone(),
                approved_at_ms: frame.approved_at_ms,
                app_version: frame.app_version.clone(),
                width: frame.width,
                height: frame.height,
            })
            .collect()
    }

    /// Revoke a paired frame: its token stops working and it must re-pair.
    pub(crate) fn revoke(&self, frame_id: &str) -> bool {
        let mut store = self.store.lock().expect("pairing store");
        let removed = store.frames.remove(frame_id).is_some();
        if removed {
            if let Some(path) = &self.file {
                save_store(path, &store);
            }
        }
        removed
    }

    /// Issue a fresh token for an already paired frame. Returns the token to
    /// show once; the old token stops working.
    pub(crate) fn rotate(&self, frame_id: &str) -> Option<String> {
        let (app_version, width, height) = {
            let store = self.store.lock().expect("pairing store");
            store
                .frames
                .get(frame_id)
                .map(|f| (f.app_version.clone(), f.width, f.height))?
        };
        let token = new_token();
        let token_hash = hash(&token);
        self.insert_paired(frame_id, &token_hash, &app_version, width, height);
        Some(token)
    }

    /// Drop expired pending entries. Called from the hub's tick.
    pub(crate) fn sweep(&self) {
        let now = Instant::now();
        self.pending
            .lock()
            .expect("pending")
            .retain(|_, entry| !entry.expired(now) && !entry.code_expired(now));
    }
}

fn hash(value: &str) -> String {
    let mut hasher = Sha256::new();
    hasher.update(value.as_bytes());
    hex(hasher.finalize())
}

fn hex(bytes: impl AsRef<[u8]>) -> String {
    bytes.as_ref().iter().map(|b| format!("{b:02x}")).collect()
}

fn constant_time_eq(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    let mut diff = 0u8;
    for (x, y) in a.iter().zip(b.iter()) {
        diff |= x ^ y;
    }
    diff == 0
}

/// 16 random bytes as 32 hex chars (128-bit token).
fn new_token() -> String {
    hex(random_bytes::<16>())
}

/// A 6-digit pairing code.
fn new_code() -> String {
    let bytes = random_bytes::<4>();
    let value = u32::from_be_bytes([bytes[0], bytes[1], bytes[2], bytes[3]]);
    format!("{:06}", value % 1_000_000)
}

fn random_bytes<const N: usize>() -> [u8; N] {
    use std::io::Read;
    if let Ok(mut file) = std::fs::File::open("/dev/urandom") {
        let mut buf = [0u8; N];
        if file.read_exact(&mut buf).is_ok() {
            return buf;
        }
    }
    // Fallback (no /dev/urandom): time + pid + a counter, hashed. Not a source
    // of real entropy, but the hub runs on a Linux host with urandom.
    let mut seed = now_ms().to_be_bytes().to_vec();
    seed.extend_from_slice(&std::process::id().to_be_bytes());
    static COUNTER: std::sync::atomic::AtomicU64 = std::sync::atomic::AtomicU64::new(0);
    seed.extend_from_slice(
        &COUNTER
            .fetch_add(1, std::sync::atomic::Ordering::Relaxed)
            .to_be_bytes(),
    );
    let digest = Sha256::digest(&seed);
    let mut out = [0u8; N];
    out.copy_from_slice(&digest[..N]);
    out
}

fn now_ms() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis() as i64)
        .unwrap_or(0)
}

fn load_store(path: &Path) -> Option<Store> {
    let text = std::fs::read_to_string(path).ok()?;
    match serde_json::from_str(&text) {
        Ok(store) => Some(store),
        Err(err) => {
            eprintln!(
                "pairing store {}: failed to parse ({err}); starting empty",
                path.display()
            );
            None
        }
    }
}

fn save_store(path: &Path, store: &Store) {
    let text = match serde_json::to_string_pretty(store) {
        Ok(text) => text,
        Err(err) => {
            eprintln!("pairing store {}: serialize failed ({err})", path.display());
            return;
        }
    };
    let mut options = std::fs::OpenOptions::new();
    options.write(true).create(true).truncate(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.mode(0o600);
    }
    match options.open(path) {
        Ok(mut file) => {
            use std::io::Write;
            if let Err(err) = file.write_all(text.as_bytes()) {
                eprintln!("pairing store {}: write failed ({err})", path.display());
            }
        }
        Err(err) => eprintln!("pairing store {}: open failed ({err})", path.display()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn pairing() -> Pairing {
        Pairing::new(PairingMode::Required, None)
    }

    #[test]
    fn pair_flow_issues_a_token_that_then_validates() {
        let p = pairing();
        assert!(p.begin_pending("panel", "0.1.0", 1280, 800).is_some());
        let (code, ttl) = p.approve("panel").expect("approve");
        assert!(ttl > 0);
        assert_eq!(code.chars().count(), 6);
        assert!(!p.token_valid("panel", "wrong"));
        let token = p.verify_pair("panel", &code).expect("pair ok");
        assert!(p.token_valid("panel", &token));
        assert!(!p.token_valid("panel", "other"));
        assert_eq!(p.list_paired().len(), 1);
    }

    #[test]
    fn wrong_code_counts_attempts_and_expires() {
        let p = pairing();
        p.begin_pending("panel", "0.1.0", 1280, 800);
        let (code, _) = p.approve("panel").unwrap();
        let mut wrong = String::from("000000");
        if wrong == code {
            wrong = String::from("000001");
        }
        for _ in 0..MAX_PAIR_ATTEMPTS - 1 {
            assert_eq!(
                p.verify_pair("panel", &wrong).unwrap_err().kind,
                PairCheck::WrongCode
            );
        }
        assert_eq!(
            p.verify_pair("panel", &wrong).unwrap_err().kind,
            PairCheck::Expired
        );
        assert!(p.list_pending().is_empty());
        assert!(p.approve("panel").is_none());
    }

    #[test]
    fn pair_without_pending_or_approval_fails() {
        let p = pairing();
        assert_eq!(
            p.verify_pair("ghost", "123456").unwrap_err().kind,
            PairCheck::NoPending
        );
        p.begin_pending("panel", "0.1.0", 1, 1);
        assert_eq!(
            p.verify_pair("panel", "123456").unwrap_err().kind,
            PairCheck::NoPending
        );
    }

    #[test]
    fn revoke_and_rotate() {
        let p = pairing();
        p.begin_pending("panel", "0.1.0", 1280, 800);
        let (code, _) = p.approve("panel").unwrap();
        let token = p.verify_pair("panel", &code).unwrap();
        assert!(p.token_valid("panel", &token));
        let rotated = p.rotate("panel").expect("rotate");
        assert!(!p.token_valid("panel", &token));
        assert!(p.token_valid("panel", &rotated));
        assert!(p.revoke("panel"));
        assert!(!p.token_valid("panel", &rotated));
        assert!(!p.revoke("panel"));
    }

    #[test]
    fn store_round_trips_through_a_file() {
        let dir =
            std::env::temp_dir().join(format!("fernanzeiger-pairing-test-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("frames.json");
        let p = Pairing::new(PairingMode::Required, Some(path.clone()));
        p.begin_pending("panel", "0.1.0", 1280, 800);
        let (code, _) = p.approve("panel").unwrap();
        let token = p.verify_pair("panel", &code).unwrap();
        let reloaded = Pairing::new(PairingMode::Required, Some(path.clone()));
        assert!(reloaded.token_valid("panel", &token));
        std::fs::remove_dir_all(&dir).ok();
    }
}
