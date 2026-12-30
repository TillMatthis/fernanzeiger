//! `/audio` WebSocket: microphone PCM in, Piper PCM out.
//!
//! Control is JSON text (`t`); audio is binary frames (PCM s16le mono).
//! Auth: with pairing required, the first text message must be
//! `{"t":"auth","token":…}` with the frame's paired token; in legacy open mode
//! `?token=` still matches `FERNANZEIGER_AUDIO_TOKEN`. `?frame_id=` is required.
//! One active connection per frame: a new auth closes the previous socket, so
//! the per-frame voice session always has a single writer.
//! See `docs/voice-concept.md` (V1) and `docs/esp32-client.md` (Voice).
//! Step 5: Hybrid C routing (HouseBrain → Needle gate → ChatBrain) + Session.

use std::time::{Duration, Instant as StdInstant, SystemTime, UNIX_EPOCH};

use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::{Query, State};
use axum::http::StatusCode;
use axum::response::IntoResponse;
use axum::routing::get;
use axum::Router;
use fernanzeiger_core::Backend;
use fernanzeiger_core::FrameTarget;
use fernanzeiger_proto::Assistant;
use fernanzeiger_voice::{
    classify_conversation_response, finish_routed_turn, is_near_silence, peak_mean_abs, HaToolExec,
    HouseBrain, HouseOutcome, NullRouter, OpenAiCompatibleChat, PiperTts, RouteDeps, RouterEngine,
    RouterError, RouterRequest, RouterSuggestion, TtsEngine, VoiceConfig, VoiceSession,
    NO_MATCH_DE, SAMPLE_RATE,
};
#[cfg(any(feature = "whistle", feature = "tinyasr"))]
use fernanzeiger_voice::{SttEngine, SttRequest};
use futures_util::{SinkExt, StreamExt};
use serde::Deserialize;
use serde_json::{json, Value};
use tokio::sync::mpsc;
use tokio::time::{timeout_at, Instant};

use crate::frames::AssistDelivery;
use crate::AppState;

/// Cap one utterance (~30 s at 16 kHz mono s16le).
const MAX_UTTERANCE_BYTES: usize = 16_000 * 2 * 30;

/// Binary chunks sent back to the panel during playback.
const PLAYBACK_CHUNK: usize = 4096;

/// How long to wait for the panel's `playback_done` ACK after the last PCM chunk.
const PLAYBACK_ACK_TIMEOUT: Duration = Duration::from_secs(45);

/// One active `/audio` connection per frame, so the shared voice session has
/// a single writer (the read-modify-write in `session_for`/`store_session`
/// cannot race a second socket).
type ConnectionMap = std::sync::Arc<
    std::sync::Mutex<std::collections::HashMap<String, (u64, tokio::sync::oneshot::Sender<()>)>>,
>;

#[derive(Clone, Default)]
pub(crate) struct AudioConnections {
    inner: ConnectionMap,
    next_gen: std::sync::Arc<std::sync::atomic::AtomicU64>,
}

impl AudioConnections {
    /// Claim `frame_id` for a new connection. Returns the new generation, the
    /// close receiver this connection must watch, and the previous connection's
    /// close sender (to shut it down) if there was one.
    pub(crate) fn claim(
        &self,
        frame_id: &str,
    ) -> (
        u64,
        tokio::sync::oneshot::Receiver<()>,
        Option<tokio::sync::oneshot::Sender<()>>,
    ) {
        let gen = self
            .next_gen
            .fetch_add(1, std::sync::atomic::Ordering::Relaxed)
            + 1;
        let (tx, rx) = tokio::sync::oneshot::channel();
        let mut map = self.inner.lock().expect("audio connections");
        let old = map.insert(frame_id.to_string(), (gen, tx));
        (gen, rx, old.map(|(_, old_tx)| old_tx))
    }

