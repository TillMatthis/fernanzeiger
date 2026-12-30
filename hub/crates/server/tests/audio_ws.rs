//! Live `/audio` socket against mock Wyoming engines (no Home Assistant).

#![forbid(unsafe_code)]

use std::net::SocketAddr;
use std::time::Duration;

use fernanzeiger_server::{serve_with, AppState, HubVoiceConfig};
use fernanzeiger_voice::NO_MATCH_DE;
use futures_util::{SinkExt, StreamExt};
use serde_json::{json, Value};
use tokio::io::{AsyncBufReadExt, AsyncReadExt, AsyncWriteExt, BufReader};
use tokio::net::TcpListener;
use tokio::time::timeout;
use tokio_tungstenite::tungstenite::Message;
use tokio_tungstenite::{connect_async, MaybeTlsStream, WebSocketStream};

const WAIT: Duration = Duration::from_secs(5);

type AudioSocket = WebSocketStream<MaybeTlsStream<tokio::net::TcpStream>>;

async fn fake_asr(listener: TcpListener, text: &'static str) {
    loop {
        let Ok((mut socket, _)) = listener.accept().await else {
            break;
        };
        {
            let mut reader = BufReader::new(&mut socket);
            loop {
                let mut line = String::new();
                if reader.read_line(&mut line).await.unwrap_or(0) == 0 {
                    break;
                }
                let header: Value = serde_json::from_str(line.trim_end()).unwrap();
                let payload_length = header
                    .get("payload_length")
                    .and_then(Value::as_u64)
                    .unwrap_or(0) as usize;
                if payload_length > 0 {
                    let mut buf = vec![0; payload_length];
                    reader.read_exact(&mut buf).await.unwrap();
                }
                if header.get("type").and_then(Value::as_str) == Some("audio-stop") {
                    break;
                }
            }
        }
        let reply = format!(
            "{{\"type\":\"transcript\",\"data\":{{\"text\":{}}}}}\n",
            Value::String(text.to_string())
        );
        let _ = socket.write_all(reply.as_bytes()).await;
    }
}

async fn fake_tts(listener: TcpListener) {
    fake_tts_at_rate(listener, 16_000, b"TTS-BYTES".to_vec()).await;
}

async fn fake_tts_at_rate(listener: TcpListener, rate: u32, pcm: Vec<u8>) {
    loop {
        let Ok((mut socket, _)) = listener.accept().await else {
            break;
        };
        {
            let mut reader = BufReader::new(&mut socket);
            let mut line = String::new();
            let _ = reader.read_line(&mut line).await;
        }
        let start = format!(
            "{{\"type\":\"audio-start\",\"data\":{{\"rate\":{rate},\"width\":2,\"channels\":1}}}}\n"
        );
        let _ = socket.write_all(start.as_bytes()).await;
        let chunk = format!(
            "{{\"type\":\"audio-chunk\",\"data\":{{\"rate\":{rate},\"width\":2,\"channels\":1}},\"payload_length\":{}}}\n",
            pcm.len()
        );
        let _ = socket.write_all(chunk.as_bytes()).await;
        let _ = socket.write_all(&pcm).await;
        let _ = socket
            .write_all(b"{\"type\":\"audio-stop\",\"data\":{}}\n")
            .await;
    }
}

async fn spawn_voice_hub(asr_port: u16, tts_port: u16) -> SocketAddr {
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let mut state = AppState::standalone();
    state.enable_voice(HubVoiceConfig {
        asr_host: "127.0.0.1".into(),
        asr_port,
        tts_host: "127.0.0.1".into(),
        tts_port,
        audio_token: "secret".into(),
        language: "de".into(),
        whistle_weights: None,
        needle_weights: None,
        stt_backend: fernanzeiger_voice::SttBackend::Parakeet,
        tinyasr_model: None,
        tinyasr_vad: None,
        tinyasr_threads: 1,
        stt_correction: true,
        chat: None,
        quiet: fernanzeiger_voice::QuietHours::default(),
        chat_followup: fernanzeiger_voice::DEFAULT_CHAT_FOLLOWUP,
    });
    tokio::spawn(async move {
        serve_with(listener, state).await.unwrap();
    });
    addr
}

async fn connect_audio(addr: SocketAddr, token: &str, frame_id: &str) -> AudioSocket {
    let url = format!("ws://{addr}/audio?token={token}&frame_id={frame_id}");
    let (socket, _) = connect_async(url).await.unwrap();
    socket
}

