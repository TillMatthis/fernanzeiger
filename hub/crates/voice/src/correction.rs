//! Deterministic transcript correction against known house names.
//!
//! After STT and before intent handling, transcript words are fuzzy-matched
//! against the HA catalog names (area labels, entity friendly names, aliases)
//! plus a small fixed German command vocabulary. Pure function, no ML, no I/O:
//! normalized Levenshtein distance, optional glued-word splitting
//! („Jalousiebüro“ → „Jalousie Büro“), and a confidence threshold so correct
//! transcripts pass through unchanged. See `docs/hub.md` (Voice).

use std::collections::BTreeMap;
use std::sync::{Arc, RwLock};

use crate::keywords::HaCatalogLabels;

/// Fixed German command / house words always in the correction vocabulary
/// (display forms; comparison normalizes them).
pub const CORRECTION_DE_WORDS: &[&str] = &[
    // Devices and commands.
    "Licht",
    "Lampe",
    "Deckenlampe",
    "Steckdose",
    "Schalter",
    "Jalousie",
    "Rollo",
    "Vorhang",
    "Heizung",
    "Szene",
    "Tür",
    "Fenster",
    "Tor",
    "einschalten",
    "ausschalten",
    "anschalten",
    "abschalten",
    "anmachen",
    "ausmachen",
    "aufmachen",
    "zumachen",
    "öffnen",
    "schließen",
    "hoch",
    "runter",
    "an",
    "aus",
    "auf",
    "zu",
    // Rooms.
    "Küche",
    "Wohnzimmer",
    "Schlafzimmer",
    "Kinderzimmer",
    "Gästezimmer",
    "Esszimmer",
    "Büro",
    "Diele",
    "Flur",
    "Bad",
    "Badezimmer",
    "WC",
    "Keller",
    "Speisekammer",
    "Terrasse",
    "Garten",
    "Balkon",
    "Garage",
];

/// Common German function words, normalized (see [`normalize_word`]). These are
/// never replaced, even when a vocabulary word is close („doch“ stays, it is
/// not „hoch“).
pub const DE_FUNCTION_WORDS: &[&str] = &[
    "in", "im", "am", "an", "auf", "aus", "zu", "der", "die", "das", "den", "dem", "des", "und",
    "oder", "aber", "doch", "mit", "fuer", "von", "vom", "bei", "nach", "vor", "ueber", "unter",
    "hinter", "neben", "zwischen", "durch", "gegen", "ohne", "um", "bitte", "danke", "alle",
    "alles", "beide", "mal", "ein", "eine", "einer", "einem", "einen", "kein", "keine", "mein",
    "dein", "sein", "ihr", "unser", "euer", "ich", "mir", "mich", "du", "dir", "dich", "er", "ihn",
    "ihm", "sie", "es", "wir", "uns", "euch", "man", "ist", "sind", "war", "waren", "wird",
    "werden", "hat", "haben", "kann", "koennen", "will", "moechte", "soll", "muss", "darf", "hier",
    "da", "dort", "jetzt", "heute", "morgen", "gestern", "sehr", "auch", "noch", "schon", "nur",
    "was", "wer", "wie", "wo", "wann", "warum", "wenn", "als", "dass", "weil", "bis", "so",
];

/// Normalized edit-distance bound for words of at least [`SHORT_WORD_LEN`] chars.
pub const MAX_WORD_DISTANCE: f64 = 0.34;
/// Stricter bound for shorter words: one wrong letter in a 4-letter word is
/// already 0.25, so short words only accept very close candidates.
pub const MAX_SHORT_WORD_DISTANCE: f64 = 0.25;
/// Words shorter than this (chars) use [`MAX_SHORT_WORD_DISTANCE`].
pub const SHORT_WORD_LEN: usize = 6;
/// The best candidate must beat the runner-up by at least this normalized
/// distance, otherwise the word is left unchanged (ambiguous).
pub const MIN_WINNER_MARGIN: f64 = 0.1;
/// Shortest part (chars) when splitting a glued word into two vocabulary words.
pub const MIN_SPLIT_PART_LEN: usize = 3;
/// Normalized edit-distance bound for a glued-word split. Stricter than
/// [`MAX_WORD_DISTANCE`]: a split rewrites one word into two, so it must be
/// near-exact or correct words („Wetter“, „Rollladen“) get torn apart.
pub const MAX_SPLIT_DISTANCE: f64 = 0.25;

/// Distance bound for a word of `word_len` chars.
fn distance_threshold(word_len: usize) -> f64 {
    if word_len < SHORT_WORD_LEN {
        MAX_SHORT_WORD_DISTANCE
    } else {
        MAX_WORD_DISTANCE
    }
}

/// Normalize for comparison: lowercase, umlauts folded (ä→ae, ö→oe, ü→ue,
/// ß→ss), punctuation stripped.
pub fn normalize_word(word: &str) -> String {
    let mut out = String::new();
    for ch in word.chars().flat_map(char::to_lowercase) {
        match ch {
            'ä' => out.push_str("ae"),
            'ö' => out.push_str("oe"),
            'ü' => out.push_str("ue"),
            'ß' => out.push_str("ss"),
            c if c.is_alphanumeric() => out.push(c),
            _ => {}
        }
    }
    out
}