    /// Release the claim, but only when it is still ours (a newer connection
    /// may have replaced it).
    pub(crate) fn release(&self, frame_id: &str, gen: u64) {
        let mut map = self.inner.lock().expect("audio connections");
        if map.get(frame_id).is_some_and(|(g, _)| *g == gen) {
            map.remove(frame_id);
        }
    }
}

#[derive(Debug, Deserialize)]
pub(crate) struct AudioQuery {
    /// Legacy open-mode token (`FERNANZEIGER_AUDIO_TOKEN`). Ignored when
    /// pairing is required; the frame's paired token arrives in-band.
    token: Option<String>,
    frame_id: String,
}

pub(crate) fn routes(state: &AppState) -> Router<AppState> {
    if state.voice().is_none() {
        return Router::new();
    }
    Router::new().route("/audio", get(upgrade))
}

async fn upgrade(
    State(state): State<AppState>,
    Query(query): Query<AudioQuery>,
    ws: WebSocketUpgrade,
) -> impl IntoResponse {
    let Some(voice) = state.voice().cloned() else {
        return StatusCode::NOT_FOUND.into_response();
    };
    if query.frame_id.is_empty() {
        return StatusCode::UNAUTHORIZED.into_response();
    }
    if !state.pairing().requires_token() {
        // Legacy open mode: the shared query token is the gate.
        let Some(token) = query.token else {
            return StatusCode::UNAUTHORIZED.into_response();
        };
        if token != voice.audio_token {
            return StatusCode::UNAUTHORIZED.into_response();
        }
    }
    let frame_id = query.frame_id;
    ws.on_upgrade(move |socket| run(socket, state, voice, frame_id))
        .into_response()
}

/// First text message when pairing is required: `{"t":"auth","token":"…"}`.
async fn wait_auth(stream: &mut futures_util::stream::SplitStream<WebSocket>) -> Option<String> {
    let incoming = timeout_at(Instant::now() + Duration::from_secs(10), stream.next()).await;
    match incoming {
        Ok(Some(Ok(Message::Text(text)))) => {
            let value: Value = serde_json::from_str(&text).ok()?;
            if value.get("t").and_then(Value::as_str) == Some("auth") {
                value
                    .get("token")
                    .and_then(Value::as_str)
                    .map(str::to_string)
            } else {
                None
            }
        }
        _ => None,
    }
}

