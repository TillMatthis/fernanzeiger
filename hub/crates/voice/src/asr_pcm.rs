//! Prepare panel capture PCM for Speech-to-Phrase.

/// Peak absolute sample and mean absolute level.
pub fn peak_mean_abs(pcm: &[u8]) -> (i16, u32) {
    let samples = pcm.len() / 2;
    if samples == 0 {
        return (0, 0);
    }
    let mut peak: u32 = 0;
    let mut sum_abs: u64 = 0;
    for i in 0..samples {
        let s = i16::from_le_bytes([pcm[i * 2], pcm[i * 2 + 1]]);
        let a = u32::from(s.unsigned_abs());
        if a > peak {
            peak = a;
        }
        sum_abs += u64::from(a);
    }
    let mean_abs = (sum_abs / samples as u64) as u32;
    (peak.min(u32::from(i16::MAX as u16)) as i16, mean_abs)
}

/// Drop leading/trailing near-silence so Speech-to-Phrase sees the utterance.
pub fn trim_silence(pcm: &[u8], threshold: i16) -> &[u8] {
    let samples = pcm.len() / 2;
    if samples == 0 {
        return pcm;
    }
    let thresh = threshold.unsigned_abs();
    let mut start = 0usize;
    while start < samples {
        let s = i16::from_le_bytes([pcm[start * 2], pcm[start * 2 + 1]]);
        if s.unsigned_abs() >= thresh {
            break;
        }
        start += 1;
    }
    if start >= samples {
        return &[];
    }
    let mut end = samples;
    while end > start {
        let s = i16::from_le_bytes([pcm[(end - 1) * 2], pcm[(end - 1) * 2 + 1]]);
        if s.unsigned_abs() >= thresh {
            break;
        }
        end -= 1;
    }
    &pcm[start * 2..end * 2]
}

/// Soft boost toward ~−12 dBFS when the capture is quiet but not silent.
pub fn boost_quiet(pcm: &[u8], target_peak: i16) -> Vec<u8> {
    let (peak, _) = peak_mean_abs(pcm);
    if peak < 200 || peak >= target_peak {
        return pcm.to_vec();
    }
    let gain = i32::from(target_peak) / i32::from(peak);
    if gain <= 1 {
        return pcm.to_vec();
    }
    let samples = pcm.len() / 2;
    let mut out = vec![0_u8; samples * 2];
    for i in 0..samples {
        let s = i16::from_le_bytes([pcm[i * 2], pcm[i * 2 + 1]]);
        let v = (i32::from(s) * gain).clamp(i32::from(i16::MIN), i32::from(i16::MAX)) as i16;
        out[i * 2] = v as u8;
        out[i * 2 + 1] = (v as u16 >> 8) as u8;
    }
    out
}

/// Trim then boost for Wyoming ASR. Returns owned PCM (may be empty).
pub fn prepare_for_asr(pcm: &[u8]) -> Vec<u8> {
    const TRIM_THRESH: i16 = 250;
    const TARGET_PEAK: i16 = 8_000;
    let trimmed = trim_silence(pcm, TRIM_THRESH);
    if trimmed.is_empty() {
        return Vec::new();
    }
    boost_quiet(trimmed, TARGET_PEAK)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample(v: i16) -> [u8; 2] {
        v.to_le_bytes()
    }

    #[test]
    fn trim_drops_leading_and_trailing_silence() {
        let mut pcm = Vec::new();
        for _ in 0..10 {
            pcm.extend_from_slice(&sample(0));
        }
        pcm.extend_from_slice(&sample(1000));
        pcm.extend_from_slice(&sample(-1000));
        for _ in 0..10 {
            pcm.extend_from_slice(&sample(0));
        }
        let out = trim_silence(&pcm, 250);
        assert_eq!(out.len() / 2, 2);
    }

    #[test]
    fn boost_raises_quiet_peak() {
        let pcm = sample(500).repeat(8);
        let out = boost_quiet(&pcm, 8000);
        let (peak, _) = peak_mean_abs(&out);
        assert!(peak >= 7000);
    }

    #[test]
    fn prepare_all_silence_is_empty() {
        let pcm = sample(0).repeat(100);
        assert!(prepare_for_asr(&pcm).is_empty());
    }
}
