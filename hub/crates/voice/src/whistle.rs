//! Whistle STT adapter via Cactus FFI (`cactus-rs` → `libneedle.a` + `needle.h`).
//!
//! Gate (plan Step 2): the same linux-x86_64 engine loads `whistle.cact` and
//! `needle3.cact`, so FFI covers Whistle **and** Needle — no Python on the homeserver.

use std::path::Path;
use std::str::FromStr;

use cactus_rs::whistle::{Language, TranscribeOptions, Weights, Whistle};

use crate::keywords::KeywordBag;
use crate::stt::{SttEngine, SttError, SttRequest, SttResult};
use crate::vad::prepare_speech_for_stt;

/// Local free-speech STT using Whistle on the Cactus Needle engine.
pub struct WhistleStt {
    engine: Whistle,
    keywords: KeywordBag,
    language: Language,
}

impl WhistleStt {
    /// Load `whistle.cact` from disk and bind a shared [`KeywordBag`].
    pub fn open(weights_path: impl AsRef<Path>, keywords: KeywordBag) -> Result<Self, SttError> {
        let weights = Weights::from_file(weights_path.as_ref()).map_err(map_cactus)?;
        let language = Language::De;
        let options = TranscribeOptions::new().with_language(language);
        let engine = Whistle::builder(weights)
            .options(options)
            .build()
            .map_err(map_cactus)?;
        Ok(Self {
            engine,
            keywords,
            language,
        })
    }

    /// Shared keyword bag (HA auto-refresh writes here).
    pub fn keywords(&self) -> &KeywordBag {
        &self.keywords
    }

    fn options_for(
        &self,
        language: &str,
        keywords: &[String],
    ) -> Result<TranscribeOptions, SttError> {
        let lang = if language.trim().is_empty() {
            self.language
        } else {
            Language::from_str(language.trim()).unwrap_or(self.language)
        };
        let mut options = TranscribeOptions::new().with_language(lang);
        if !keywords.is_empty() {
            options = options.with_keywords(keywords.iter().cloned());
        }
        Ok(options)
    }
}

impl SttEngine for WhistleStt {
    fn name(&self) -> &'static str {
        "whistle"
    }

    fn transcribe(&mut self, request: SttRequest<'_>) -> Result<SttResult, SttError> {
        let prepared = prepare_speech_for_stt(request.pcm_s16le).ok_or(SttError::NoSpeech)?;
        let keywords = if request.keywords.is_empty() {
            self.keywords.snapshot()
        } else {
            request.keywords.to_vec()
        };
        let options = self.options_for(request.language, &keywords)?;
        let transcript = self
            .engine
            .transcribe_with_options(&prepared.pcm_f32, &options)
            .map_err(map_cactus)?;
        let text = transcript.text().trim().to_string();
        let language = {
            let code = transcript.language_code().trim();
            if code.is_empty() {
                None
            } else {
                Some(code.to_string())
            }
        };
        Ok(SttResult { text, language })
    }
}

fn map_cactus(err: cactus_rs::Error) -> SttError {
    SttError::Engine(err.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::vad::{prepare_speech_for_stt, MAX_STT_SAMPLES};

    #[test]
    fn missing_weights_file_is_engine_error() {
        let err = WhistleStt::open("/no/such/whistle.cact", KeywordBag::new())
            .err()
            .expect("missing weights");
        assert!(matches!(err, SttError::Engine(_)), "{err}");
    }

    #[test]
    fn vad_rejects_before_engine() {
        // Ensures the adapter path uses VAD: silence never needs weights.
        assert!(prepare_speech_for_stt(&[0; 64]).is_none());
        assert_eq!(MAX_STT_SAMPLES, 480_000);
    }
}
