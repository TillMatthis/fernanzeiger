//! Minimal Wyoming TCP client (JSONL header + optional binary payload).
//!
//! Enough for Speech-to-Phrase (`transcribe` → `transcript`) and Piper
//! (`synthesize` → `audio-start` / `audio-chunk` / `audio-stop`).

use std::io;
use std::time::Duration;

use serde_json::{json, Value};
use tokio::io::{AsyncBufReadExt, AsyncReadExt, AsyncWriteExt, BufReader};
use tokio::net::TcpStream;
use tokio::time::timeout;

const IO_TIMEOUT: Duration = Duration::from_secs(30);

/// Failure talking to a Wyoming engine.
#[derive(Debug)]
pub enum WyomingError {
    Connect(io::Error),
    Io(io::Error),
    TimedOut,
    Protocol(String),
}

impl std::fmt::Display for WyomingError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::Connect(err) => write!(f, "wyoming connect: {err}"),
            Self::Io(err) => write!(f, "wyoming io: {err}"),
            Self::TimedOut => write!(f, "wyoming timed out"),
            Self::Protocol(text) => write!(f, "wyoming protocol: {text}"),
        }
    }
}

impl std::error::Error for WyomingError {}

struct Event {
    type_name: String,
    data: Value,
    payload: Vec<u8>,
}

type Conn = BufReader<TcpStream>;

/// Send PCM to ASR and return the transcript text.
pub async fn transcribe(
    host: &str,
    port: u16,
    pcm: &[u8],
    rate: u32,
    language: &str,
) -> Result<String, WyomingError> {
    let mut conn = connect(host, port).await?;
    write_event(
        &mut conn,
        "transcribe",
        json!({ "language": language }),
        &[],
    )
    .await?;
    write_event(
        &mut conn,
        "audio-start",
        json!({ "rate": rate, "width": 2, "channels": 1 }),
        &[],
    )
    .await?;
    const CHUNK: usize = 4096;
    for piece in pcm.chunks(CHUNK) {
        write_event(
            &mut conn,
            "audio-chunk",
            json!({ "rate": rate, "width": 2, "channels": 1 }),
            piece,
        )
        .await?;
    }
    write_event(&mut conn, "audio-stop", json!({}), &[]).await?;

    loop {
        let event = read_event(&mut conn).await?;
        if event.type_name == "transcript" {
            let text = event
                .data
                .get("text")
                .and_then(Value::as_str)
                .unwrap_or("")
                .trim()
                .to_string();
            return Ok(text);
        }
    }
}

/// Ask TTS for PCM. Returns concatenated samples and the engine sample rate.
pub async fn synthesize(host: &str, port: u16, text: &str) -> Result<(Vec<u8>, u32), WyomingError> {
    let mut conn = connect(host, port).await?;
    write_event(&mut conn, "synthesize", json!({ "text": text }), &[]).await?;
    let mut pcm = Vec::new();
    let mut rate = 22050_u32;
    loop {
        let event = read_event(&mut conn).await?;
        match event.type_name.as_str() {
            "audio-start" => {
                if let Some(r) = event.data.get("rate").and_then(Value::as_u64) {
                    rate = r as u32;
                }
            }
            "audio-chunk" => {
                if let Some(r) = event.data.get("rate").and_then(Value::as_u64) {
                    rate = r as u32;
                }
                pcm.extend_from_slice(&event.payload);
            }
            "audio-stop" => return Ok((pcm, rate)),
            _ => {}
        }
    }
}

async fn connect(host: &str, port: u16) -> Result<Conn, WyomingError> {
    let stream = timeout(IO_TIMEOUT, TcpStream::connect((host, port)))
        .await
        .map_err(|_| WyomingError::TimedOut)?
        .map_err(WyomingError::Connect)?;
    Ok(BufReader::new(stream))
}

async fn write_event(
    conn: &mut Conn,
    type_name: &str,
    data: Value,
    payload: &[u8],
) -> Result<(), WyomingError> {
    let mut header = json!({ "type": type_name, "data": data });
    if !payload.is_empty() {
        header["payload_length"] = json!(payload.len());
    }
    let mut line = header.to_string();
    line.push('\n');
    timeout(IO_TIMEOUT, async {
        let stream = conn.get_mut();
        stream.write_all(line.as_bytes()).await?;
        if !payload.is_empty() {
            stream.write_all(payload).await?;
        }
        stream.flush().await
    })
    .await
    .map_err(|_| WyomingError::TimedOut)?
    .map_err(WyomingError::Io)
}

