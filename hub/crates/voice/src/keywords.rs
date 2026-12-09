//! Whistle keyword bias from Home Assistant names, with auto-refresh.
//!
//! Plan: keywords = Raum-/Gerätenamen from HA; refresh when devices/rooms change.
//! Always merge a small fixed DE command/room lemma list so near-homophones
//! (`Licht`→`List`) stay biased even when the HA bag is thin.

use std::collections::BTreeSet;
use std::sync::{Arc, RwLock};

/// Soft cap so a huge HA catalog cannot flood Whistle's keyword list.
/// Core lemmas and area labels are kept first; leftover entity names fill the rest.
/// Official Whistle DE guidance peaks near ~100 high-value keywords.
pub const KEYWORD_BAG_CAP: usize = 100;

/// How many keywords to print in refresh logs.
pub const KEYWORD_LOG_SAMPLE: usize = 12;

/// Short DE command / room lemmas always merged into the Whistle bag.
///
/// Kept small on purpose — bias for house commands, not a dictionary.
pub const CORE_DE_KEYWORDS: &[&str] = &[
    "Licht",
    "Lampe",
    "an",
    "aus",
    "anschalten",
    "ausschalten",
    "einschalten",
    "schalte",
    // Covers — Step-6 panel logs mangled Rollo→Holo/Hallo/Dile without these lemmas.
    "Rollo",
    "Jalousie",
    "öffnen",
    "schließen",
    "hoch",
    "runter",
    "zu",
    "auf",
    "Heizung",
    "Szene",
    "Küche",
    "Wohnzimmer",
    "Büro",
    "Flur",
    // Uncommon DE rooms Whistle near-homophones (Dile / Geste Bad) — Step-6 after #94.
    "Diele",
    "Gästebad",
    "Gaestebad",
    "Bad",
    "Badezimmer",
    "Esszimmer",
    "Schlafzimmer",
    "Kinderzimmer",
];

/// Shared, refreshable keyword list for STT bias.
#[derive(Debug, Clone, Default)]
pub struct KeywordBag {
    inner: Arc<RwLock<Vec<String>>>,
}

impl KeywordBag {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn from_names<I, S>(names: I) -> Self
    where
        I: IntoIterator<Item = S>,
        S: AsRef<str>,
    {
        let bag = Self::new();
        bag.replace(normalize_keywords(names));
        bag
    }

    /// Replace the whole list (HA catalog reset / rebuild).
    pub fn replace(&self, keywords: Vec<String>) {
        *self.inner.write().expect("keywords") = keywords;
    }

    /// Snapshot for one STT call.
    pub fn snapshot(&self) -> Vec<String> {
        self.inner.read().expect("keywords").clone()
    }

    pub fn len(&self) -> usize {
        self.inner.read().expect("keywords").len()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }
}

/// Deduplicate, trim, drop blanks / keywords that would break Whistle's newline list.
pub fn normalize_keywords<I, S>(names: I) -> Vec<String>
where
    I: IntoIterator<Item = S>,
    S: AsRef<str>,
{
    let mut set = BTreeSet::new();
    for name in names {
        let trimmed = name.as_ref().trim();
        if trimmed.is_empty() {
            continue;
        }
        // Whistle keywords are newline-separated; reject interior newlines / NULs.
        if trimmed.contains('\n') || trimmed.contains('\r') || trimmed.contains('\0') {
            continue;
        }
        set.insert(trimmed.to_string());
    }
    set.into_iter().collect()
}

/// Build keywords from HA entity friendly names (and optional area labels).
///
/// Call again whenever the HA catalog gains/loses devices or rooms.
pub fn keywords_from_ha_names<I, S>(entity_names: I, area_names: I) -> Vec<String>
where
    I: IntoIterator<Item = S>,
    S: AsRef<str>,
{
    let mut all = Vec::new();
    for name in entity_names {
        all.push(name.as_ref().to_string());
    }
    for name in area_names {
        all.push(name.as_ref().to_string());
    }
    normalize_keywords(all)
}