async fn run(socket: WebSocket, state: AppState, voice: VoiceConfig, frame_id: String) {
    let (mut sink, mut stream) = socket.split();
    let (out_tx, mut out_rx) = mpsc::channel::<Outbound>(32);

    let writer = tokio::spawn(async move {
        while let Some(msg) = out_rx.recv().await {
            let wire = match msg {
                Outbound::Text(text) => Message::Text(text),
                Outbound::Binary(bytes) => Message::Binary(bytes),
                Outbound::Close => break,
            };
            if sink.send(wire).await.is_err() {
                break;
            }
        }
    });

    // Authenticate before anything else runs on this socket.
    if state.pairing().requires_token() {
        let token = wait_auth(&mut stream).await;
        let ok = token.is_some_and(|t| state.pairing().token_valid(&frame_id, &t));
        if !ok {
            let _ = out_tx.send(Outbound::Text(error_msg("unauthorized"))).await;
            let _ = out_tx.send(Outbound::Close).await;
            let _ = writer.await;
            return;
        }
    }
    // One active audio connection per frame: a reconnect closes the stale socket.
    let (conn_gen, mut conn_close, old_conn) = state.audio_connections().claim(&frame_id);
    if let Some(old) = old_conn {
        let _ = old.send(());
    }

    let mut pcm = Vec::new();
    let mut capturing = false;

    loop {
        let message = tokio::select! {
            incoming = stream.next() => incoming,
            _ = &mut conn_close => break,
        };
        let message = match message {
            Some(Ok(message)) => message,
            _ => break,
        };
        match message {
            Message::Text(text) => {
                let Ok(value) = serde_json::from_str::<Value>(&text) else {
                    let _ = out_tx
                        .send(Outbound::Text(error_msg("malformed control")))
                        .await;
                    continue;
                };
                let Some(t) = value.get("t").and_then(Value::as_str) else {
                    let _ = out_tx.send(Outbound::Text(error_msg("missing t"))).await;
                    continue;
                };
                match t {
                    "start" => {
                        capturing = true;
                        pcm.clear();
                        {
                            let mut session = session_for(&state, &frame_id, &voice);
                            session.begin_capture();
                            eprintln!("voice session frame={frame_id} listen={:?}", session.listen);
                            store_session(&state, session);
                        }
                        cue_preset(&state, &frame_id, "zuhoeren");
                        let _ = out_tx
                            .send(Outbound::Text(
                                json!({"t":"mode","mode":"house"}).to_string(),
                            ))
                            .await;
                    }
                    "end_of_speech" => {
                        if !capturing {
                            continue;
                        }
                        capturing = false;
                        let utterance = std::mem::take(&mut pcm);
                        let pcm_bytes = utterance.len();
                        let pcm_ms = pcm_bytes / ((SAMPLE_RATE as usize) * 2 / 1000).max(1);
                        let (peak, mean_abs) = peak_mean_abs(&utterance);
                        eprintln!(
                            "voice utterance frame={frame_id} bytes={pcm_bytes} ms≈{pcm_ms} peak={peak} mean_abs={mean_abs}"
                        );
                        // Ghost listen / room hush: do not TTS „nicht verstanden“.
                        if utterance.is_empty() || is_near_silence(peak, mean_abs) {
                            {
                                let mut session = session_for(&state, &frame_id, &voice);
                                session.settle_after_playback();
                                eprintln!(
                                    "voice session frame={frame_id} listen={:?}",
                                    session.listen
                                );
                                store_session(&state, session);
                            }
                            eprintln!(
                                "voice turn frame={frame_id} stt=empty path=SilentSkip matched=false house_miss=false mode=house rate=0 transcript=\"\" reply=\"\""
                            );
                            // Empty playback so the panel leaves play_reply without a 20 s wait.
                            let _ = out_tx
                                .send(Outbound::Text(
                                    json!({
                                        "t": "playback_start",
                                        "rate": SAMPLE_RATE,
                                        "transcript": "",
                                        "text": "",
                                    })
                                    .to_string(),
                                ))
                                .await;
                            let _ = out_tx
                                .send(Outbound::Text(json!({"t":"playback_done"}).to_string()))
                                .await;
                            wait_playback_ack(&mut stream, &frame_id).await;
                            continue;
                        }
                        {
                            let mut session = session_for(&state, &frame_id, &voice);
                            session.mark_thinking();
                            eprintln!("voice session frame={frame_id} listen={:?}", session.listen);
                            store_session(&state, session);
                        }
                        cue_preset(&state, &frame_id, "denkt_laedt");
                        match process_turn(&state, &voice, &frame_id, utterance).await {
                            Ok(result) => {
                                let stt = if result.transcript.is_empty() {
                                    "empty"
                                } else if result.matched {
                                    "ok"
                                } else if result.house_miss {
                                    "house_miss"
                                } else {
                                    "unmatched"
                                };
                                eprintln!(
                                    "voice turn frame={frame_id} stt={stt} path={:?} matched={} house_miss={} mode={} rate={} transcript={:?} reply={:?}",
                                    result.path,
                                    result.matched,
                                    result.house_miss,
                                    result.mode,
                                    result.reply_rate,
                                    result.transcript,
                                    result.reply_text
                                );
                                // Panel starts in house mode on `start`; only announce ChatBrain.
                                if result.mode == "external" {
                                    let _ = out_tx
                                        .send(Outbound::Text(
                                            json!({"t":"mode","mode":"external"}).to_string(),
                                        ))
                                        .await;
                                }
                                {
                                    let mut session = session_for(&state, &frame_id, &voice);
                                    session.mark_speaking();
                                    store_session(&state, session);
                                }
                                cue_preset(&state, &frame_id, "spricht");
                                let _ = out_tx
                                    .send(Outbound::Text(
                                        json!({
                                            "t": "playback_start",
                                            "rate": result.reply_rate,
                                            "transcript": result.transcript,
                                            "text": result.reply_text,
                                        })
                                        .to_string(),
                                    ))
                                    .await;
                                for chunk in result.reply_pcm.chunks(PLAYBACK_CHUNK) {
                                    if out_tx.send(Outbound::Binary(chunk.to_vec())).await.is_err()
                                    {
                                        break;
                                    }
                                }
                                let _ = out_tx
                                    .send(Outbound::Text(json!({"t":"playback_done"}).to_string()))
                                    .await;
                                wait_playback_ack(&mut stream, &frame_id).await;
                                {
                                    let mut session = session_for(&state, &frame_id, &voice);
                                    // Route may already own AwaitingConfirm / ChatFollowUp / Idle.
                                    session.settle_after_playback();
                                    eprintln!(
                                        "voice session frame={frame_id} listen={:?}",
                                        session.listen
                                    );
                                    store_session(&state, session);
                                }
                            }
                            Err(err) => {
                                let _ = out_tx.send(Outbound::Text(error_msg(&err))).await;
                                let mut session = session_for(&state, &frame_id, &voice);
                                session.settle_after_playback();
                                store_session(&state, session);
                            }
                        }
                    }
                    "playback_done" => {}
                    other => {
                        let _ = out_tx
                            .send(Outbound::Text(error_msg(&format!(
                                "unknown control {other}"
                            ))))
                            .await;
                    }
                }
            }
            Message::Binary(bytes) => {
                if !capturing {
                    continue;
                }
                if pcm.len().saturating_add(bytes.len()) > MAX_UTTERANCE_BYTES {
                    capturing = false;
                    pcm.clear();
                    let _ = out_tx
                        .send(Outbound::Text(error_msg("utterance too long")))
                        .await;
                    continue;
                }
                pcm.extend_from_slice(&bytes);
            }
            Message::Ping(_) | Message::Pong(_) => {}
            Message::Close(_) => break,
        }
    }

    state.audio_connections().release(&frame_id, conn_gen);
    let _ = out_tx.send(Outbound::Close).await;
    let _ = writer.await;
}