/// True when `norm` (normalized) is a protected German function word.
pub fn is_function_word(norm: &str) -> bool {
    DE_FUNCTION_WORDS.contains(&norm)
}

/// Common correct German words (normalized, see [`normalize_word`]) that are
/// never replaced and never split, even when a vocabulary word is close.
/// Fuzzy matching would otherwise rewrite valid words: command-verb
/// inflections („schalte“ → „Schalter“), comparatives („kälter“ → „Keller“),
/// every-day nouns („Wetter“ → „WC Tür“), and synonyms and plurals of house
/// words („Rollladen“, „Jalousien“). Correct „…licht“ compounds are covered
/// separately by [`CorrectionVocabulary::is_licht_compound`]. Conservative by
/// design: when unsure the transcript stays unchanged, so the list only grows.
pub const DE_PROTECTED_WORDS: &[&str] = &[
    // Inflections of the command verbs „schalten“ and „machen“.
    "schalte",
    "schaltest",
    "schaltet",
    "schalten",
    "schaltete",
    "schalteten",
    "mach",
    "mache",
    "machst",
    "macht",
    "machen",
    "machte",
    "machten",
    // Comparatives.
    "kaelter",
    "waermer",
    // Every-day nouns close to house words.
    "wetter",
    // Synonyms and plurals of house words.
    "rollladen",
    "rolladen",
    "jalousien",
    "lichter",
];

/// True when `norm` (normalized) is a protected correct German word.
pub fn is_protected_word(norm: &str) -> bool {
    DE_PROTECTED_WORDS.contains(&norm)
}

/// Fixed command/device words (normalized, see [`normalize_word`]) that never
/// count as a room/entity name for the leading-„nicht“ rule: the devices,
/// command verbs and particles of [`CORRECTION_DE_WORDS`], minus its rooms.
/// „Nicht einschalten“ and „Nicht Jalousie schließen“ are real negations and
/// stay unchanged. Keep in sync with [`CORRECTION_DE_WORDS`].
pub const DE_COMMAND_WORDS: &[&str] = &[
    // Devices.
    "licht",
    "lampe",
    "deckenlampe",
    "steckdose",
    "schalter",
    "jalousie",
    "rollo",
    "vorhang",
    "heizung",
    "szene",
    "tuer",
    "fenster",
    "tor",
    // Command verbs.
    "einschalten",
    "ausschalten",
    "anschalten",
    "abschalten",
    "anmachen",
    "ausmachen",
    "aufmachen",
    "zumachen",
    "oeffnen",
    "schliessen",
    // Particles.
    "hoch",
    "runter",
    "an",
    "aus",
    "auf",
    "zu",
];

/// Normalized switching verbs that take part in rewriting a leading „nicht“
/// to „Licht“ (see [`correct_transcript`]): „Nicht in der Küche einschalten“.
/// The rewrite additionally needs a place right after „nicht“; any other use
/// of „nicht“ is a real negation and stays unchanged.
pub const SWITCHING_VERBS: &[&str] = &[
    "einschalten",
    "ausschalten",
    "anschalten",
    "abschalten",
    "anmachen",
    "ausmachen",
];

/// Location prepositions (normalized) that introduce a place phrase after a
/// leading „nicht“: „Nicht in der Küche …“, „Nicht im Büro …“.
const LOCATION_PREPOSITIONS: &[&str] = &[
    "in", "im", "am", "an", "auf", "bei", "zu", "zum", "zur", "vor", "hinter", "neben", "ueber",
    "unter", "zwischen",
];

/// Articles (normalized) allowed between the location preposition and the
/// room name: „in der Küche“, „in dem Büro“.
const LOCATION_ARTICLES: &[&str] = &["der", "die", "das", "dem", "den", "des"];

/// Classic Levenshtein distance over chars.
pub fn edit_distance(a: &str, b: &str) -> usize {
    let a: Vec<char> = a.chars().collect();
    let b: Vec<char> = b.chars().collect();
    if a.is_empty() {
        return b.len();
    }
    if b.is_empty() {
        return a.len();
    }
    let mut prev: Vec<usize> = (0..=b.len()).collect();
    let mut cur = vec![0usize; b.len() + 1];
    for (i, &ca) in a.iter().enumerate() {
        cur[0] = i + 1;
        for (j, &cb) in b.iter().enumerate() {
            let cost = usize::from(ca != cb);
            cur[j + 1] = (prev[j + 1] + 1).min(cur[j] + 1).min(prev[j] + cost);
        }
        std::mem::swap(&mut prev, &mut cur);
    }
    prev[b.len()]
}

