//! PCM sample-rate conversion for the panel wire contract (16 kHz s16le mono).

/// Resample interleaved s16le mono PCM from `from_rate` to `to_rate` with linear interpolation.
///
/// Odd trailing bytes are dropped. Equal rates (or zero) return `pcm` unchanged (copied).
pub fn resample_s16le_mono(pcm: &[u8], from_rate: u32, to_rate: u32) -> Vec<u8> {
    if pcm.is_empty() || from_rate == 0 || to_rate == 0 || from_rate == to_rate {
        return pcm.to_vec();
    }

    let src_samples = pcm.len() / 2;
    if src_samples == 0 {
        return Vec::new();
    }

    let dst_samples =
        ((src_samples as u64).saturating_mul(to_rate as u64) / from_rate as u64) as usize;
    if dst_samples == 0 {
        return Vec::new();
    }

    let mut out = vec![0_u8; dst_samples * 2];
    for i in 0..dst_samples {
        // Fixed-point position in source samples: i * from / to
        let numer = i as u64 * from_rate as u64;
        let j = (numer / to_rate as u64) as usize;
        let frac = numer % to_rate as u64;
        let j0 = j.min(src_samples - 1);
        let j1 = (j + 1).min(src_samples - 1);
        let a = i16_at(pcm, j0);
        let b = i16_at(pcm, j1);
        let sample = if j0 == j1 || frac == 0 {
            a
        } else {
            let delta = i32::from(b) - i32::from(a);
            let mixed = i32::from(a) + (delta * frac as i32) / to_rate as i32;
            mixed.clamp(i32::from(i16::MIN), i32::from(i16::MAX)) as i16
        };
        let o = i * 2;
        out[o] = sample as u8;
        out[o + 1] = (sample as u16 >> 8) as u8;
    }
    out
}

fn i16_at(pcm: &[u8], index: usize) -> i16 {
    let o = index * 2;
    i16::from_le_bytes([pcm[o], pcm[o + 1]])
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
    fn empty_stays_empty() {
        assert!(resample_s16le_mono(&[], 22_050, 16_000).is_empty());
    }
}