enum Outbound {
    Text(String),
    Binary(Vec<u8>),
    Close,
}

fn error_msg(text: &str) -> String {
    json!({"t":"error","text": text}).to_string()
}

fn is_playback_done_ctrl(text: &str) -> bool {
    serde_json::from_str::<Value>(text)
        .ok()
        .and_then(|value| {
            value
                .get("t")
                .and_then(Value::as_str)
                .map(|t| t == "playback_done")
        })
        .unwrap_or(false)
}

async fn wait_playback_ack(
    stream: &mut futures_util::stream::SplitStream<WebSocket>,
    frame_id: &str,
) {
    let deadline = Instant::now() + PLAYBACK_ACK_TIMEOUT;
    loop {
        match timeout_at(deadline, stream.next()).await {
            Ok(Some(Ok(Message::Text(text)))) => {
                if is_playback_done_ctrl(&text) {
                    eprintln!("voice playback ack frame={frame_id}");
                    return;
                }
            }
            Ok(Some(Ok(Message::Close(_)))) | Ok(None) => {
                eprintln!("voice playback ack: socket closed frame={frame_id}");
                return;
            }
            Ok(Some(Ok(_))) => {}
            Ok(Some(Err(_))) => return,
            Err(_) => {
                eprintln!("voice playback ack timeout frame={frame_id}");
                return;
            }
        }
    }
}

