//! `/audio` WebSocket: microphone PCM in, Piper PCM out.
//!
//! Control is JSON text (`t`); audio is binary frames (PCM s16le mono).
//! Auth is `?token=` matching `FERNANZEIGER_AUDIO_TOKEN` plus `?frame_id=`.
//! See `docs/voice-concept.md` (V1) and `docs/esp32-client.md` (Voice).

use std::time::Duration;

use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::{Query, State};
use axum::http::StatusCode;
use axum::response::IntoResponse;
use axum::routing::get;
use axum::Router;
use fernanzeiger_core::FrameTarget;
use fernanzeiger_proto::Assistant;
use fernanzeiger_voice::{
    finish_house_turn, peak_mean_abs, run_house_turn, HouseTurn, VoiceConfig, NO_MATCH_DE,
    SAMPLE_RATE,
};
#[cfg(feature = "whistle")]
use fernanzeiger_voice::{SttEngine, SttRequest};
use futures_util::{SinkExt, StreamExt};
use serde::Deserialize;
use serde_json::{json, Value};
use tokio::sync::mpsc;
use tokio::time::{timeout_at, Instant};

use crate::AppState;

/// Cap one utterance (~30 s at 16 kHz mono s16le).
const MAX_UTTERANCE_BYTES: usize = 16_000 * 2 * 30;

/// Binary chunks sent back to the panel during playback.
const PLAYBACK_CHUNK: usize = 4096;

/// How long to wait for the panel's `playback_done` ACK after the last PCM chunk.
const PLAYBACK_ACK_TIMEOUT: Duration = Duration::from_secs(45);

#[derive(Debug, Deserialize)]
pub(crate) struct AudioQuery {
    token: String,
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
    if query.token != voice.audio_token || query.frame_id.is_empty() {
        return StatusCode::UNAUTHORIZED.into_response();
    }
    let frame_id = query.frame_id;
    ws.on_upgrade(move |socket| run(socket, state, voice, frame_id))
        .into_response()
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

    let mut pcm = Vec::new();
    let mut capturing = false;

    while let Some(Ok(message)) = stream.next().await {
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
                        cue_preset(&state, &frame_id, "denkt_laedt");
                        let utterance = std::mem::take(&mut pcm);
                        let pcm_bytes = utterance.len();
                        let pcm_ms = pcm_bytes / ((SAMPLE_RATE as usize) * 2 / 1000).max(1);
                        let (peak, mean_abs) = peak_mean_abs(&utterance);
                        eprintln!(
                            "voice utterance frame={frame_id} bytes={pcm_bytes} ms≈{pcm_ms} peak={peak} mean_abs={mean_abs}"
                        );
                        match process_turn(&state, &voice, utterance).await {
                            Ok(result) => {
                                let stt = if result.transcript.is_empty() {
                                    "empty"
                                } else if result.matched {
                                    "ok"
                                } else {
                                    "unmatched"
                                };
                                eprintln!(
                                    "voice turn frame={frame_id} stt={stt} matched={} rate={} transcript={:?} reply={:?}",
                                    result.matched,
                                    result.reply_rate,
                                    result.transcript,
                                    result.reply_text
                                );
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
                                // Keep the socket open until the panel ACKs (or times out),
                                // so the TCP FIN does not land mid-I2S drain.
                                wait_playback_ack(&mut stream, &frame_id).await;
                            }
                            Err(err) => {
                                let _ = out_tx.send(Outbound::Text(error_msg(&err))).await;
                            }
                        }
                    }
                    "playback_done" => {
                        // Late ACK outside an active wait; ignore.
                    }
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

/// Block until the panel ACKs `playback_done`, the socket closes, or [`PLAYBACK_ACK_TIMEOUT`].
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
    let _ = state.directory().send_assistant(
        &FrameTarget::One(frame_id.to_string()),
        Assistant {
            preset: Some(preset.to_string()),
            sequence: None,
            look: None,
            clock: None,
        },
    );
}

async fn process_turn(
    state: &AppState,
    voice: &VoiceConfig,
    pcm: Vec<u8>,
) -> Result<fernanzeiger_voice::HouseTurnResult, String> {
    let ha = state.ha().cloned();
    let language = voice.language.clone();
    let (tts_host, tts_port) = voice.tts_addr();
    let conversation = |transcript: String| {
        let ha = ha.clone();
        let language = language.clone();
        async move {
            let Some(ha) = ha else {
                return Ok(NO_MATCH_DE.to_string());
            };
            ha.conversation_process(&transcript, &language)
                .await
                .or_else(|_| Ok(NO_MATCH_DE.to_string()))
        }
    };

    #[cfg(feature = "whistle")]
    if let Some(whistle) = state.whistle() {
        let keywords = state.stt_keywords().snapshot();
        let language_for_stt = language.clone();
        let transcript = tokio::task::spawn_blocking(move || {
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
        .map_err(|err| err.to_string())??;
        return finish_house_turn(transcript, tts_host, tts_port, conversation)
            .await
            .map_err(|err| err.to_string());
    }

    let (asr_host, asr_port) = voice.asr_addr();
    if asr_port == 0 {
        return Err("no STT configured (Whistle weights missing and Wyoming ASR unset)".into());
    }
    run_house_turn(
        HouseTurn {
            pcm: &pcm,
            asr_host,
            asr_port,
            tts_host,
            tts_port,
            language: &language,
        },
        conversation,
    )
    .await
    .map_err(|err| err.to_string())
}

/// Expose sample rate for tests and docs.
#[allow(dead_code)]
pub(crate) const AUDIO_SAMPLE_RATE: u32 = SAMPLE_RATE;
