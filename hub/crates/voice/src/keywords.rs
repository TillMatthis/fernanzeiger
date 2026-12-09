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
    "mach",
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
    "Bad",
    "Badezimmer",
    "Esszimmer",
    "Schlafzimmer",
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
    stt_keywords_from_ha_catalog(HaCatalogLabels {
        entity_names: entity_names
            .into_iter()
            .map(|s| s.as_ref().to_string())
            .collect(),
        area_labels: Vec::new(),
        entity_aliases: Vec::new(),
    })
}

/// Everything the STT keyword bag is built from: HA entity friendly names plus
/// the labels of the HA area / entity registries (area names, area aliases,
/// Assist entity aliases) of *this* house.
#[derive(Debug, Clone, Default)]
pub struct HaCatalogLabels {
    pub entity_names: Vec<String>,
    /// Registry area names + area aliases. Preferred over name heuristics.
    pub area_labels: Vec<String>,
    /// Assist aliases of individual entities.
    pub entity_aliases: Vec<String>,
}

/// Full STT keyword bag from the HA catalog and registries.
///
/// Priority when capping: core lemmas → registry area labels → entity aliases →
/// area labels derived from entity names (fallback when registries are empty) →
/// remaining entity names. Real registry areas win over substring heuristics;
/// final order is sorted (stable snapshots / equality).
pub fn stt_keywords_from_ha_catalog(catalog: HaCatalogLabels) -> Vec<String> {
    let entities = catalog.entity_names;
    let derived_areas = area_labels_from_names(&entities);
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
    push_list(&catalog.area_labels);
    push_list(&catalog.entity_aliases);
    push_list(&derived_areas);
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
        ("bad", "Bad"),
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
        assert!(words.contains(&"Badezimmer".to_string()));
        assert!(words.contains(&"Bad".to_string()));
        assert!(words.contains(&"Esszimmer".to_string()));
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
    fn sample_formatter_limits() {
        let words = vec!["a".into(), "b".into(), "c".into()];
        assert_eq!(format_keyword_sample(&words, 2), "a, b");
        assert_eq!(format_keyword_sample(&[], 5), "");
    }

    #[test]
    fn catalog_bag_prefers_registry_areas_over_name_heuristics() {
        // Invented house: an uncommon room name that no name heuristic knows.
        let catalog = HaCatalogLabels {
            entity_names: vec!["Licht Speisekammer".to_string()],
            area_labels: vec!["Speisekammer".to_string(), "Vorratskammer".to_string()],
            entity_aliases: vec!["Speisenlicht".to_string()],
        };
        let words = stt_keywords_from_ha_catalog(catalog);
        assert!(words.contains(&"Speisekammer".to_string()));
        assert!(words.contains(&"Vorratskammer".to_string()));
        assert!(words.contains(&"Speisenlicht".to_string()));
        assert!(words.contains(&"Licht Speisekammer".to_string()));
        assert!(words.contains(&"Licht".to_string()));
    }

    #[test]
    fn catalog_bag_keeps_derived_areas_as_fallback_when_registry_is_empty() {
        let catalog = HaCatalogLabels {
            entity_names: vec!["Küchenlicht".to_string()],
            ..Default::default()
        };
        let words = stt_keywords_from_ha_catalog(catalog);
        assert!(words.contains(&"Küche".to_string()));
        assert!(words.contains(&"Küchenlicht".to_string()));
    }

    #[test]
    fn catalog_bag_priority_order_survives_the_cap() {
        // 300 entity names: core lemmas, registry areas and aliases must survive.
        let names: Vec<String> = (0..300)
            .map(|i| format!("Gerät Nummer {i} Langname"))
            .collect();
        let catalog = HaCatalogLabels {
            entity_names: names,
            area_labels: vec!["Wintergarten".to_string()],
            entity_aliases: vec!["Orangerie".to_string()],
        };
        let words = stt_keywords_from_ha_catalog(catalog);
        assert!(words.len() <= KEYWORD_BAG_CAP, "len={}", words.len());
        assert!(words.contains(&"Licht".to_string()));
        assert!(words.contains(&"Wintergarten".to_string()));
        assert!(words.contains(&"Orangerie".to_string()));
        // A derived-from-names area label ranks below registry labels but still
        // beats entity names when the registry is thin.
        let with_derived = stt_keywords_from_ha_catalog(HaCatalogLabels {
            entity_names: vec!["Küchenlicht".to_string()],
            area_labels: vec!["Wintergarten".to_string()],
            entity_aliases: Vec::new(),
        });
        assert!(with_derived.contains(&"Küche".to_string()));
        assert!(with_derived.contains(&"Wintergarten".to_string()));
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
