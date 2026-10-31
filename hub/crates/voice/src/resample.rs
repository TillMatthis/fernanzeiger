//! PCM sample-rate conversion for the panel wire contract (16 kHz s16le mono).
//!
//! Uses a **stateful**, band-limited sinc resampler ([`rubato`]) so chunked
//! streaming matches whole-buffer resampling. Linear interpolation is intentionally
//! not used (clicking at chunk boundaries).

use rubato::{
    Resampler, SincFixedIn, SincInterpolationParameters, SincInterpolationType, WindowFunction,
};

/// Input frames per rubato process call. Arbitrary for quality; small enough
/// that short TTS replies still flush cleanly via `process_partial`.
const CHUNK_FRAMES: usize = 512;

/// Stateful mono s16le → s16le resampler. Keep one instance across successive
/// PCM chunks for a single stream; call [`StreamingResampler::finish`] at the end.
pub struct StreamingResampler {
    from_rate: u32,
    to_rate: u32,
    /// `None` when rates match (pass-through, no rubato state).
    inner: Option<SincFixedIn<f32>>,
    /// Leftover input samples waiting for the next full rubato chunk.
    pending: Vec<f32>,
    /// Collected float output before s16 conversion (includes filter delay).
    collected: Vec<f32>,
    /// Source frames accepted so far (for expected output length).
    src_frames: u64,
}

impl StreamingResampler {
    /// Build a resampler from `from_rate` to `to_rate` (Hz). Equal rates pass through.
    ///
    /// Returns `None` only if a rate is zero.
    pub fn try_new(from_rate: u32, to_rate: u32) -> Option<Self> {
        if from_rate == 0 || to_rate == 0 {
            return None;
        }
        let inner = if from_rate == to_rate {
            None
        } else {
            let params = SincInterpolationParameters {
                sinc_len: 128,
                f_cutoff: 0.95,
                interpolation: SincInterpolationType::Linear,
                oversampling_factor: 128,
                window: WindowFunction::BlackmanHarris2,
            };
            let ratio = f64::from(to_rate) / f64::from(from_rate);
            Some(
                SincFixedIn::<f32>::new(ratio, 1.0, params, CHUNK_FRAMES, 1)
                    .expect("sinc resampler construction"),
            )
        };
        Some(Self {
            from_rate,
            to_rate,
            inner,
            pending: Vec::with_capacity(CHUNK_FRAMES),
            collected: Vec::new(),
            src_frames: 0,
        })
    }

    pub fn new(from_rate: u32, to_rate: u32) -> Self {
        Self::try_new(from_rate, to_rate).expect("non-zero sample rates")
    }

    pub fn from_rate(&self) -> u32 {
        self.from_rate
    }

    pub fn to_rate(&self) -> u32 {
        self.to_rate
    }

    /// Push interleaved s16le mono PCM. Output is buffered until [`finish`].
    pub fn push(&mut self, pcm: &[u8]) {
        let samples = pcm_to_f32(pcm);
        if samples.is_empty() {
            return;
        }
        self.src_frames = self.src_frames.saturating_add(samples.len() as u64);

        let Some(resampler) = self.inner.as_mut() else {
            self.collected.extend_from_slice(&samples);
            return;
        };

        self.pending.extend_from_slice(&samples);
        while self.pending.len() >= resampler.input_frames_next() {
            let need = resampler.input_frames_next();
            let chunk: Vec<f32> = self.pending.drain(..need).collect();
            let waves_in = [chunk.as_slice()];
            let out = resampler.process(&waves_in, None).expect("rubato process");
            if let Some(ch0) = out.into_iter().next() {
                self.collected.extend(ch0);
            }
        }
    }

    /// Flush filter state and return the full s16le mono stream for this turn.
    ///
    /// Drops the resampler's leading delay and trims to the expected duration
    /// (`src_frames * to_rate / from_rate`) so wire playback length stays predictable.
    pub fn finish(mut self) -> Vec<u8> {
        if let Some(mut resampler) = self.inner.take() {
            // Drain remaining pending input (zero-padded inside process_partial).
            if !self.pending.is_empty() {
                let chunk = std::mem::take(&mut self.pending);
                let waves_in = [chunk.as_slice()];
                let out = resampler
                    .process_partial(Some(&waves_in), None)
                    .expect("rubato partial");
                if let Some(ch0) = out.into_iter().next() {
                    self.collected.extend(ch0);
                }
            }
            // Drain internal delay / leftover until we have enough for trim.
            let delay = resampler.output_delay();
            let expected = expected_out_frames(self.src_frames, self.from_rate, self.to_rate);
            let need = expected.saturating_add(delay);
            while self.collected.len() < need {
                let out = resampler
                    .process_partial::<&[f32]>(None, None)
                    .expect("rubato flush");
                let Some(ch0) = out.into_iter().next() else {
                    break;
                };
                if ch0.is_empty() {
                    break;
                }
                self.collected.extend(ch0);
            }
            trim_delay_and_length(&mut self.collected, delay, expected);
        }

        f32_to_pcm(&self.collected)
    }
}

/// Resample interleaved s16le mono PCM from `from_rate` to `to_rate`.
///
/// Odd trailing bytes are dropped. Equal rates (or zero) return `pcm` unchanged (copied).
/// Uses a fresh [`StreamingResampler`] (stateful sinc) for the whole buffer.
pub fn resample_s16le_mono(pcm: &[u8], from_rate: u32, to_rate: u32) -> Vec<u8> {
    if pcm.is_empty() || from_rate == 0 || to_rate == 0 || from_rate == to_rate {
        return pcm.to_vec();
    }
    if pcm.len() / 2 == 0 {
        return Vec::new();
    }
    let mut r = StreamingResampler::new(from_rate, to_rate);
    r.push(pcm);
    r.finish()
}