/// Levenshtein distance normalized by the longer word (0.0 = equal).
pub fn normalized_distance(a: &str, b: &str) -> f64 {
    let max = a.chars().count().max(b.chars().count());
    if max == 0 {
        return 0.0;
    }
    edit_distance(a, b) as f64 / max as f64
}

/// The correction vocabulary: normalized single words and multi-word phrases
/// mapped to their display forms.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct CorrectionVocabulary {
    /// normalized word → display form ("kueche" → "Küche").
    words: BTreeMap<String, String>,
    /// normalized phrase (words joined by one space) → display form.
    phrases: BTreeMap<String, String>,
    /// Longest phrase word count (0 when there are no phrases).
    max_phrase_words: usize,
}

impl CorrectionVocabulary {
    /// Vocabulary from extra names (HA names) plus the fixed core words.
    pub fn from_names<I, S>(names: I) -> Self
    where
        I: IntoIterator<Item = S>,
        S: AsRef<str>,
    {
        let mut vocab = Self::default();
        for word in CORRECTION_DE_WORDS {
            vocab.insert_entry(word);
        }
        for name in names {
            vocab.insert_entry(name.as_ref());
        }
        vocab
    }

    /// Vocabulary from the HA catalog labels plus the fixed core words.
    ///
    /// Not capped like the Whistle keyword bag: dropping a room name here
    /// would silently disable its correction.
    pub fn from_ha_catalog(labels: HaCatalogLabels) -> Self {
        let mut names: Vec<String> = Vec::new();
        names.extend(labels.area_labels);
        names.extend(labels.entity_aliases);
        names.extend(labels.entity_names);
        Self::from_names(names)
    }

    /// Number of entries (single words + phrases).
    pub fn len(&self) -> usize {
        self.words.len() + self.phrases.len()
    }

    pub fn is_empty(&self) -> bool {
        self.words.is_empty() && self.phrases.is_empty()
    }

    fn insert_entry(&mut self, name: &str) {
        let trimmed = name.trim();
        if trimmed.is_empty() {
            return;
        }
        let norm_words: Vec<String> = trimmed
            .split_whitespace()
            .map(normalize_word)
            .filter(|word| !word.is_empty())
            .collect();
        if norm_words.is_empty() {
            return;
        }
        self.max_phrase_words = self.max_phrase_words.max(norm_words.len());
        if norm_words.len() == 1 {
            self.words
                .entry(norm_words[0].clone())
                .or_insert_with(|| trimmed.to_string());
        } else {
            self.phrases
                .entry(norm_words.join(" "))
                .or_insert_with(|| trimmed.to_string());
        }
    }

    /// Closest single vocabulary word to `part`: (raw distance, candidate
    /// char length, display form).
    fn best_word_match(&self, part: &str) -> Option<(usize, usize, String)> {
        let part_len = part.chars().count();
        let mut best: Option<(usize, usize, &String)> = None;
        for (cand_norm, display) in &self.words {
            let cand_len = cand_norm.chars().count();
            // Edit distance is at least the length difference.
            if best.is_some_and(|(best_d, ..)| part_len.abs_diff(cand_len) >= best_d) {
                continue;
            }
            let distance = edit_distance(part, cand_norm);
            if best.is_none_or(|(best_d, ..)| distance < best_d) {
                best = Some((distance, cand_len, display));
            }
        }
        best.map(|(distance, len, display)| (distance, len, display.clone()))
    }

    /// True when `norm` (normalized) is a correct German „…licht“ compound:
    /// it ends in „licht“ and the remainder, minus an optional linking
    /// -n/-s/-en, exactly matches a vocabulary word („Esszimmerlicht“ =
    /// Esszimmer + Licht, „Küchenlicht“ = Küche + n + Licht). Such compounds
    /// are kept whole, never split or replaced. Words that only start with
    /// „licht“ („lichtdeale“) or end differently („jalousiebuero“) are not
    /// affected.
    pub fn is_licht_compound(&self, norm: &str) -> bool {
        let Some(prefix) = norm.strip_suffix("licht") else {
            return false;
        };
        if prefix.is_empty() {
            return false;
        }
        // The plain prefix is tried first so rooms ending in a linking
        // letter („Gartenlicht“) still match as-is.
        let stems = [
            prefix,
            prefix.strip_suffix('n').unwrap_or(prefix),
            prefix.strip_suffix('s').unwrap_or(prefix),
            prefix.strip_suffix("en").unwrap_or(prefix),
        ];
        stems.iter().any(|stem| self.words.contains_key(*stem))
    }

    /// True when `norm` (normalized) is a known room/entity name: an exact
    /// vocabulary word that is no function word, no protected word and no
    /// fixed command/device word ([`DE_COMMAND_WORDS`]). Room words and HA
    /// catalog names count; command words („einschalten“, „Jalousie“) do not.
    /// Used by the leading-„nicht“ rule in [`correct_transcript`].
    pub fn is_name_word(&self, norm: &str) -> bool {
        self.words.contains_key(norm)
            && !is_function_word(norm)
            && !is_protected_word(norm)
            && !DE_COMMAND_WORDS.contains(&norm)
    }