async fn next_text(socket: &mut AudioSocket) -> Value {
    loop {
        let message = timeout(WAIT, socket.next())
            .await
            .expect("timed out")
            .expect("closed")
            .expect("socket error");
        match message {
            Message::Text(text) => return serde_json::from_str(&text).unwrap(),
            Message::Ping(_) | Message::Pong(_) => {}
            other => panic!("expected text, got {other:?}"),
        }
    }
}

async fn next_binary(socket: &mut AudioSocket) -> Vec<u8> {
    loop {
        let message = timeout(WAIT, socket.next())
            .await
            .expect("timed out")
            .expect("closed")
            .expect("socket error");
        match message {
            Message::Binary(bytes) => return bytes,
            Message::Ping(_) | Message::Pong(_) => {}
            other => panic!("expected binary, got {other:?}"),
        }
    }
}

#[tokio::test]
async fn audio_rejects_bad_token() {
    let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let asr_port = asr.local_addr().unwrap().port();
    let tts_port = tts.local_addr().unwrap().port();
    tokio::spawn(fake_asr(asr, ""));
    tokio::spawn(fake_tts(tts));
    let addr = spawn_voice_hub(asr_port, tts_port).await;

    let err = connect_async(format!("ws://{addr}/audio?token=wrong&frame_id=panel")).await;
    assert!(err.is_err());
}

#[tokio::test]
async fn near_silence_skips_no_match_tts() {
    let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let asr_port = asr.local_addr().unwrap().port();
    let tts_port = tts.local_addr().unwrap().port();
    tokio::spawn(fake_asr(asr, ""));
    tokio::spawn(fake_tts(tts));
    let addr = spawn_voice_hub(asr_port, tts_port).await;

    let mut socket = connect_audio(addr, "secret", "panel-kitchen").await;
    socket
        .send(Message::Text(
            json!({"t":"start","cause":"tap"}).to_string(),
        ))
        .await
        .unwrap();
    let mode = next_text(&mut socket).await;
    assert_eq!(mode["t"], "mode");
    assert_eq!(mode["mode"], "house");

    // Peak/mean below speech floor → SilentSkip, no Piper call.
    socket.send(Message::Binary(vec![0_u8; 64])).await.unwrap();
    socket
        .send(Message::Text(json!({"t":"end_of_speech"}).to_string()))
        .await
        .unwrap();

    let start = next_text(&mut socket).await;
    assert_eq!(start["t"], "playback_start");
    assert_eq!(start["text"], "");
    assert_eq!(start["transcript"], "");
    assert_eq!(start["rate"], 16000);

    let done = next_text(&mut socket).await;
    assert_eq!(done["t"], "playback_done");

    socket
        .send(Message::Text(json!({"t":"playback_done"}).to_string()))
        .await
        .unwrap();
    tokio::time::sleep(Duration::from_millis(50)).await;
    socket.close(None).await.unwrap();
}

#[tokio::test]
async fn loud_empty_transcript_still_plays_no_match() {
    let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let asr_port = asr.local_addr().unwrap().port();
    let tts_port = tts.local_addr().unwrap().port();
    tokio::spawn(fake_asr(asr, ""));
    tokio::spawn(fake_tts(tts));
    let addr = spawn_voice_hub(asr_port, tts_port).await;

    let mut socket = connect_audio(addr, "secret", "panel-kitchen").await;
    socket
        .send(Message::Text(
            json!({"t":"start","cause":"tap"}).to_string(),
        ))
        .await
        .unwrap();
    assert_eq!(next_text(&mut socket).await["t"], "mode");

    // Speech-level energy but ASR returns ""; still speak NO_MATCH_DE.
    let mut loud = Vec::new();
    for _ in 0..2_000 {
        loud.extend_from_slice(&2_000_i16.to_le_bytes());
    }
    socket.send(Message::Binary(loud)).await.unwrap();
    socket
        .send(Message::Text(json!({"t":"end_of_speech"}).to_string()))
        .await
        .unwrap();

    let start = next_text(&mut socket).await;
    assert_eq!(start["t"], "playback_start");
    assert_eq!(start["text"], NO_MATCH_DE);
    assert_eq!(start["rate"], 16000);

    let pcm = next_binary(&mut socket).await;
    assert_eq!(pcm, b"TTS-BYTES");

    let done = next_text(&mut socket).await;
    assert_eq!(done["t"], "playback_done");

    socket
        .send(Message::Text(json!({"t":"playback_done"}).to_string()))
        .await
        .unwrap();
    tokio::time::sleep(Duration::from_millis(50)).await;
    socket.close(None).await.unwrap();
}

