//! Whistle keyword bias from Home Assistant names, with auto-refresh.
//!
//! Plan: keywords = Raum-/Gerätenamen from HA; refresh when devices/rooms change.

use std::collections::BTreeSet;
use std::sync::{Arc, RwLock};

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
}