    /// Best confident replacement for one normalized word, if any.
    ///
    /// Candidates are single vocabulary words and glued splits into two
    /// vocabulary words; the winner must be within the distance threshold and
    /// clearly better than the runner-up.
    fn best_replacement(&self, norm: &str) -> Option<String> {
        let word_len = norm.chars().count();
        if word_len == 0 {
            return None;
        }
        let threshold = distance_threshold(word_len);
        // display form → best normalized distance (dedupes equal displays).
        let mut best: BTreeMap<String, f64> = BTreeMap::new();
        let mut offer = |display: String, distance: f64| {
            if distance <= threshold {
                best.entry(display)
                    .and_modify(|d| {
                        if distance < *d {
                            *d = distance;
                        }
                    })
                    .or_insert(distance);
            }
        };
        for (cand_norm, display) in &self.words {
            offer(display.clone(), normalized_distance(norm, cand_norm));
        }
        // Glued word: one transcript word that is two vocabulary words
        // („jalousiebuero“ → „Jalousie Büro“, „lichtdeale“ → „Licht Diele“).
        // Only near-exact splits with parts of at least [`MIN_SPLIT_PART_LEN`]
        // chars are offered ([`MAX_SPLIT_DISTANCE`]).
        let chars: Vec<char> = norm.chars().collect();
        if chars.len() >= 2 * MIN_SPLIT_PART_LEN {
            for split in MIN_SPLIT_PART_LEN..=chars.len() - MIN_SPLIT_PART_LEN {
                let left: String = chars[..split].iter().collect();
                let right: String = chars[split..].iter().collect();
                let Some((d_left, left_len, left_display)) = self.best_word_match(&left) else {
                    continue;
                };
                let Some((d_right, right_len, right_display)) = self.best_word_match(&right) else {
                    continue;
                };
                let denom = word_len.max(left_len + right_len);
                let distance = (d_left + d_right) as f64 / denom as f64;
                if distance <= MAX_SPLIT_DISTANCE {
                    offer(format!("{left_display} {right_display}"), distance);
                }
            }
        }
        if best.is_empty() {
            return None;
        }
        let mut ranked: Vec<(f64, String)> = best
            .into_iter()
            .map(|(display, distance)| (distance, display))
            .collect();
        ranked.sort_by(|a, b| a.0.total_cmp(&b.0));
        if ranked.len() > 1 && ranked[0].0 + MIN_WINNER_MARGIN >= ranked[1].0 {
            return None;
        }
        Some(ranked[0].1.clone())
    }
}

/// One piece of the transcript: whitespace, or a word with its punctuation.
enum Piece {
    Sep(String),
    Word {
        leading: String,
        core: String,
        trailing: String,
    },
}

fn word_piece(raw: String) -> Piece {
    let mut leading = String::new();
    let mut rest: Vec<char> = Vec::new();
    let mut chars = raw.chars().peekable();
    while let Some(&ch) = chars.peek() {
        if ch.is_alphanumeric() {
            break;
        }
        leading.push(ch);
        chars.next();
    }
    rest.extend(chars);
    let mut end = rest.len();
    while end > 0 && !rest[end - 1].is_alphanumeric() {
        end -= 1;
    }
    let core: String = rest[..end].iter().collect();
    let trailing: String = rest[end..].iter().collect();
    Piece::Word {
        leading,
        core,
        trailing,
    }
}

/// Split into whitespace and word pieces; reassembling unchanged pieces
/// reproduces the input exactly.
fn split_pieces(text: &str) -> Vec<Piece> {
    let mut pieces: Vec<Piece> = Vec::new();
    let mut sep = String::new();
    let mut word = String::new();
    for ch in text.chars() {
        if ch.is_whitespace() {
            if !word.is_empty() {
                pieces.push(word_piece(std::mem::take(&mut word)));
            }
            sep.push(ch);
        } else {
            if !sep.is_empty() {
                pieces.push(Piece::Sep(std::mem::take(&mut sep)));
            }
            word.push(ch);
        }
    }
    if !word.is_empty() {
        pieces.push(word_piece(word));
    }
    if !sep.is_empty() {
        pieces.push(Piece::Sep(sep));
    }
    pieces
}

/// True when the words after a leading „nicht“ (`norms[0]`) start with a
/// place: a location preposition plus an optional article followed by a known
/// room/entity name („in der Küche“, „im Büro“, „in dem Wohnzimmer“), or a
/// known room/entity name directly („Küche“).
fn nicht_followed_by_place(vocab: &CorrectionVocabulary, norms: &[String]) -> bool {
    let Some(first) = norms.get(1) else {
        return false;
    };
    if LOCATION_PREPOSITIONS.contains(&first.as_str()) {
        let mut index = 2;
        if norms
            .get(index)
            .is_some_and(|word| LOCATION_ARTICLES.contains(&word.as_str()))
        {
            index += 1;
        }
        return norms
            .get(index)
            .is_some_and(|word| vocab.is_name_word(word));
    }
    vocab.is_name_word(first)
}