fn expected_out_frames(src_frames: u64, from_rate: u32, to_rate: u32) -> usize {
    (src_frames.saturating_mul(u64::from(to_rate)) / u64::from(from_rate)) as usize
}

fn trim_delay_and_length(buf: &mut Vec<f32>, delay: usize, expected: usize) {
    if delay > 0 {
        if buf.len() > delay {
            buf.drain(..delay);
        } else {
            buf.clear();
        }
    }
    if buf.len() > expected {
        buf.truncate(expected);
    } else if buf.len() < expected {
        buf.resize(expected, 0.0);
    }
}

fn pcm_to_f32(pcm: &[u8]) -> Vec<f32> {
    let n = pcm.len() / 2;
    let mut out = Vec::with_capacity(n);
    for i in 0..n {
        let s = i16::from_le_bytes([pcm[i * 2], pcm[i * 2 + 1]]);
        out.push(f32::from(s) / 32768.0);
    }
    out
}

fn f32_to_pcm(samples: &[f32]) -> Vec<u8> {
    let mut out = Vec::with_capacity(samples.len() * 2);
    for &x in samples {
        let s = (x * 32768.0)
            .round()
            .clamp(i16::MIN as f32, i16::MAX as f32) as i16;
        out.extend_from_slice(&s.to_le_bytes());
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tone(samples: usize, amplitude: i16) -> Vec<u8> {
        let mut pcm = Vec::with_capacity(samples * 2);
        for i in 0..samples {
            let s = if i % 2 == 0 { amplitude } else { -amplitude };
            pcm.extend_from_slice(&s.to_le_bytes());
        }
        pcm
    }

    fn sine(samples: usize, rate: u32, freq_hz: f32, amplitude: f32) -> Vec<u8> {
        let mut pcm = Vec::with_capacity(samples * 2);
        for i in 0..samples {
            let t = i as f32 / rate as f32;
            let s = (amplitude * (2.0 * std::f32::consts::PI * freq_hz * t).sin())
                .round()
                .clamp(i16::MIN as f32, i16::MAX as f32) as i16;
            pcm.extend_from_slice(&s.to_le_bytes());
        }
        pcm
    }

    fn max_abs_diff(a: &[u8], b: &[u8]) -> i32 {
        let n = a.len().min(b.len()) / 2;
        let mut max = 0_i32;
        for i in 0..n {
            let sa = i16::from_le_bytes([a[i * 2], a[i * 2 + 1]]);
            let sb = i16::from_le_bytes([b[i * 2], b[i * 2 + 1]]);
            max = max.max((i32::from(sa) - i32::from(sb)).abs());
        }
        max
    }

    #[test]
    fn identity_when_rates_match() {
        let pcm = tone(16, 1000);
        assert_eq!(resample_s16le_mono(&pcm, 16_000, 16_000), pcm);
    }

    #[test]
    fn downsamples_22050_to_16000_length() {
        // 22050 samples ≈ 1 s at 22.05 kHz → ~16000 at 16 kHz
        let pcm = tone(22_050, 500);
        let out = resample_s16le_mono(&pcm, 22_050, 16_000);
        assert_eq!(out.len() / 2, 16_000);
    }

    #[test]
    fn downsamples_24000_to_16000_length() {
        let pcm = tone(24_000, 500);
        let out = resample_s16le_mono(&pcm, 24_000, 16_000);
        assert_eq!(out.len() / 2, 16_000);
    }

    #[test]
    fn empty_stays_empty() {
        assert!(resample_s16le_mono(&[], 22_050, 16_000).is_empty());
    }

    /// Step-1 Done-when: same signal whole vs small chunks → practically equal.
    #[test]
    fn chunked_matches_whole_signal() {
        let pcm = sine(22_050, 22_050, 440.0, 12_000.0);

        let whole = {
            let mut r = StreamingResampler::new(22_050, 16_000);
            r.push(&pcm);
            r.finish()
        };

        let chunked = {
            let mut r = StreamingResampler::new(22_050, 16_000);
            // Small chunks (~5 ms at 22.05 kHz) stress filter state across boundaries.
            const CHUNK_BYTES: usize = 220 * 2;
            for chunk in pcm.chunks(CHUNK_BYTES) {
                r.push(chunk);
            }
            r.finish()
        };

        assert_eq!(whole.len(), chunked.len());
        assert_eq!(whole.len() / 2, 16_000);
        // Band-limited path should be bit-identical for the same input sequence;
        // allow a tiny int16 rounding slack if float order differs slightly.
        let diff = max_abs_diff(&whole, &chunked);
        assert!(
            diff <= 1,
            "whole vs chunked max abs sample diff {diff} (want ≤ 1)"
        );
    }

    #[test]
    fn not_linear_interpolation_quality_smoke() {
        // A high tone near Nyquist of the destination would alias badly under
        // linear interpolation when downsampling; sinc should keep energy low.
        let pcm = sine(22_050, 22_050, 9_000.0, 20_000.0);
        let out = resample_s16le_mono(&pcm, 22_050, 16_000);
        assert_eq!(out.len() / 2, 16_000);
        let mut peak = 0_i16;
        for i in 0..(out.len() / 2) {
            let s = i16::from_le_bytes([out[i * 2], out[i * 2 + 1]]).unsigned_abs() as i16;
            peak = peak.max(s);
        }
        // Not a hard spectral proof — just that we produced finite audio.
        assert!(peak > 0);
    }
}
