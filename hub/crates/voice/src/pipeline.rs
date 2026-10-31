//! One house-command turn: STT → HouseBrain → TTS.
//!
//! The Home Assistant call is injected so tests do not need a live HA socket.
//! Miss vs success comes from [`crate::HouseOutcome`], not speech heuristics.
//! TTS goes through [`crate::TtsEngine`] (Piper Wyoming in V1).

use std::fmt;

use crate::asr_pcm::prepare_for_asr;
use crate::house::HouseOutcome;
use crate::resample::resample_s16le_mono;
use crate::tts::{TtsEngine, TtsError, TtsRequest};
use crate::wyoming::{self, WyomingError};

/// PCM sample rate on `/audio` both ways (capture in, playback out) and into Speech-to-Phrase.
/// Piper may synthesize at another rate; [`normalize_reply_pcm`] converts before the panel sees it.
pub const SAMPLE_RATE: u32 = 16_000;

/// Spoken when STT is empty or the phrase is unknown.
pub const NO_MATCH_DE: &str = "Das habe ich nicht verstanden";

/// Failure while running a house turn (STT and/or TTS).
#[derive(Debug)]
pub enum HouseTurnError {
    Stt(WyomingError),
    Tts(TtsError),
}

impl fmt::Display for HouseTurnError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Stt(err) => write!(f, "{err}"),
            Self::Tts(err) => write!(f, "{err}"),
        }
    }
}

impl std::error::Error for HouseTurnError {
    fn source(&self) -> Option<&(dyn std::error::Error + 'static)> {
        match self {
            Self::Stt(err) => Some(err),
            Self::Tts(err) => Some(err),
        }
    }
}

impl From<WyomingError> for HouseTurnError {
    fn from(err: WyomingError) -> Self {
        Self::Stt(err)
    }
}

impl From<TtsError> for HouseTurnError {
    fn from(err: TtsError) -> Self {
        Self::Tts(err)
    }
}

/// True when Assist (or our fallback) admits it did not understand.
///
/// Prefer [`HouseOutcome::is_miss`] when the HA response object is available.
pub fn is_no_match_reply(text: &str) -> bool {
    let lower = text.trim().to_lowercase();
    lower.contains("nicht verstanden") || lower.contains("not understand")
}

/// Inputs for one utterance after `end_of_speech` (Wyoming ASR path).
pub struct HouseTurn<'a> {
    pub pcm: &'a [u8],
    pub asr_host: &'a str,
    pub asr_port: u16,
    pub language: &'a str,
}

/// Result of a house turn, ready to stream back on `/audio`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HouseTurnResult {
    pub transcript: String,
    pub reply_text: String,
    pub reply_pcm: Vec<u8>,
    pub reply_rate: u32,
    /// True only for [`HouseOutcome::Success`].
    pub matched: bool,
    /// True for Assist miss codes (`no_intent_match` / `no_valid_targets`).
    pub house_miss: bool,
}

/// Run STT, call `conversation` with the transcript, then TTS via [`TtsEngine`].
///
/// `conversation` is the HouseBrain step: returns a classified [`HouseOutcome`].
/// An empty transcript skips HA and speaks [`NO_MATCH_DE`].
pub async fn run_house_turn<T, F, Fut>(
    turn: HouseTurn<'_>,
    tts: &T,
    conversation: F,
) -> Result<HouseTurnResult, HouseTurnError>
where
    T: TtsEngine,
    F: FnOnce(String) -> Fut,
    Fut: std::future::Future<Output = Result<HouseOutcome, String>>,
{
    let asr_pcm = prepare_for_asr(turn.pcm);
    let transcript = if asr_pcm.is_empty() {
        String::new()
    } else {
        wyoming::transcribe(
            turn.asr_host,
            turn.asr_port,
            &asr_pcm,
            SAMPLE_RATE,
            turn.language,
        )
        .await?
    };
    finish_house_turn(transcript, tts, conversation).await
}

/// Finish a house turn after STT (Whistle or Wyoming) already produced `transcript`.
pub async fn finish_house_turn<T, F, Fut>(
    transcript: String,
    tts: &T,
    conversation: F,
) -> Result<HouseTurnResult, HouseTurnError>
where
    T: TtsEngine,
    F: FnOnce(String) -> Fut,
    Fut: std::future::Future<Output = Result<HouseOutcome, String>>,
{
    if transcript.is_empty() {
        let spoken = tts
            .synthesize(TtsRequest { text: NO_MATCH_DE })
            .await?;
        let (reply_pcm, reply_rate) = normalize_reply_pcm(spoken.pcm_s16le, spoken.sample_rate);
        return Ok(HouseTurnResult {
            transcript,
            reply_text: NO_MATCH_DE.to_string(),
            reply_pcm,
            reply_rate,
            matched: false,
            house_miss: false,
        });
    }

    let outcome = match conversation(transcript.clone()).await {
        Ok(outcome) => outcome,
        // Caller transport errors are not Assist misses (Needle must not see them).
        Err(_) => HouseOutcome::Failed {
            code: "conversation".into(),
            speech: NO_MATCH_DE.to_string(),
        },
    };
    let reply_text = {
        let speech = outcome.speech().trim();
        if speech.is_empty() {
            NO_MATCH_DE.to_string()
        } else {
            speech.to_string()
        }
    };
    let matched = outcome.is_success();
    let house_miss = outcome.is_miss();
    let spoken = tts
        .synthesize(TtsRequest {
            text: &reply_text,
        })
        .await?;
    let (reply_pcm, reply_rate) = normalize_reply_pcm(spoken.pcm_s16le, spoken.sample_rate);
    Ok(HouseTurnResult {
        transcript,
        reply_text,
        reply_pcm,
        reply_rate,
        matched,
        house_miss,
    })
}