#[tokio::test]
async fn piper_22050_is_resampled_to_16khz_on_the_wire() {
    let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let asr_port = asr.local_addr().unwrap().port();
    let tts_port = tts.local_addr().unwrap().port();
    // One second of silence at Piper's native rate.
    tokio::spawn(fake_asr(asr, "ignored"));
    tokio::spawn(fake_tts_at_rate(tts, 22_050, vec![0_u8; 22_050 * 2]));
    let addr = spawn_voice_hub(asr_port, tts_port).await;

    let mut socket = connect_audio(addr, "secret", "panel-kitchen").await;
    socket
        .send(Message::Text(
            json!({"t":"start","cause":"tap"}).to_string(),
        ))
        .await
        .unwrap();
    assert_eq!(next_text(&mut socket).await["t"], "mode");

    // Loud clip so we reach TTS (near-silence would SilentSkip before Piper).
    let mut loud = Vec::new();
    for _ in 0..2_000 {
        loud.extend_from_slice(&2_000_i16.to_le_bytes());
    }
    socket.send(Message::Binary(loud)).await.unwrap();
    socket
        .send(Message::Text(json!({"t":"end_of_speech"}).to_string()))
        .await
        .unwrap();

    let start = next_text(&mut socket).await;
    assert_eq!(start["t"], "playback_start");
    assert_eq!(start["rate"], 16000);

    let mut pcm = Vec::new();
    loop {
        let message = timeout(WAIT, socket.next())
            .await
            .expect("timed out")
            .expect("closed")
            .expect("socket error");
        match message {
            Message::Binary(bytes) => pcm.extend_from_slice(&bytes),
            Message::Text(text) => {
                let value: Value = serde_json::from_str(&text).unwrap();
                assert_eq!(value["t"], "playback_done");
                break;
            }
            Message::Ping(_) | Message::Pong(_) => {}
            other => panic!("unexpected {other:?}"),
        }
    }
    assert_eq!(pcm.len() / 2, 16_000);

    socket
        .send(Message::Text(json!({"t":"playback_done"}).to_string()))
        .await
        .unwrap();
}

#[tokio::test]
async fn hub_keeps_socket_open_until_playback_ack() {
    let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let asr_port = asr.local_addr().unwrap().port();
    let tts_port = tts.local_addr().unwrap().port();
    tokio::spawn(fake_asr(asr, ""));
    tokio::spawn(fake_tts(tts));
    let addr = spawn_voice_hub(asr_port, tts_port).await;

    let mut socket = connect_audio(addr, "secret", "panel-kitchen").await;
    socket
        .send(Message::Text(
            json!({"t":"start","cause":"tap"}).to_string(),
        ))
        .await
        .unwrap();
    assert_eq!(next_text(&mut socket).await["t"], "mode");
    let mut loud = Vec::new();
    for _ in 0..2_000 {
        loud.extend_from_slice(&2_000_i16.to_le_bytes());
    }
    socket.send(Message::Binary(loud)).await.unwrap();
    socket
        .send(Message::Text(json!({"t":"end_of_speech"}).to_string()))
        .await
        .unwrap();

    assert_eq!(next_text(&mut socket).await["t"], "playback_start");
    let _ = next_binary(&mut socket).await;
    assert_eq!(next_text(&mut socket).await["t"], "playback_done");

    // Hub must not FIN while waiting for ACK — socket stays readable/open.
    tokio::time::sleep(Duration::from_millis(300)).await;
    let still_open = timeout(Duration::from_millis(50), socket.next()).await;
    assert!(
        matches!(still_open, Err(_)),
        "expected idle open socket (timeout), got {still_open:?}"
    );

    socket
        .send(Message::Text(json!({"t":"playback_done"}).to_string()))
        .await
        .unwrap();
    tokio::time::sleep(Duration::from_millis(50)).await;
    socket.close(None).await.unwrap();
}

#[tokio::test]
async fn audio_absent_without_voice_config() {
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    tokio::spawn(async move {
        serve_with(listener, AppState::standalone()).await.unwrap();
    });
    let err = connect_async(format!("ws://{addr}/audio?token=x&frame_id=panel")).await;
    assert!(err.is_err());
}