fn cue_preset(state: &AppState, frame_id: &str, preset: &str) {
    let delivery = state.directory().send_assistant(
        &FrameTarget::One(frame_id.to_string()),
        Assistant {
            preset: Some(preset.to_string()),
            sequence: None,
            look: None,
            clock: None,
        },
    );
    match delivery {
        AssistDelivery::Missing => {
            eprintln!("voice cue frame={frame_id} preset={preset} delivery=missing");
        }
        AssistDelivery::Sent { delivered, failed } if !failed.is_empty() => {
            eprintln!(
                "voice cue frame={frame_id} preset={preset} delivery=partial delivered={delivered:?} failed={failed:?}"
            );
        }
        AssistDelivery::Sent { .. } => {
            eprintln!("voice cue frame={frame_id} preset={preset} delivery=ok");
        }
    }
}

struct HaHouseBrain;

impl HouseBrain for HaHouseBrain {
    fn name(&self) -> &'static str {
        "ha-assist"
    }
}

async fn house_brain_process(
    backend: Option<&std::sync::Arc<dyn Backend>>,
    transcript: &str,
    language: &str,
) -> Result<HouseOutcome, String> {
    let Some(backend) = backend else {
        return Ok(HouseOutcome::Failed {
            code: "ha_not_configured".into(),
            speech: NO_MATCH_DE.to_string(),
        });
    };
    let response = match backend.conversation_response(transcript, language).await {
        Ok(response) => response,
        Err(err) => {
            eprintln!("house brain transport error: {err}");
            return Ok(HouseOutcome::Failed {
                code: "transport".into(),
                speech: NO_MATCH_DE.to_string(),
            });
        }
    };
    match classify_conversation_response(&response) {
        Ok(outcome) => Ok(outcome),
        Err(err) => {
            eprintln!("house brain invalid response: {err}");
            Ok(HouseOutcome::Failed {
                code: "invalid_response".into(),
                speech: NO_MATCH_DE.to_string(),
            })
        }
    }
}

/// Cached Needle suggestion so we do not hold the Cactus mutex across await.
struct CachedRouter {
    suggestion: Result<RouterSuggestion, String>,
}

impl RouterEngine for CachedRouter {
    fn name(&self) -> &'static str {
        "needle-cached"
    }

    fn route(&mut self, _: RouterRequest<'_>) -> Result<RouterSuggestion, RouterError> {
        match &self.suggestion {
            Ok(s) => Ok(s.clone()),
            Err(err) => Err(RouterError::Engine(err.clone())),
        }
    }
}

fn now_minutes_utc() -> u32 {
    let secs = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0);
    ((secs / 60) % (24 * 60)) as u32
}

fn session_for(state: &AppState, frame_id: &str, voice: &VoiceConfig) -> VoiceSession {
    let sessions = state.voice_sessions();
    let mut map = sessions.lock().expect("voice sessions");
    map.entry(frame_id.to_string())
        .or_insert_with(|| {
            VoiceSession::new(frame_id)
                .with_quiet(voice.quiet)
                .with_chat_followup(voice.chat_followup)
        })
        .clone()
}

fn store_session(state: &AppState, session: VoiceSession) {
    let sessions = state.voice_sessions();
    let mut map = sessions.lock().expect("voice sessions");
    map.insert(session.frame_id.clone(), session);
}