/// Correct one transcript against the vocabulary. Returns the input unchanged
/// when nothing is confidently wrong. Trailing punctuation and whitespace are
/// preserved.
pub fn correct_transcript(vocab: &CorrectionVocabulary, transcript: &str) -> String {
    if vocab.is_empty() || transcript.trim().is_empty() {
        return transcript.to_string();
    }
    let pieces = split_pieces(transcript);
    let mut word_at: Vec<usize> = Vec::new();
    let mut norms: Vec<String> = Vec::new();
    for (index, piece) in pieces.iter().enumerate() {
        if let Piece::Word { core, .. } = piece {
            word_at.push(index);
            norms.push(normalize_word(core));
        }
    }
    if word_at.is_empty() {
        return transcript.to_string();
    }
    // Conditional „nicht“ → „Licht“: the negation is only rewritten when it
    // is the first word of the utterance, the utterance contains a switching
    // verb, no „Licht“/„Lampe“ already appears, and a place follows right
    // after — a location phrase („Nicht in der Küche einschalten“, „Nicht im
    // Büro ausschalten“ → „Licht …“) or a known room/entity name directly
    // („Nicht Küche einschalten“). Every other „nicht“ is a real negation
    // and stays untouched („Nicht einschalten“, „Nicht stören“, „Nicht die
    // Küche“, „Nicht im Büro“, „Licht nicht in der Küche“, „Mach nicht das
    // Licht aus“).
    let has_switching_verb = norms
        .iter()
        .any(|norm| SWITCHING_VERBS.contains(&norm.as_str()));
    // Compounds count too („Stehlampe“, „Deckenlicht“): the utterance already
    // names a light, so a leading „nicht“ is a real negation.
    let has_light_word = norms
        .iter()
        .any(|norm| norm.ends_with("licht") || norm.ends_with("lampe"));
    let nicht_allowed =
        has_switching_verb && !has_light_word && nicht_followed_by_place(vocab, &norms);
    let mut out = String::with_capacity(transcript.len());
    let mut emitted_up_to = 0usize;
    let mut w = 0usize;
    while w < word_at.len() {
        let piece_idx = word_at[w];
        for piece in &pieces[emitted_up_to..piece_idx] {
            if let Piece::Sep(sep) = piece {
                out.push_str(sep);
            }
        }
        let norm = &norms[w];
        // Multi-word vocabulary entry: exact normalized span, longest first.
        // Only fires when the span actually contains something to fix (a word
        // that is neither an exact single-word match nor a function word) and
        // carries no inner punctuation.
        let mut phrase: Option<(usize, &String)> = None;
        if !norm.is_empty() && vocab.max_phrase_words >= 2 {
            for k in (2..=vocab.max_phrase_words).rev() {
                if w + k > word_at.len() {
                    continue;
                }
                let span = norms[w..w + k].join(" ");
                let Some(display) = vocab.phrases.get(&span) else {
                    continue;
                };
                let clean = (w..w + k).all(|j| {
                    matches!(
                        &pieces[word_at[j]],
                        Piece::Word { leading, core, trailing }
                            if leading.is_empty() && trailing.is_empty() && !core.is_empty()
                    )
                });
                let needs = (w..w + k).any(|j| {
                    !norms[j].is_empty()
                        && !vocab.words.contains_key(&norms[j])
                        && !is_function_word(&norms[j])
                });
                if clean && needs {
                    phrase = Some((k, display));
                    break;
                }
            }
        }
        if let Some((k, display)) = phrase {
            if let Piece::Word { leading, .. } = &pieces[piece_idx] {
                out.push_str(leading);
            }
            out.push_str(display);
            let last_idx = word_at[w + k - 1];
            if let Piece::Word { trailing, .. } = &pieces[last_idx] {
                out.push_str(trailing);
            }
            emitted_up_to = last_idx + 1;
            w += k;
            continue;
        }
        // Single word: exact vocabulary / function / protected words and
        // correct „…licht“ compounds are never changed; „nicht“ only as the
        // first word of a switching command without an explicit light word.
        if let Piece::Word {
            leading,
            core,
            trailing,
        } = &pieces[piece_idx]
        {
            let replaced = if norm.is_empty()
                || vocab.words.contains_key(norm)
                || is_function_word(norm)
                || is_protected_word(norm)
                || vocab.is_licht_compound(norm)
                || (norm == "nicht" && (w != 0 || !nicht_allowed))
            {
                None
            } else {
                vocab.best_replacement(norm)
            };
            out.push_str(leading);
            match replaced {
                Some(display) => out.push_str(&display),
                None => out.push_str(core),
            }
            out.push_str(trailing);
        }
        emitted_up_to = piece_idx + 1;
        w += 1;
    }
    for piece in &pieces[emitted_up_to..] {
        if let Piece::Sep(sep) = piece {
            out.push_str(sep);
        }
    }
    out
}

