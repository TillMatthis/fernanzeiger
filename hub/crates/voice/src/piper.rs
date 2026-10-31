//! Piper TTS adapter over Wyoming TCP.
//!
//! Plan Step 4: `TtsEngine` backed by the existing Piper container
//! (`FERNANZEIGER_WYOMING_TTS`, typically `de_DE-thorsten-medium` at 22.05 kHz).

use crate::tts::{TtsEngine, TtsError, TtsRequest, TtsResult};
use crate::wyoming;

/// Piper (or any Wyoming `synthesize` TTS) reached over TCP.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PiperTts {
    host: String,
    port: u16,
}

impl PiperTts {
    pub fn new(host: impl Into<String>, port: u16) -> Self {
        Self {
            host: host.into(),
            port,
        }
    }

    pub fn host(&self) -> &str {
        &self.host
    }

    pub fn port(&self) -> u16 {
        self.port
    }
}

impl TtsEngine for PiperTts {
    fn name(&self) -> &'static str {
        "piper-wyoming"
    }

    fn synthesize(
        &self,
        request: TtsRequest<'_>,
    ) -> impl std::future::Future<Output = Result<TtsResult, TtsError>> + Send {
        let host = self.host.clone();
        let port = self.port;
        let text = request.text.to_string();
        async move {
            let (pcm_s16le, sample_rate) = wyoming::synthesize(&host, port, &text).await?;
            Ok(TtsResult {
                pcm_s16le,
                sample_rate,
            })
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use tokio::io::{AsyncBufReadExt, AsyncWriteExt, BufReader};
    use tokio::net::TcpListener;

    async fn serve_piper(listener: TcpListener, rate: u32, pcm: Vec<u8>) {
        let (mut socket, _) = listener.accept().await.unwrap();
        {
            let mut reader = BufReader::new(&mut socket);
            let mut line = String::new();
            reader.read_line(&mut line).await.unwrap();
            assert!(line.contains("synthesize"));
            assert!(line.contains("Hallo"));
        }
        let start = format!(
            "{{\"type\":\"audio-start\",\"data\":{{\"rate\":{rate},\"width\":2,\"channels\":1}}}}\n"
        );
        socket.write_all(start.as_bytes()).await.unwrap();
        let chunk = format!(
            "{{\"type\":\"audio-chunk\",\"data\":{{\"rate\":{rate},\"width\":2,\"channels\":1}},\"payload_length\":{}}}\n",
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
    async fn piper_adapter_speaks_over_wyoming() {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        tokio::spawn(serve_piper(listener, 22_050, vec![9, 8, 7, 6]));
        let tts = PiperTts::new(addr.ip().to_string(), addr.port());
        assert_eq!(tts.name(), "piper-wyoming");
        let result = tts
            .synthesize(TtsRequest { text: "Hallo" })
            .await
            .unwrap();
        assert_eq!(result.sample_rate, 22_050);
        assert_eq!(result.pcm_s16le, vec![9, 8, 7, 6]);
    }
}