/// Panel wire contract: always [`SAMPLE_RATE`] s16le mono out.
pub(crate) fn normalize_reply_pcm(pcm: Vec<u8>, rate: u32) -> (Vec<u8>, u32) {
    if rate == SAMPLE_RATE || rate == 0 {
        return (pcm, SAMPLE_RATE);
    }
    (resample_s16le_mono(&pcm, rate, SAMPLE_RATE), SAMPLE_RATE)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::piper::PiperTts;
    use tokio::io::{AsyncBufReadExt, AsyncReadExt, AsyncWriteExt, BufReader};
    use tokio::net::TcpListener;

    async fn fake_asr(listener: TcpListener, text: &str) {
        let text = text.to_string();
        let (mut socket, _) = listener.accept().await.unwrap();
        {
            let mut reader = BufReader::new(&mut socket);
            loop {
                let mut line = String::new();
                reader.read_line(&mut line).await.unwrap();
                let header: serde_json::Value = serde_json::from_str(line.trim_end()).unwrap();
                let payload_length = header
                    .get("payload_length")
                    .and_then(serde_json::Value::as_u64)
                    .unwrap_or(0) as usize;
                if payload_length > 0 {
                    let mut buf = vec![0; payload_length];
                    reader.read_exact(&mut buf).await.unwrap();
                }
                if header.get("type").and_then(serde_json::Value::as_str) == Some("audio-stop") {
                    break;
                }
            }
        }
        let reply = format!(
            "{{\"type\":\"transcript\",\"data\":{{\"text\":{}}}}}\n",
            serde_json::Value::String(text)
        );
        socket.write_all(reply.as_bytes()).await.unwrap();
    }

    async fn fake_tts(listener: TcpListener) {
        fake_tts_pcm(listener, 16_000, b"REPLY".to_vec()).await;
    }

    async fn fake_tts_pcm(listener: TcpListener, rate: u32, pcm: Vec<u8>) {
        let (mut socket, _) = listener.accept().await.unwrap();
        {
            let mut reader = BufReader::new(&mut socket);
            let mut line = String::new();
            reader.read_line(&mut line).await.unwrap();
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

    fn loud_pcm(samples: usize) -> Vec<u8> {
        let mut pcm = Vec::with_capacity(samples * 2);
        for _ in 0..samples {
            pcm.extend_from_slice(&1_000_i16.to_le_bytes());
        }
        pcm
    }

    fn piper_for(addr: std::net::SocketAddr) -> PiperTts {
        PiperTts::new(addr.ip().to_string(), addr.port())
    }

    #[tokio::test]
    async fn empty_transcript_skips_conversation() {
        let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let asr_addr = asr.local_addr().unwrap();
        let tts_addr = tts.local_addr().unwrap();
        tokio::spawn(fake_asr(asr, ""));
        tokio::spawn(fake_tts(tts));
        let piper = piper_for(tts_addr);

        // Silence is trimmed → no ASR call → empty transcript.
        let result = run_house_turn(
            HouseTurn {
                pcm: &[0; 32],
                asr_host: "127.0.0.1",
                asr_port: asr_addr.port(),
                language: "de",
            },
            &piper,
            |_text| async { panic!("conversation must not run on empty transcript") },
        )
        .await
        .unwrap();

        assert!(!result.matched);
        assert!(!result.house_miss);
        assert_eq!(result.reply_text, NO_MATCH_DE);
        assert_eq!(result.reply_pcm, b"REPLY");
        assert_eq!(result.reply_rate, SAMPLE_RATE);
    }

    #[tokio::test]
    async fn matched_phrase_uses_ha_reply() {
        let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let asr_addr = asr.local_addr().unwrap();
        let tts_addr = tts.local_addr().unwrap();
        tokio::spawn(fake_asr(asr, "Licht Küche aus"));
        tokio::spawn(fake_tts(tts));
        let piper = piper_for(tts_addr);
        let pcm = loud_pcm(64);

        let result = run_house_turn(
            HouseTurn {
                pcm: &pcm,
                asr_host: "127.0.0.1",
                asr_port: asr_addr.port(),
                language: "de",
            },
            &piper,
            |text| async move {
                assert_eq!(text, "Licht Küche aus");
                Ok(HouseOutcome::Success {
                    speech: "Okay".into(),
                })
            },
        )
        .await
        .unwrap();

        assert!(result.matched);
        assert!(!result.house_miss);
        assert_eq!(result.transcript, "Licht Küche aus");
        assert_eq!(result.reply_text, "Okay");
        assert_eq!(result.reply_rate, SAMPLE_RATE);
    }

    #[test]
    fn normalize_downsamples_to_wire_rate() {
        let pcm = vec![0_u8; 22050 * 2];
        let (out, rate) = normalize_reply_pcm(pcm, 22_050);
        assert_eq!(rate, SAMPLE_RATE);
        assert_eq!(out.len() / 2, 16_000);
    }

    #[test]
    fn ha_entschuldigung_counts_as_no_match() {
        assert!(is_no_match_reply(
            "Entschuldigung, das habe ich nicht verstanden"
        ));
        assert!(is_no_match_reply(NO_MATCH_DE));
        assert!(!is_no_match_reply("Okay, Licht ist aus"));
    }

    #[tokio::test]
    async fn ha_no_intent_match_sets_house_miss() {
        let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let asr_addr = asr.local_addr().unwrap();
        let tts_addr = tts.local_addr().unwrap();
        tokio::spawn(fake_asr(asr, "lichter ausschalten"));
        tokio::spawn(fake_tts(tts));
        let piper = piper_for(tts_addr);
        let pcm = loud_pcm(64);

        let result = run_house_turn(
            HouseTurn {
                pcm: &pcm,
                asr_host: "127.0.0.1",
                asr_port: asr_addr.port(),
                language: "de",
            },
            &piper,
            |_text| async {
                Ok(HouseOutcome::Miss {
                    code: crate::HouseMissCode::NoIntentMatch,
                    speech: "Entschuldigung, das habe ich nicht verstanden".into(),
                })
            },
        )
        .await
        .unwrap();

        assert!(!result.matched);
        assert!(result.house_miss);
        assert_eq!(result.transcript, "lichter ausschalten");
        assert!(is_no_match_reply(&result.reply_text));
    }

    #[tokio::test]
    async fn ha_no_valid_targets_sets_house_miss() {
        let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let asr_addr = asr.local_addr().unwrap();
        let tts_addr = tts.local_addr().unwrap();
        tokio::spawn(fake_asr(asr, "Licht Wintergarten an"));
        tokio::spawn(fake_tts(tts));
        let piper = piper_for(tts_addr);
        let pcm = loud_pcm(64);

        let result = run_house_turn(
            HouseTurn {
                pcm: &pcm,
                asr_host: "127.0.0.1",
                asr_port: asr_addr.port(),
                language: "de",
            },
            &piper,
            |_text| async {
                Ok(HouseOutcome::Miss {
                    code: crate::HouseMissCode::NoValidTargets,
                    speech: "Kein Gerät gefunden".into(),
                })
            },
        )
        .await
        .unwrap();

        assert!(!result.matched);
        assert!(result.house_miss);
        assert_eq!(result.reply_text, "Kein Gerät gefunden");
    }

    #[tokio::test]
    async fn piper_22050_reply_is_normalized_on_the_wire() {
        let asr = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let asr_addr = asr.local_addr().unwrap();
        let tts_addr = tts.local_addr().unwrap();
        tokio::spawn(fake_asr(asr, "Licht aus"));
        tokio::spawn(fake_tts_pcm(tts, 22_050, vec![0_u8; 22_050 * 2]));
        let piper = piper_for(tts_addr);
        let pcm = loud_pcm(64);

        let result = run_house_turn(
            HouseTurn {
                pcm: &pcm,
                asr_host: "127.0.0.1",
                asr_port: asr_addr.port(),
                language: "de",
            },
            &piper,
            |_text| async {
                Ok(HouseOutcome::Success {
                    speech: "Okay".into(),
                })
            },
        )
        .await
        .unwrap();

        assert_eq!(result.reply_rate, SAMPLE_RATE);
        assert_eq!(result.reply_pcm.len() / 2, 16_000);
    }

    #[tokio::test]
    async fn finish_house_turn_uses_tts_port() {
        let tts = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let tts_addr = tts.local_addr().unwrap();
        tokio::spawn(fake_tts(tts));
        let piper = piper_for(tts_addr);

        let result = finish_house_turn(
            "Licht an".into(),
            &piper,
            |_text| async {
                Ok(HouseOutcome::Success {
                    speech: "Erledigt".into(),
                })
            },
        )
        .await
        .unwrap();

        assert!(result.matched);
        assert_eq!(result.reply_text, "Erledigt");
        assert_eq!(result.reply_pcm, b"REPLY");
        assert_eq!(piper.name(), "piper-wyoming");
    }
}