/// Shared, refreshable correction vocabulary (the HA catalog refresh writes
/// here), so correction works for any STT backend.
#[derive(Debug, Clone, Default)]
pub struct CorrectionBag {
    inner: Arc<RwLock<CorrectionVocabulary>>,
}

impl CorrectionBag {
    pub fn new() -> Self {
        Self::default()
    }

    /// Replace the whole vocabulary (HA catalog reset / rebuild).
    pub fn replace(&self, vocab: CorrectionVocabulary) {
        *self.inner.write().expect("correction vocabulary") = vocab;
    }

    /// Snapshot for change detection / logging.
    pub fn snapshot(&self) -> CorrectionVocabulary {
        self.inner.read().expect("correction vocabulary").clone()
    }

    /// Correct one transcript with the current vocabulary.
    pub fn correct(&self, transcript: &str) -> String {
        correct_transcript(
            &self.inner.read().expect("correction vocabulary"),
            transcript,
        )
    }

    pub fn len(&self) -> usize {
        self.inner.read().expect("correction vocabulary").len()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The required demo house: areas Küche, Büro, Diele, Wohnzimmer.
    fn demo_vocab() -> CorrectionVocabulary {
        CorrectionVocabulary::from_names(["Küche", "Büro", "Diele", "Wohnzimmer"])
    }

    #[test]
    fn normalizes_umlauts_and_punctuation() {
        assert_eq!(normalize_word("Küche"), "kueche");
        assert_eq!(normalize_word("Büro"), "buero");
        assert_eq!(normalize_word("schließen"), "schliessen");
        assert_eq!(normalize_word("Groß"), "gross");
        assert_eq!(normalize_word("ÄÖÜß"), "aeoeuess");
        assert_eq!(normalize_word("einschalten."), "einschalten");
        assert_eq!(normalize_word("  Licht! "), "licht");
    }

    #[test]
    fn edit_distance_basics() {
        assert_eq!(edit_distance("kitten", "sitting"), 3);
        assert_eq!(edit_distance("", "abc"), 3);
        assert_eq!(edit_distance("abc", "abc"), 0);
        assert_eq!(normalized_distance("nicht", "licht"), 0.2);
        assert_eq!(normalized_distance("", ""), 0.0);
    }

    #[test]
    fn nicht_becomes_licht() {
        let corrected = correct_transcript(&demo_vocab(), "Nicht in der Küche einschalten.");
        assert_eq!(corrected, "Licht in der Küche einschalten.");
    }

    #[test]
    fn glued_jalousie_buero_is_split() {
        let corrected = correct_transcript(&demo_vocab(), "Jalousiebüro schließen.");
        assert_eq!(corrected, "Jalousie Büro schließen.");
    }

    #[test]
    fn glued_licht_diele_is_split() {
        let corrected = correct_transcript(&demo_vocab(), "Lichtdeale einschalten.");
        assert_eq!(corrected, "Licht Diele einschalten.");
    }

    #[test]
    fn correct_sentences_stay_unchanged() {
        let vocab = demo_vocab();
        for sentence in [
            "Licht im Wohnzimmer aus",
            "Jalousie Büro schließen",
            "Licht in der Küche einschalten.",
            "Licht Diele einschalten.",
            "Rollo im Schlafzimmer hoch",
        ] {
            assert_eq!(correct_transcript(&vocab, sentence), sentence, "{sentence}");
        }
    }

    #[test]
    fn function_words_are_never_replaced() {
        let vocab = demo_vocab();
        // „doch“ is one edit away from „hoch“ but is a function word.
        assert_eq!(correct_transcript(&vocab, "doch"), "doch");
        assert_eq!(
            correct_transcript(&vocab, "in der die das im den dem und auf zu bitte alle"),
            "in der die das im den dem und auf zu bitte alle"
        );
    }

    #[test]
    fn exact_vocabulary_words_keep_their_spelling() {
        let vocab = demo_vocab();
        // Lower-case input that exactly matches a vocabulary word is kept as-is.
        assert_eq!(
            correct_transcript(&vocab, "licht im wohnzimmer aus"),
            "licht im wohnzimmer aus"
        );
        assert_eq!(correct_transcript(&vocab, "küche"), "küche");
    }

    #[test]
    fn ambiguous_candidates_are_left_unchanged() {
        // „piele“ is equally close to „Diele“ and „Fiele”: no clear winner.
        let vocab = CorrectionVocabulary::from_names(["Diele", "Fiele"]);
        assert_eq!(correct_transcript(&vocab, "piele"), "piele");
    }

    #[test]
    fn distant_words_are_left_unchanged() {
        let vocab = demo_vocab();
        assert_eq!(correct_transcript(&vocab, "Fenster"), "Fenster");
        assert_eq!(correct_transcript(&vocab, "Kaffee"), "Kaffee");
        assert_eq!(correct_transcript(&vocab, "xylophon"), "xylophon");
    }

    #[test]
    fn empty_vocabulary_changes_nothing() {
        let vocab = CorrectionVocabulary::default();
        assert!(vocab.is_empty());
        assert_eq!(
            correct_transcript(&vocab, "Nicht in der Küche einschalten."),
            "Nicht in der Küche einschalten."
        );
    }

    #[test]
    fn multi_word_entries_match_spans() {
        let vocab = CorrectionVocabulary::from_names(["Leselampe Esszimmer"]);
        // The span matches the phrase and contains a word that is no exact
        // single-word match, so it is canonicalized to the display form.
        assert_eq!(
            correct_transcript(&vocab, "leselampe esszimmer"),
            "Leselampe Esszimmer"
        );
        // Already in display form: unchanged.
        assert_eq!(
            correct_transcript(&vocab, "Leselampe Esszimmer"),
            "Leselampe Esszimmer"
        );
        // A correct sentence of exact words keeps its own spelling.
        assert_eq!(
            correct_transcript(&vocab, "licht im esszimmer aus"),
            "licht im esszimmer aus"
        );
    }

    #[test]
    fn punctuation_and_whitespace_are_preserved() {
        let vocab = demo_vocab();
        assert_eq!(
            correct_transcript(&vocab, "  Nicht   in der Küche einschalten! "),
            "  Licht   in der Küche einschalten! "
        );
        assert_eq!(correct_transcript(&vocab, "„Nicht\""), "„Nicht\"");
        assert_eq!(correct_transcript(&vocab, "..."), "...");
    }

    #[test]
    fn bag_replace_is_visible() {
        let bag = CorrectionBag::new();
        assert!(bag.is_empty());
        assert_eq!(bag.correct("Nicht"), "Nicht");
        bag.replace(demo_vocab());
        assert!(!bag.is_empty());
        // A bare „Nicht“ has no switching verb and stays unchanged.
        assert_eq!(bag.correct("Nicht"), "Nicht");
        let snapshot = bag.snapshot();
        assert_eq!(snapshot, demo_vocab());
    }

    /// The review-probe house: the areas Küche, Büro, Diele, Wohnzimmer, Bad
    /// plus the entity names „Licht Küche“, „Jalousie Büro“, „Licht Diele“,
    /// „Stehlampe Wohnzimmer“, „Fernseher“.
    fn probe_vocab() -> CorrectionVocabulary {
        CorrectionVocabulary::from_names([
            "Küche",
            "Büro",
            "Diele",
            "Wohnzimmer",
            "Bad",
            "Licht Küche",
            "Jalousie Büro",
            "Licht Diele",
            "Stehlampe Wohnzimmer",
            "Fernseher",
        ])
    }

    #[test]
    fn target_cases_still_correct_with_entity_names() {
        let vocab = probe_vocab();
        assert_eq!(
            correct_transcript(&vocab, "Nicht in der Küche einschalten."),
            "Licht in der Küche einschalten."
        );
        assert_eq!(
            correct_transcript(&vocab, "Jalousiebüro schließen."),
            "Jalousie Büro schließen."
        );
        assert_eq!(
            correct_transcript(&vocab, "Lichtdeale einschalten."),
            "Licht Diele einschalten."
        );
        assert_eq!(correct_transcript(&vocab, "Dille"), "Diele");
        for sentence in [
            "Licht im Wohnzimmer aus",
            "Jalousie Büro schließen",
            "Mach das Licht an",
        ] {
            assert_eq!(correct_transcript(&vocab, sentence), sentence, "{sentence}");
        }
    }

    #[test]
    fn dille_becomes_diele() {
        assert_eq!(correct_transcript(&demo_vocab(), "Dille"), "Diele");
        assert_eq!(correct_transcript(&probe_vocab(), "Dille"), "Diele");
        assert_eq!(
            correct_transcript(&probe_vocab(), "Dille Licht an"),
            "Diele Licht an"
        );
    }

    #[test]
    fn false_positive_rollladen_stays_unchanged() {
        // „Rollladen“ is a correct word (synonym of „Rollo“), not „Rollo an“.
        let vocab = probe_vocab();
        assert_eq!(
            correct_transcript(&vocab, "Rollladen hoch"),
            "Rollladen hoch"
        );
        assert_eq!(correct_transcript(&vocab, "Rolladen hoch"), "Rolladen hoch");
    }

    #[test]
    fn false_positive_wetter_stays_unchanged() {
        // „Wetter“ is a correct word, not the glued split „WC Tür“.
        let vocab = probe_vocab();
        assert_eq!(correct_transcript(&vocab, "Wetter morgen"), "Wetter morgen");
    }

    #[test]
    fn false_positive_schalte_stays_unchanged() {
        // „schalte“ is the imperative of „schalten“, not the noun „Schalter“.
        let vocab = probe_vocab();
        assert_eq!(
            correct_transcript(&vocab, "Schalte die Lampe im Bad ein"),
            "Schalte die Lampe im Bad ein"
        );
    }

    #[test]
    fn false_positive_nicht_stoeren_stays_unchanged() {
        // The negation „nicht“ only becomes „Licht“ when the rest of the
        // utterance looks like a house command; „stören“ blocks that.
        let vocab = probe_vocab();
        assert_eq!(correct_transcript(&vocab, "Nicht stören"), "Nicht stören");
    }

    #[test]
    fn false_positive_kaelter_stays_unchanged() {
        // „kälter“ is the comparative of „kalt“, not the room „Keller“.
        let vocab = probe_vocab();
        assert_eq!(correct_transcript(&vocab, "Kälter"), "Kälter");
    }

    #[test]
    fn false_positive_compounds_stay_unchanged() {
        // Correct German „…licht“ compounds whose room stem (minus optional
        // linking -n/-s/-en) is a vocabulary word are kept whole, not split.
        let vocab = probe_vocab();
        for sentence in [
            "Küchenlicht an",
            "Wohnzimmerlicht aus",
            "Esszimmerlicht an",
            "Schlafzimmerlicht aus",
            "Bürolicht an",
            "Gartenlicht aus",
        ] {
            assert_eq!(correct_transcript(&vocab, sentence), sentence, "{sentence}");
        }
        // Words that only start with „licht“ or end differently still split.
        assert_eq!(
            correct_transcript(&vocab, "Lichtdeale einschalten."),
            "Licht Diele einschalten."
        );
        assert_eq!(
            correct_transcript(&vocab, "Jalousiebüro schließen."),
            "Jalousie Büro schließen."
        );
    }

    #[test]
    fn false_positive_nicht_negation_stays_unchanged() {
        // „nicht“ is a real negation everywhere except as the first word of
        // a switching command without an explicit „Licht“/„Lampe“; these
        // must never be inverted into a light command.
        let vocab = probe_vocab();
        for sentence in [
            "Licht nicht in der Küche",
            "Mach nicht das Licht aus",
            "Nicht die Küche",
            "Nicht im Büro",
            "Nicht",
        ] {
            assert_eq!(correct_transcript(&vocab, sentence), sentence, "{sentence}");
        }
    }

    #[test]
    fn nicht_only_with_place_becomes_licht() {
        // The single allowed rewrite: leading „nicht“ + switching verb + no
        // „Licht“/„Lampe“ anywhere + a place right after („in der Küche“,
        // „im Büro“, „in dem Wohnzimmer“, or a room/entity name directly).
        let vocab = probe_vocab();
        assert_eq!(
            correct_transcript(&vocab, "Nicht in der Küche einschalten."),
            "Licht in der Küche einschalten."
        );
        assert_eq!(
            correct_transcript(&vocab, "Nicht im Büro ausschalten"),
            "Licht im Büro ausschalten"
        );
        assert_eq!(
            correct_transcript(&vocab, "Nicht in dem Wohnzimmer ausmachen"),
            "Licht in dem Wohnzimmer ausmachen"
        );
        assert_eq!(
            correct_transcript(&vocab, "Nicht Küche einschalten"),
            "Licht Küche einschalten"
        );
        // No place after „nicht“: real negations, even with a switching verb.
        assert_eq!(
            correct_transcript(&vocab, "Nicht das Wohnzimmer ausmachen"),
            "Nicht das Wohnzimmer ausmachen"
        );
        // With an explicit light word the negation stays, even when leading.
        assert_eq!(
            correct_transcript(&vocab, "Nicht das Licht ausmachen"),
            "Nicht das Licht ausmachen"
        );
    }

    #[test]
    fn false_positive_nicht_einschalten_stays_unchanged() {
        // A switching verb alone does not license the rewrite: without a
        // place right after „nicht“ it is a real negation.
        let vocab = probe_vocab();
        assert_eq!(
            correct_transcript(&vocab, "Nicht einschalten"),
            "Nicht einschalten"
        );
        assert_eq!(
            correct_transcript(&vocab, "Nicht ausschalten"),
            "Nicht ausschalten"
        );
        // A command word is no room/entity name, so no direct-name rewrite.
        assert_eq!(
            correct_transcript(&vocab, "Nicht Jalousie ausmachen"),
            "Nicht Jalousie ausmachen"
        );
    }

    #[test]
    fn ha_catalog_labels_feed_the_vocabulary() {
        let vocab = CorrectionVocabulary::from_ha_catalog(HaCatalogLabels {
            entity_names: vec!["Licht Speisekammer".to_string()],
            area_labels: vec!["Speisekammer".to_string(), "Vorratskammer".to_string()],
            entity_aliases: vec!["Speisenlicht".to_string()],
        });
        // Registry area labels and aliases become single-word entries.
        assert_eq!(correct_transcript(&vocab, "vorratskammer"), "vorratskammer");
        assert_eq!(correct_transcript(&vocab, "Speisenlicht"), "Speisenlicht");
        // The multi-word entity name is a phrase entry.
        assert_eq!(
            correct_transcript(&vocab, "licht speisekammer"),
            "licht speisekammer"
        );
        // A bare „Nicht“ has no switching verb and stays unchanged.
        assert_eq!(correct_transcript(&vocab, "Nicht"), "Nicht");
    }
}