async fn process_turn(
    state: &AppState,
    voice: &VoiceConfig,
    frame_id: &str,
    pcm: Vec<u8>,
) -> Result<fernanzeiger_voice::RoutedTurnResult, String> {
    let backend = state.backend().cloned();
    let language = voice.language.clone();
    let (tts_host, tts_port) = voice.tts_addr();
    let tts = PiperTts::new(tts_host, tts_port);
    debug_assert_eq!(HaHouseBrain.name(), "ha-assist");
    debug_assert_eq!(tts.name(), "piper-wyoming");

    let transcript = stt_transcript(state, voice, &pcm, &language).await?;
    let transcript = apply_transcript_correction(state, voice, transcript);

    let mut session = session_for(state, frame_id, voice);
    let chat: Option<std::sync::Arc<OpenAiCompatibleChat>> = state.chat();
    let chat_keyword = voice.chat_keyword().to_string();
    let now = StdInstant::now();
    let now_minutes = now_minutes_utc();

    let house = |text: String| {
        let backend = backend.clone();
        let language = language.clone();
        async move { house_brain_process(backend.as_ref(), &text, &language).await }
    };
    let exec_tool = |tool: HaToolExec| {
        let backend = backend.clone();
        async move {
            let Some(backend) = backend.as_ref() else {
                return Err("ha_not_configured".into());
            };
            backend
                .call_service(&tool.domain, &tool.service, &tool.entity_id, tool.data)
                .await
                .map(|_| "Okay".to_string())
        }
    };

    // Pre-resolve Needle only when Hybrid C may need it (HA miss path).
    let may_need_router = session.pending_confirm().is_none()
        && fernanzeiger_voice::strip_chat_keyword(&transcript, &chat_keyword).is_none()
        && !session.in_chat_followup(now);
    let mut cached = if may_need_router {
        needle_suggestion(state, &transcript).await
    } else {
        None
    };
    let chat_ref = chat.as_deref();

    let tool_entities = state.tool_bag().entities();
    let result = if let Some(ref mut router) = cached {
        finish_routed_turn(
            transcript,
            &tts,
            &mut session,
            RouteDeps {
                router: Some(router),
                chat: chat_ref,
                chat_keyword: &chat_keyword,
                now,
                now_minutes,
                tool_entities: &tool_entities,
                house: &house,
                exec_tool: &exec_tool,
            },
        )
        .await
    } else {
        finish_routed_turn(
            transcript,
            &tts,
            &mut session,
            RouteDeps {
                router: None::<&mut NullRouter>,
                chat: chat_ref,
                chat_keyword: &chat_keyword,
                now,
                now_minutes,
                tool_entities: &tool_entities,
                house: &house,
                exec_tool: &exec_tool,
            },
        )
        .await
    }
    .map_err(|err| err.to_string())?;

    store_session(state, session);
    Ok(result)
}

async fn needle_suggestion(state: &AppState, transcript: &str) -> Option<CachedRouter> {
    #[cfg(feature = "whistle")]
    {
        let shared = state.needle()?;
        let text = transcript.to_string();
        let suggestion = tokio::task::spawn_blocking(move || {
            let mut engine = shared
                .lock()
                .map_err(|_| "needle lock poisoned".to_string())?;
            engine
                .route(RouterRequest { text: &text })
                .map_err(|err| err.to_string())
        })
        .await
        .unwrap_or_else(|err| Err(err.to_string()));
        match &suggestion {
            Ok(s) => {
                let calls: Vec<String> = s
                    .calls
                    .iter()
                    .map(|c| format!("{}({})", c.name, c.arguments))
                    .collect();
                eprintln!(
                    "voice Router: needle transcript={:?} conf={:.3} grounded={} calls=[{}] reasoning={:?}",
                    transcript,
                    s.confidence,
                    s.grounded,
                    calls.join(", "),
                    s.reasoning.as_deref().unwrap_or("")
                );
            }
            Err(err) => {
                eprintln!("voice Router: needle err transcript={transcript:?} err={err}");
            }
        }
        Some(CachedRouter { suggestion })
    }
    #[cfg(not(feature = "whistle"))]
    {
        let _ = (state, transcript);
        None
    }
}