async fn read_event(conn: &mut Conn) -> Result<Event, WyomingError> {
    let mut line = String::new();
    let n = timeout(IO_TIMEOUT, conn.read_line(&mut line))
        .await
        .map_err(|_| WyomingError::TimedOut)?
        .map_err(WyomingError::Io)?;
    if n == 0 {
        return Err(WyomingError::Protocol("engine closed".into()));
    }
    let header: Value = serde_json::from_str(line.trim_end())
        .map_err(|err| WyomingError::Protocol(format!("bad header json: {err}")))?;
    let type_name = header
        .get("type")
        .and_then(Value::as_str)
        .ok_or_else(|| WyomingError::Protocol("missing type".into()))?
        .to_string();
    let mut data = header.get("data").cloned().unwrap_or_else(|| json!({}));
    let data_length = header
        .get("data_length")
        .and_then(Value::as_u64)
        .unwrap_or(0) as usize;
    let payload_length = header
        .get("payload_length")
        .and_then(Value::as_u64)
        .unwrap_or(0) as usize;

    if data_length > 0 {
        let mut extra = vec![0_u8; data_length];
        timeout(IO_TIMEOUT, conn.read_exact(&mut extra))
            .await
            .map_err(|_| WyomingError::TimedOut)?
            .map_err(WyomingError::Io)?;
        let extra_json: Value = serde_json::from_slice(&extra)
            .map_err(|err| WyomingError::Protocol(format!("bad data json: {err}")))?;
        match (&mut data, extra_json) {
            (Value::Object(base), Value::Object(more)) => {
                for (k, v) in more {
                    base.insert(k, v);
                }
            }
            (_, other) => data = other,
        }
    }

    let mut payload = vec![0_u8; payload_length];
    if payload_length > 0 {
        timeout(IO_TIMEOUT, conn.read_exact(&mut payload))
            .await
            .map_err(|_| WyomingError::TimedOut)?
            .map_err(WyomingError::Io)?;
    }

    Ok(Event {
        type_name,
        data,
        payload,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use tokio::net::TcpListener;

    async fn serve_asr(listener: TcpListener) {
        let (mut socket, _) = listener.accept().await.unwrap();
        {
            let mut reader = BufReader::new(&mut socket);
            let mut line = String::new();
            reader.read_line(&mut line).await.unwrap();
            assert!(line.contains("transcribe"));
            line.clear();
            reader.read_line(&mut line).await.unwrap();
            assert!(line.contains("audio-start"));
            loop {
                line.clear();
                reader.read_line(&mut line).await.unwrap();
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
        let reply = "{\"type\":\"transcript\",\"data\":{\"text\":\"Licht an\"}}\n";
        socket.write_all(reply.as_bytes()).await.unwrap();
    }

    async fn serve_tts(listener: TcpListener) {
        let (mut socket, _) = listener.accept().await.unwrap();
        {
            let mut reader = BufReader::new(&mut socket);
            let mut line = String::new();
            reader.read_line(&mut line).await.unwrap();
            assert!(line.contains("synthesize"));
        }
        let pcm = [0_u8, 1, 2, 3, 4, 5];
        let start =
            "{\"type\":\"audio-start\",\"data\":{\"rate\":16000,\"width\":2,\"channels\":1}}\n";
        socket.write_all(start.as_bytes()).await.unwrap();
        let chunk = format!(
            "{{\"type\":\"audio-chunk\",\"data\":{{\"rate\":16000,\"width\":2,\"channels\":1}},\"payload_length\":{}}}\n",
            pcm.len()
        );
        socket.write_all(chunk.as_bytes()).await.unwrap();
        socket.write_all(&pcm).await.unwrap();
        socket
            .write_all(b"{\"type\":\"audio-stop\",\"data\":{}}\n")
            .await
            .unwrap();
    }

    #[tokio::test]
    async fn transcribe_reads_transcript() {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        tokio::spawn(serve_asr(listener));
        let text = transcribe(&addr.ip().to_string(), addr.port(), &[0; 64], 16000, "de")
            .await
            .unwrap();
        assert_eq!(text, "Licht an");
    }

    #[tokio::test]
    async fn synthesize_concatenates_pcm() {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        tokio::spawn(serve_tts(listener));
        let (pcm, rate) = synthesize(&addr.ip().to_string(), addr.port(), "Hallo")
            .await
            .unwrap();
        assert_eq!(rate, 16000);
        assert_eq!(pcm, vec![0, 1, 2, 3, 4, 5]);
    }
}
