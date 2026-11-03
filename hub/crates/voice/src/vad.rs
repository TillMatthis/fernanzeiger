//! Hub-side energy VAD and clip prep before Whistle STT.
//!
//! Whistle invents text on steady noise when fed raw room audio; trim silence,
//! drop non-speech, boost quiet speech, and hard-cap at 30 s (plan Step 2).

use crate::asr_pcm::{boost_quiet, peak_mean_abs, trim_silence};
use crate::pipeline::SAMPLE_RATE;

/// Longest Whistle pass: 30 s at 16 kHz mono.
pub const MAX_STT_SECONDS: u32 = 30;

/// Sample count for [`MAX_STT_SECONDS`] at [`SAMPLE_RATE`].
pub const MAX_STT_SAMPLES: usize = (SAMPLE_RATE as usize) * (MAX_STT_SECONDS as usize);

/// Peak / mean thresholds: below this after trim → treat as no speech.
pub const SPEECH_PEAK_MIN: i16 = 400;
pub const SPEECH_MEAN_MIN: u32 = 40;
const TRIM_THRESH: i16 = 250;
const TARGET_PEAK: i16 = 8_000;

/// True when a raw capture is too quiet to be speech (same floor as STT prep).
///
/// Used by `/audio` to skip TTS on ghost listens / near-silence EmptyTranscript.
pub fn is_near_silence(peak: i16, mean_abs: u32) -> bool {
    peak < SPEECH_PEAK_MIN || mean_abs < SPEECH_MEAN_MIN
}

/// Result of hub VAD + prep for a local STT engine that wants float PCM.
#[derive(Debug, Clone, PartialEq)]
pub struct PreparedSpeech {
    /// 16 kHz mono samples in `[-1, 1]`, at most [`MAX_STT_SAMPLES`].
    pub pcm_f32: Vec<f32>,
    /// Whether the clip was truncated to 30 s.
    pub truncated: bool,
}

/// Energy VAD + trim + boost + 30 s cap + s16le → f32.
///
/// Returns `None` when the clip is silence / non-speech after trim.
pub fn prepare_speech_for_stt(pcm_s16le: &[u8]) -> Option<PreparedSpeech> {
    let trimmed = trim_silence(pcm_s16le, TRIM_THRESH);
    if trimmed.is_empty() {
        return None;
    }
    let (peak, mean_abs) = peak_mean_abs(trimmed);
    if peak < SPEECH_PEAK_MIN || mean_abs < SPEECH_MEAN_MIN {
        return None;
    }
    let boosted = boost_quiet(trimmed, TARGET_PEAK);
    let (pcm_f32, truncated) = s16le_to_f32_capped(&boosted, MAX_STT_SAMPLES);
    if pcm_f32.is_empty() {
        return None;
    }
    Some(PreparedSpeech { pcm_f32, truncated })
}

/// Convert little-endian s16 mono to `f32` in `[-1, 1]`, keeping at most `max_samples`.
pub fn s16le_to_f32_capped(pcm_s16le: &[u8], max_samples: usize) -> (Vec<f32>, bool) {
    let available = pcm_s16le.len() / 2;
    let take = available.min(max_samples);
    let truncated = available > max_samples;
    let mut out = Vec::with_capacity(take);
    for i in 0..take {
        let s = i16::from_le_bytes([pcm_s16le[i * 2], pcm_s16le[i * 2 + 1]]);
        out.push(f32::from(s) / f32::from(i16::MAX));
    }
    (out, truncated)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample(v: i16) -> [u8; 2] {
        v.to_le_bytes()
    }

    #[test]
    fn silence_is_no_speech() {
        let pcm = sample(0).repeat(16_000);
        assert!(prepare_speech_for_stt(&pcm).is_none());
        assert!(is_near_silence(0, 0));
        assert!(is_near_silence(360, 18));
        assert!(!is_near_silence(SPEECH_PEAK_MIN, SPEECH_MEAN_MIN));
    }

    #[test]
    fn low_noise_is_no_speech() {
        let pcm = sample(50).repeat(8_000);
        assert!(prepare_speech_for_stt(&pcm).is_none());
    }

    #[test]
    fn loud_clip_becomes_f32() {
        let mut pcm = Vec::new();
        for _ in 0..100 {
            pcm.extend_from_slice(&sample(0));
        }
        for _ in 0..1_000 {
            pcm.extend_from_slice(&sample(2_000));
        }
        for _ in 0..100 {
            pcm.extend_from_slice(&sample(0));
        }
        let prepared = prepare_speech_for_stt(&pcm).expect("speech");
        assert!(!prepared.truncated);
        assert_eq!(prepared.pcm_f32.len(), 1_000);
        assert!(prepared.pcm_f32.iter().any(|s| s.abs() > 0.05));
    }

    #[test]
    fn caps_at_thirty_seconds() {
        let over = sample(3_000).repeat(MAX_STT_SAMPLES + 500);
        let prepared = prepare_speech_for_stt(&over).expect("speech");
        assert!(prepared.truncated);
        assert_eq!(prepared.pcm_f32.len(), MAX_STT_SAMPLES);
    }

    #[test]
    fn max_samples_matches_plan() {
        assert_eq!(MAX_STT_SAMPLES, 480_000);
        assert_eq!(MAX_STT_SECONDS, 30);
    }
}