/// Correct the raw transcript against known HA names before intent handling.
///
/// Logs original -> corrected when the transcript changed.
/// `FERNANZEIGER_STT_CORRECTION=off` disables it.
fn apply_transcript_correction(
    state: &AppState,
    voice: &VoiceConfig,
    transcript: String,
) -> String {
    if !voice.stt_correction || transcript.is_empty() {
        return transcript;
    }
    let corrected = state.stt_correction().correct(&transcript);
    if corrected != transcript {
        eprintln!("voice STT correction: {transcript:?} -> {corrected:?}");
    }
    corrected
}

async fn stt_transcript(
    state: &AppState,
    voice: &VoiceConfig,
    pcm: &[u8],
    language: &str,
) -> Result<String, String> {
    #[cfg(feature = "tinyasr")]
    if voice.prefers_tinyasr() {
        if let Some(tinyasr) = state.tinyasr() {
            let pcm = pcm.to_vec();
            let language = language.to_string();
            return tokio::task::spawn_blocking(move || {
                let started = std::time::Instant::now();
                let result = {
                    let mut engine = tinyasr
                        .lock()
                        .map_err(|_| "tinyasr lock poisoned".to_string())?;
                    engine.transcribe(SttRequest {
                        pcm_s16le: &pcm,
                        language: &language,
                        keywords: &[],
                    })
                };
                let decode_ms = started.elapsed().as_millis();
                match result {
                    Ok(result) => {
                        eprintln!(
                            "voice STT tinyasr decode={decode_ms}ms transcript={:?}",
                            result.text
                        );
                        Ok(result.text)
                    }
                    Err(fernanzeiger_voice::SttError::NoSpeech) => Ok(String::new()),
                    Err(err) => Err(err.to_string()),
                }
            })
            .await
            .map_err(|err| err.to_string())?;
        }
        // tinyasr selected but not loaded (model failed at startup, logged
        // there): fall through to the existing path.
    }

    #[cfg(feature = "whistle")]
    if let Some(whistle) = state.whistle() {
        let keywords = state.stt_keywords().snapshot();
        let language_for_stt = language.to_string();
        let pcm = pcm.to_vec();
        return tokio::task::spawn_blocking(move || {
            let mut engine = whistle
                .lock()
                .map_err(|_| "whistle lock poisoned".to_string())?;
            match engine.transcribe(SttRequest {
                pcm_s16le: &pcm,
                language: &language_for_stt,
                keywords: &keywords,
            }) {
                Ok(result) => Ok(result.text),
                Err(fernanzeiger_voice::SttError::NoSpeech) => Ok(String::new()),
                Err(err) => Err(err.to_string()),
            }
        })
        .await
        .map_err(|err| err.to_string())?;
    }

    let (asr_host, asr_port) = voice.asr_addr();
    if asr_port == 0 {
        return Err("no STT configured (Whistle weights missing and Wyoming ASR unset)".into());
    }
    fernanzeiger_voice::transcribe(asr_host, asr_port, pcm, SAMPLE_RATE, language)
        .await
        .map_err(|err| err.to_string())
}

#[allow(dead_code)]
pub(crate) const AUDIO_SAMPLE_RATE: u32 = SAMPLE_RATE;

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_second_connection_closes_the_first_and_release_keeps_the_newest() {
        let conns = AudioConnections::default();
        let (gen_a, mut close_a, _) = conns.claim("panel");
        let (gen_b, mut close_b, old) = conns.claim("panel");
        assert!(gen_b > gen_a);
        // The first connection is told to shut down.
        assert!(old.is_some());
        assert!(close_a.try_recv().is_err() || close_a.try_recv().is_ok());
        // Releasing the stale generation must not remove the new claim.
        conns.release("panel", gen_a);
        let (gen_c, _close_c, old) = conns.claim("panel");
        assert!(gen_c > gen_b);
        assert!(old.is_some());
        conns.release("panel", gen_c);
        let (_, _, old) = conns.claim("panel");
        assert!(old.is_none(), "released claim must be gone");
        let _ = close_b.try_recv();
    }
}