/// Area / room labels derived from entity friendly names when HA areas are not
/// plumbed on the catalog entity (today: name-only).
///
/// Mirrors Needle `room` alias heuristics so Whistle biases the same rooms.
pub fn area_labels_from_names<I, S>(names: I) -> Vec<String>
where
    I: IntoIterator<Item = S>,
    S: AsRef<str>,
{
    let mut set = BTreeSet::new();
    for name in names {
        for alias in room_area_aliases(name.as_ref()) {
            set.insert(alias);
        }
    }
    set.into_iter().collect()
}

/// Full STT keyword bag: HA entity names + derived area labels + core DE lemmas.
///
/// Priority when capping: core → areas → remaining entity names. Final order is
/// sorted (stable snapshots / equality).
pub fn stt_keywords_from_ha_names<I, S>(entity_names: I) -> Vec<String>
where
    I: IntoIterator<Item = S>,
    S: AsRef<str>,
{
    let entities: Vec<String> = entity_names
        .into_iter()
        .map(|s| s.as_ref().to_string())
        .collect();
    let areas = area_labels_from_names(&entities);
    let core: Vec<String> = CORE_DE_KEYWORDS.iter().map(|s| (*s).to_string()).collect();

    let mut seen = BTreeSet::new();
    let mut prioritized = Vec::new();

    let mut push_list = |items: &[String]| {
        for item in items {
            let trimmed = item.trim();
            if trimmed.is_empty()
                || trimmed.contains('\n')
                || trimmed.contains('\r')
                || trimmed.contains('\0')
            {
                continue;
            }
            if seen.insert(trimmed.to_string()) {
                prioritized.push(trimmed.to_string());
            }
        }
    };

    push_list(&core);
    push_list(&areas);
    // Entity friendly names last so a huge catalog does not crowd out bias lemmas.
    push_list(&entities);

    if prioritized.len() > KEYWORD_BAG_CAP {
        prioritized.truncate(KEYWORD_BAG_CAP);
    }
    prioritized.sort();
    prioritized
}

/// Comma-separated sample for refresh logs (first `limit` keywords).
pub fn format_keyword_sample(keywords: &[String], limit: usize) -> String {
    keywords
        .iter()
        .take(limit)
        .map(String::as_str)
        .collect::<Vec<_>>()
        .join(", ")
}

