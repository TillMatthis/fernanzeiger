//! tinyasr STT adapter: pure-Rust offline transcription (file mode).
//!
//! Loads the recognizer (`.tzf`, uncompressed) and the Silero VAD once and
//! reuses them for every turn; the server serialises calls with a mutex and
//! runs decode in `spawn_blocking`, like the Whistle adapter. See
//! `docs/hub.md` (Voice) for the model download.

use std::path::Path;

use crate::stt::{SttEngine, SttError, SttRequest, SttResult};
use crate::vad::{s16le_to_f32_capped, MAX_STT_SAMPLES};

/// Local free-speech STT using tinyasr (`Transcription`, offline file mode).
pub struct TinyAsrStt {
    models: tinyasr::Models,
    /// The model's language codes, for resolving the request language.
    langs: Vec<String>,
    /// Language used when the request language does not resolve.
    language: String,
    beam: usize,
}

impl TinyAsrStt {
    /// Load the recognizer + VAD models from disk. `language` is the configured
    /// default (e.g. `de`); when the model does not have it, the model's first
    /// language is used (the server logs the active one).
    pub fn open(
        model_path: impl AsRef<Path>,
        vad_path: impl AsRef<Path>,
        threads: usize,
        language: &str,
    ) -> Result<Self, SttError> {
        let mut models = tinyasr::Models::load_file(model_path.as_ref(), vad_path.as_ref())
            .map_err(|err| SttError::Engine(format!("tinyasr model load: {err}")))?;
        models.set_threads(threads.max(1));
        let langs: Vec<String> = models
            .langs()
            .iter()
            .map(|code| (*code).to_string())
            .collect();
        if langs.is_empty() {
            return Err(SttError::Engine(
                "tinyasr model has no languages".to_string(),
            ));
        }
        let language = resolve_language(&langs, language).unwrap_or_else(|| langs[0].clone());
        Ok(Self {
            models,
            langs,
            language,
            beam: tinyasr::DEFAULT_BEAM,
        })
    }

    /// The language actually used (after model resolution).
    pub fn language(&self) -> &str {
        &self.language
    }

    /// The model's language codes.
    pub fn langs(&self) -> &[String] {
        &self.langs
    }
}

impl SttEngine for TinyAsrStt {
    fn name(&self) -> &'static str {
        "tinyasr"
    }

    fn transcribe(&mut self, request: SttRequest<'_>) -> Result<SttResult, SttError> {
        let (pcm_f32, _truncated) = s16le_to_f32_capped(request.pcm_s16le, MAX_STT_SAMPLES);
        if pcm_f32.is_empty() {
            return Err(SttError::NoSpeech);
        }
        let language = resolve_language(&self.langs, request.language)
            .unwrap_or_else(|| self.language.clone());
        let mut transcription = tinyasr::Transcription::new(&self.models, &language, self.beam)
            .map_err(SttError::Engine)?;
        transcription.push(&pcm_f32);
        transcription.finish();
        let mut words: Vec<tinyasr::Word> = Vec::new();
        for piece in &mut transcription {
            words.extend(piece);
        }
        let text = join_words(&words);
        Ok(SttResult {
            text,
            language: Some(language),
        })
    }
}

/// Join recognised words: a space before each word unless `Word.join` says it
/// is written without one (Khmer syllables, Chinese characters). Trimmed.
fn join_words(words: &[tinyasr::Word]) -> String {
    let mut out = String::new();
    for word in words {
        if !out.is_empty() && !word.join {
            out.push(' ');
        }
        out.push_str(word.text.trim());
    }
    out.trim().to_string()
}

/// Resolve a requested language against the model's codes, like tinyasr's
/// own `one_lang`: exact code (any case, `-`/`_`), else the plain base
/// language of a variant (`de` for `de-DE`). `None` when nothing matches.
fn resolve_language(langs: &[String], wanted: &str) -> Option<String> {
    let wanted = wanted.trim();
    if wanted.is_empty() || wanted.contains([',', ';', ' ', '|', '+']) {
        return None;
    }
    let same = |a: &str, b: &str| {
        a.len() == b.len()
            && a.bytes().zip(b.bytes()).all(|(a, b)| {
                a.eq_ignore_ascii_case(&b) || (matches!(a, b'-' | b'_') && matches!(b, b'-' | b'_'))
            })
    };
    langs
        .iter()
        .find(|code| same(code, wanted))
        .or_else(|| {
            langs.iter().find(|code| {
                code.split(['-', '_'])
                    .next()
                    .is_some_and(|base| same(base, wanted))
            })
        })
        .cloned()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn missing_model_file_is_engine_error() {
        let err = TinyAsrStt::open("/no/such/fr-de.tzf", "/no/such/silero_vad.onnx", 1, "de")
            .err()
            .expect("missing model");
        assert!(matches!(err, SttError::Engine(_)), "{err}");
    }

    #[test]
    fn resolves_languages_like_the_model() {
        let langs = vec!["fr".to_string(), "de".to_string()];
        assert_eq!(resolve_language(&langs, "de"), Some("de".to_string()));
        assert_eq!(resolve_language(&langs, " DE "), Some("de".to_string()));
        assert_eq!(resolve_language(&langs, "fr"), Some("fr".to_string()));
        assert_eq!(resolve_language(&langs, "en"), None);
        assert_eq!(resolve_language(&langs, ""), None);
        assert_eq!(resolve_language(&langs, "de,fr"), None);
        let variants = vec!["uz-Latn".to_string(), "uz-Cyrl".to_string()];
        assert_eq!(
            resolve_language(&variants, "uz"),
            Some("uz-Latn".to_string())
        );
        assert_eq!(
            resolve_language(&variants, "uz_Cyrl"),
            Some("uz-Cyrl".to_string())
        );
    }

    #[test]
    fn joins_words_respecting_join_flag() {
        let words = vec![
            tinyasr::Word {
                text: "Licht".to_string(),
                start: 0.0,
                end: 0.5,
                join: false,
            },
            tinyasr::Word {
                text: "an".to_string(),
                start: 0.5,
                end: 0.8,
                join: false,
            },
            tinyasr::Word {
                text: ".".to_string(),
                start: 0.8,
                end: 0.9,
                join: true,
            },
        ];
        assert_eq!(join_words(&words), "Licht an.");
        assert_eq!(join_words(&[]), "");
    }
}