/// Known room tokens embedded in friendly names („Küchenlicht“ → „Küche“).
///
/// Longer / more specific needles run first. Bare `bad` must not fire inside
/// `Gästebad` / `Gaestebad` or Whistle + Needle both collapse to „Bad“.
fn room_area_aliases(name: &str) -> Vec<String> {
    let mut out = Vec::new();
    let trimmed = name.trim();
    if trimmed.is_empty() {
        return out;
    }
    let lower = trimmed.to_lowercase();
    for (needle, alias) in [
        ("küche", "Küche"),
        ("kueche", "Küche"),
        ("büro", "Büro"),
        ("buero", "Büro"),
        ("wohnzimmer", "Wohnzimmer"),
        ("schlafzimmer", "Schlafzimmer"),
        ("kinderzimmer", "Kinderzimmer"),
        ("gästebad", "Gästebad"),
        ("gaestebad", "Gästebad"),
        ("badezimmer", "Badezimmer"),
        ("esszimmer", "Esszimmer"),
        ("diele", "Diele"),
        ("flur", "Flur"),
        ("garage", "Garage"),
        ("keller", "Keller"),
        ("terrasse", "Terrasse"),
        ("garten", "Garten"),
    ] {
        if lower.contains(needle) {
            out.push(alias.into());
        }
    }
    // Bare Bad only when not already a Gäste-/Badezimmer compound.
    if lower.contains("bad")
        && !lower.contains("gästebad")
        && !lower.contains("gaestebad")
        && !lower.contains("badezimmer")
    {
        out.push("Bad".into());
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn normalizes_and_dedups() {
        let words = normalize_keywords([" Küche ", "Küche", "", "Rollo", "bad\nname"]);
        assert_eq!(words, vec!["Küche".to_string(), "Rollo".to_string()]);
    }

    #[test]
    fn bag_replace_is_visible() {
        let bag = KeywordBag::new();
        assert!(bag.is_empty());
        bag.replace(normalize_keywords(["Licht", "Flur"]));
        assert_eq!(bag.len(), 2);
        assert_eq!(
            bag.snapshot(),
            vec!["Flur".to_string(), "Licht".to_string()]
        );
    }

    #[test]
    fn ha_names_merge_areas() {
        let words = keywords_from_ha_names(["Licht Küche", "Rollo"], ["Küche", "Flur"]);
        assert_eq!(
            words,
            vec![
                "Flur".to_string(),
                "Küche".to_string(),
                "Licht Küche".to_string(),
                "Rollo".to_string(),
            ]
        );
    }

    #[test]
    fn area_labels_from_friendly_names() {
        let areas = area_labels_from_names(["Küchenlicht", "Rollo Büro", "Lampe"]);
        assert!(areas.contains(&"Küche".to_string()));
        assert!(areas.contains(&"Büro".to_string()));
        assert!(!areas.iter().any(|a| a == "Lampe"));
    }

    #[test]
    fn stt_bag_always_includes_core_lemmas() {
        let words = stt_keywords_from_ha_names::<_, &str>([]);
        assert!(words.contains(&"Licht".to_string()));
        assert!(words.contains(&"aus".to_string()));
        assert!(words.contains(&"ausschalten".to_string()));
        assert!(words.contains(&"einschalten".to_string()));
        assert!(words.contains(&"an".to_string()));
        assert!(words.contains(&"Küche".to_string()));
        assert!(words.contains(&"Rollo".to_string()));
        assert!(words.contains(&"Jalousie".to_string()));
        assert!(words.contains(&"öffnen".to_string()));
        assert!(words.contains(&"schließen".to_string()));
        assert!(words.contains(&"runter".to_string()));
        assert!(words.contains(&"Büro".to_string()));
        assert!(words.contains(&"Flur".to_string()));
        assert!(words.contains(&"Diele".to_string()));
        assert!(words.contains(&"Gästebad".to_string()));
        assert!(words.contains(&"Gaestebad".to_string()));
        assert!(words.contains(&"Kinderzimmer".to_string()));
        assert!(words.contains(&"Badezimmer".to_string()));
        assert!(words.contains(&"Bad".to_string()));
        assert!(words.contains(&"Esszimmer".to_string()));
        assert!(!words.contains(&"mach".to_string()));
        assert!(!words.is_empty());
    }

    #[test]
    fn stt_bag_merges_ha_and_derived_areas() {
        let words = stt_keywords_from_ha_names(["Küchenlicht", "Rollo Flur"]);
        assert!(words.contains(&"Küchenlicht".to_string()));
        assert!(words.contains(&"Rollo Flur".to_string()));
        assert!(words.contains(&"Küche".to_string()));
        assert!(words.contains(&"Flur".to_string()));
        assert!(words.contains(&"Licht".to_string()));
    }

    #[test]
    fn area_labels_prefer_gaestebad_over_bare_bad() {
        let areas = area_labels_from_names(["Licht Gästebad", "Rollo Diele"]);
        assert!(areas.contains(&"Gästebad".to_string()));
        assert!(areas.contains(&"Diele".to_string()));
        assert!(!areas.iter().any(|a| a == "Bad"));
    }

    #[test]
    fn sample_formatter_limits() {
        let words = vec!["a".into(), "b".into(), "c".into()];
        assert_eq!(format_keyword_sample(&words, 2), "a, b");
        assert_eq!(format_keyword_sample(&[], 5), "");
    }

    #[test]
    fn stt_bag_caps_near_one_hundred() {
        assert_eq!(KEYWORD_BAG_CAP, 100);
        let names: Vec<String> = (0..300)
            .map(|i| format!("Gerät Nummer {i} Langname"))
            .collect();
        let words = stt_keywords_from_ha_names(&names);
        assert!(words.len() <= KEYWORD_BAG_CAP, "len={}", words.len());
        // Core lemmas survive the cap.
        assert!(words.contains(&"Licht".to_string()));
        assert!(words.contains(&"Rollo".to_string()));
        assert!(words.contains(&"Küche".to_string()));
    }
}
