//! Per-frame template. The file is not an envelope.
//!
//! Pages are `grid` or `fullscreen`. Widgets sit on the grid of the template's
//! profile (6×4 unless `profile` says otherwise). The frame draws unknown
//! `kind`s as placeholders, so validation accepts them.

use std::collections::{HashMap, HashSet};
use std::fmt;

use serde::de::{self, Deserializer, SeqAccess, Visitor};
use serde::ser::Serializer;
use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};

use crate::profile::{Profile, Profiles, RailPosition, DEFAULT_PROFILE};

/// Rail entry that opens the all-pages overview. It is not a page id.
pub const OVERVIEW_PAGE: &str = "__overview";

const DEFAULT_IDLE_S: u32 = 60;

fn default_idle_timeout() -> u32 {
    DEFAULT_IDLE_S
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum EntityRef {
    None,
    One(String),
    Many(Vec<String>),
}

impl EntityRef {
    pub fn ids(&self) -> &[String] {
        match self {
            Self::None => &[],
            Self::One(id) => std::slice::from_ref(id),
            Self::Many(ids) => ids,
        }
    }
}

impl Serialize for EntityRef {
    fn serialize<S: Serializer>(&self, serializer: S) -> Result<S::Ok, S::Error> {
        match self {
            Self::None => serializer.serialize_none(),
            Self::One(id) => serializer.serialize_str(id),
            Self::Many(ids) => ids.serialize(serializer),
        }
    }
}

impl<'de> Deserialize<'de> for EntityRef {
    fn deserialize<D: Deserializer<'de>>(deserializer: D) -> Result<Self, D::Error> {
        deserializer.deserialize_any(EntityRefVisitor)
    }
}

struct EntityRefVisitor;

impl<'de> Visitor<'de> for EntityRefVisitor {
    type Value = EntityRef;

    fn expecting(&self, formatter: &mut fmt::Formatter) -> fmt::Result {
        formatter.write_str("a string, an array of strings, or null")
    }

    fn visit_unit<E: de::Error>(self) -> Result<Self::Value, E> {
        Ok(EntityRef::None)
    }

    fn visit_none<E: de::Error>(self) -> Result<Self::Value, E> {
        Ok(EntityRef::None)
    }

    fn visit_str<E: de::Error>(self, value: &str) -> Result<Self::Value, E> {
        Ok(EntityRef::One(value.to_string()))
    }

    fn visit_seq<A: SeqAccess<'de>>(self, mut seq: A) -> Result<Self::Value, A::Error> {
        let mut ids = Vec::new();
        while let Some(id) = seq.next_element::<String>()? {
            ids.push(id);
        }
        Ok(EntityRef::Many(ids))
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum PageType {
    Grid,
    Fullscreen,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CalendarSource {
    pub id: String,
    pub label: String,
    pub entity_id: String,
    pub color: String,
    /// Page title while this calendar's filter is selected. The pill still uses `label`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub title: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Widget {
    pub id: String,
    pub kind: String,
    pub entity_id: EntityRef,
    pub col: u32,
    pub row: u32,
    pub w: u32,
    pub h: u32,
    #[serde(default, skip_serializing_if = "Map::is_empty")]
    pub options: Map<String, Value>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Page {
    pub id: String,
    pub title: String,
    #[serde(default)]
    pub hidden: bool,
    #[serde(rename = "type")]
    pub page_type: PageType,
    pub widgets: Vec<Widget>,
    #[serde(default, skip_serializing_if = "Map::is_empty")]
    pub options: Map<String, Value>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct RailItem {
    pub page: String,
    pub icon: String,
    pub label: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub position: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Idle {
    pub home_page: String,
    #[serde(default = "default_idle_timeout")]
    pub timeout_s: u32,
    /// Seconds without a touch, cue or message after which the assistant idles
    /// (`doest`, the clock big again), by day. Omitted means 120 on the frame; 0
    /// means never. Sent only to a frame that listed `rest`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub doze_s: Option<u32>,
    /// Seconds without a touch, cue or message after which the assistant falls
    /// asleep by day and the backlight dims to `sleep_brightness`. Omitted means
    /// 300 on the frame; 0 means never. Sent only to a frame that listed `rest`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub sleep_s: Option<u32>,
    /// Backlight percent while the assistant sleeps by day (1 to 100); omitted
    /// means 30. Sent only to a frame that listed `rest`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub sleep_brightness: Option<u8>,
}

/// Quiet hours: the panel sleeps from `from` to `to` (local `HH:MM`, may cross midnight).
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Quiet {
    pub from: String,
    pub to: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Night {
    pub lux_on: u32,
    pub lux_off: u32,
    pub delay_s: u32,
    /// Omitted means 22:00 to 07:00 on the frame. Sent only to a frame that listed `rest`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub quiet: Option<Box<Quiet>>,
    /// Backlight percent while the panel sleeps (1 to 100); omitted means 10.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub brightness: Option<u8>,
    /// Backlight percent while touched awake in quiet hours (1 to 100); omitted means 50.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub wake_brightness: Option<u8>,
}

/// `HH:MM` as minutes after midnight.
pub fn parse_clock_time(text: &str) -> Option<u32> {
    let (hours, minutes) = text.split_once(':')?;
    if hours.len() != 2 || minutes.len() != 2 {
        return None;
    }
    let (hours, minutes): (u32, u32) = (hours.parse().ok()?, minutes.parse().ok()?);
    (hours < 24 && minutes < 60).then_some(hours * 60 + minutes)
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct FrameTemplate {
    pub version: u32,
    pub frame_id: String,
    /// The profile whose grid `col`, `row`, `w`, and `h` are written for.
    /// Omitted means `wall-1280x800`. It is a property of the file: the hub
    /// never sends it, because a frame rejects fields it does not know.
    #[serde(default, skip_serializing)]
    pub profile: Option<String>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub calendars: Vec<CalendarSource>,
    pub pages: Vec<Page>,
    pub rail: Vec<RailItem>,
    pub idle: Idle,
    pub night: Night,
}

impl FrameTemplate {
    /// The id of the profile this template is written for.
    pub fn profile_id(&self) -> &str {
        self.profile.as_deref().unwrap_or(DEFAULT_PROFILE)
    }

    pub fn page(&self, id: &str) -> Option<&Page> {
        self.pages.iter().find(|page| page.id == id)
    }

    /// Weather entities the hub should forecast, in template order.
    pub fn weather_entity_ids(&self) -> Vec<String> {
        let mut ids = Vec::new();
        for page in &self.pages {
            for widget in &page.widgets {
                if widget.kind != "weather" {
                    continue;
                }
                if let EntityRef::One(id) = &widget.entity_id {
                    if !id.is_empty() && !ids.contains(id) {
                        ids.push(id.clone());
                    }
                }
            }
        }
        ids
    }

    /// Calendar entities from the registry. Widget entity ids are not a second source.
    pub fn calendar_entity_ids(&self) -> Vec<String> {
        let mut ids = Vec::new();
        for calendar in &self.calendars {
            if !calendar.entity_id.is_empty() && !ids.contains(&calendar.entity_id) {
                ids.push(calendar.entity_id.clone());
            }
        }
        ids
    }

    /// Entity ids this frame's live set needs (widgets, cover/climate options, calendars).
    /// Used to scope hub Snapshot / EntityDelta so panels do not receive the full HA catalog.
    pub fn live_set_entity_ids(&self) -> Vec<String> {
        let mut ids = Vec::new();
        let mut push = |id: &str| {
            if !id.is_empty() && !ids.iter().any(|have| have == id) {
                ids.push(id.to_string());
            }
        };
        for page in &self.pages {
            for widget in &page.widgets {
                for id in widget.entity_id.ids() {
                    push(id);
                }
                for key in ["cover", "climate"] {
                    if let Some(Value::String(id)) = widget.options.get(key) {
                        push(id);
                    }
                }
            }
            if let Some(Value::Array(calendars)) = page.options.get("calendars") {
                for entry in calendars {
                    if let Some(id) = entry.get("entity_id").and_then(Value::as_str) {
                        push(id);
                    }
                }
            }
        }
        for id in self.calendar_entity_ids() {
            push(&id);
        }
        ids
    }

    /// Geometry on the template's own profile, identity, and references.
    pub fn validate(&self) -> Result<(), String> {
        let profile = Profiles::builtin()
            .get(self.profile_id())
            .ok_or_else(|| format!("unknown profile {}", self.profile_id()))?;
        self.validate_in(profile)
    }

    /// Geometry on `profile`, identity, and references. Unknown widget kinds
    /// are allowed. Which profile the template is written for is not checked
    /// here; compare [`FrameTemplate::profile_id`] with the frame's profile.
    pub fn validate_in(&self, profile: &Profile) -> Result<(), String> {
        if self.version != 1 {
            return Err(format!("unsupported template version {}", self.version));
        }
        nonempty("frame_id", &self.frame_id)?;
        if self.pages.is_empty() {
            return Err("template has no pages".to_string());
        }

        let mut page_ids = HashSet::new();
        let mut pages = HashMap::new();
        for page in &self.pages {
            nonempty("page.id", &page.id)?;
            nonempty("page.title", &page.title)?;
            if !page_ids.insert(page.id.as_str()) {
                return Err(format!("duplicate page id {}", page.id));
            }
            pages.insert(page.id.as_str(), page);
            validate_widgets(page, profile)?;
        }

        let mut calendar_ids = HashSet::new();
        for calendar in &self.calendars {
            nonempty("calendar.id", &calendar.id)?;
            nonempty("calendar.label", &calendar.label)?;
            nonempty("calendar.entity_id", &calendar.entity_id)?;
            nonempty("calendar.color", &calendar.color)?;
            if calendar.title.as_deref().is_some_and(str::is_empty) {
                return Err(format!("calendar {} has an empty title", calendar.id));
            }
            if !calendar_ids.insert(calendar.id.as_str()) {
                return Err(format!("duplicate calendar id {}", calendar.id));
            }
        }
        for page in &self.pages {
            for widget in &page.widgets {
                check_calendar_refs(&page.id, &widget.id, &widget.options, &calendar_ids)?;
            }
        }

        if profile.rail.position == RailPosition::None && !self.rail.is_empty() {
            return Err(format!("profile {} has no rail", profile.id));
        }
        validate_rail(&self.rail, &pages)?;

        if !page_ids.contains(self.idle.home_page.as_str()) {
            return Err(format!(
                "idle home_page {} is not a page",
                self.idle.home_page
            ));
        }
        if self.idle.timeout_s == 0 {
            return Err("idle timeout_s must be at least 1".to_string());
        }
        if self.night.lux_on >= self.night.lux_off {
            return Err("night lux_on must be below lux_off".to_string());
        }
        if let Some(quiet) = &self.night.quiet {
            let (from, to) = (parse_clock_time(&quiet.from), parse_clock_time(&quiet.to));
            match (from, to) {
                (Some(from), Some(to)) if from != to => {}
                (Some(_), Some(_)) => return Err("night quiet from and to must differ".to_string()),
                _ => return Err("night quiet from and to must be HH:MM".to_string()),
            }
        }
        for (name, value) in [
            ("brightness", self.night.brightness),
            ("wake_brightness", self.night.wake_brightness),
        ] {
            if matches!(value, Some(0) | Some(101..)) {
                return Err(format!("night {name} must be 1 to 100"));
            }
        }
        if matches!(self.idle.sleep_brightness, Some(0) | Some(101..)) {
            return Err("idle sleep_brightness must be 1 to 100".to_string());
        }
        if let (Some(doze), Some(sleep)) = (self.idle.doze_s, self.idle.sleep_s) {
            if doze > 0 && sleep > 0 && sleep <= doze {
                return Err("idle sleep_s must be above doze_s".to_string());
            }
        }
        Ok(())
    }

    /// The template without what only a frame that listed `rest` can read.
    pub fn without_rest(&self) -> FrameTemplate {
        let mut template = self.clone();
        template.idle.doze_s = None;
        template.idle.sleep_s = None;
        template.idle.sleep_brightness = None;
        template.night.quiet = None;
        template.night.brightness = None;
        template.night.wake_brightness = None;
        template
    }
}

fn validate_widgets(page: &Page, profile: &Profile) -> Result<(), String> {
    let allowed = profile.allowed_sizes();
    let mut ids = HashSet::new();
    for widget in &page.widgets {
        nonempty("widget.id", &widget.id)?;
        nonempty("widget.kind", &widget.kind)?;
        if !ids.insert(widget.id.as_str()) {
            return Err(format!(
                "duplicate widget id {} on page {}",
                widget.id, page.id
            ));
        }
        for entity in widget.entity_id.ids() {
            if entity.is_empty() {
                return Err(format!(
                    "widget {} on page {} has an empty entity_id",
                    widget.id, page.id
                ));
            }
        }
        if matches!(&widget.entity_id, EntityRef::Many(ids) if ids.is_empty()) {
            return Err(format!(
                "widget {} on page {} has an empty entity_id list",
                widget.id, page.id
            ));
        }
        if !allowed.contains(&(widget.w, widget.h)) {
            let list: Vec<String> = allowed.iter().map(|(w, h)| format!("{w}x{h}")).collect();
            return Err(format!(
                "widget {} on page {} has size {}x{} (allowed on {}: {})",
                widget.id,
                page.id,
                widget.w,
                widget.h,
                profile.id,
                list.join(", ")
            ));
        }
        if widget.col.saturating_add(widget.w) > profile.grid.cols
            || widget.row.saturating_add(widget.h) > profile.grid.rows
        {
            return Err(format!(
                "widget {} on page {} is outside the {}x{} grid of {}",
                widget.id, page.id, profile.grid.cols, profile.grid.rows, profile.id
            ));
        }
    }
    for (index, widget) in page.widgets.iter().enumerate() {
        for other in page.widgets.iter().skip(index + 1) {
            if overlaps(widget, other) {
                return Err(format!(
                    "widgets {} and {} overlap on page {}",
                    widget.id, other.id, page.id
                ));
            }
        }
    }
    Ok(())
}

fn overlaps(a: &Widget, b: &Widget) -> bool {
    a.col < b.col + b.w && b.col < a.col + a.w && a.row < b.row + b.h && b.row < a.row + a.h
}

fn check_calendar_refs(
    page: &str,
    widget: &str,
    options: &Map<String, Value>,
    registry: &HashSet<&str>,
) -> Result<(), String> {
    let Some(value) = options.get("calendars") else {
        return Ok(());
    };
    let Some(items) = value.as_array() else {
        return Err(format!(
            "widget {widget} on page {page} options.calendars must be an array of ids"
        ));
    };
    for item in items {
        let Some(id) = item.as_str() else {
            return Err(format!(
                "widget {widget} on page {page} options.calendars must be an array of ids"
            ));
        };
        if !registry.contains(id) {
            return Err(format!(
                "widget {widget} on page {page} references unknown calendar {id}"
            ));
        }
    }
    Ok(())
}

fn validate_rail(rail: &[RailItem], pages: &HashMap<&str, &Page>) -> Result<(), String> {
    let mut seen = HashSet::new();
    let mut bottoms = 0u32;
    for item in rail {
        nonempty("rail.page", &item.page)?;
        nonempty("rail.icon", &item.icon)?;
        nonempty("rail.label", &item.label)?;
        if !seen.insert(item.page.as_str()) {
            return Err(format!("duplicate rail entry {}", item.page));
        }
        match item.position.as_deref() {
            None => {}
            Some("bottom") => bottoms += 1,
            Some(other) => return Err(format!("unknown rail position {other}")),
        }
        if item.page == OVERVIEW_PAGE {
            if item.position.as_deref() != Some("bottom") {
                return Err("overview rail item must use position bottom".to_string());
            }
            continue;
        }
        if item.position.as_deref() == Some("bottom") {
            return Err("only the overview rail item can use position bottom".to_string());
        }
        let Some(page) = pages.get(item.page.as_str()) else {
            return Err(format!("rail entry {} is not a page", item.page));
        };
        if page.hidden {
            return Err(format!("hidden page {} is listed on the rail", item.page));
        }
    }
    if bottoms > 1 {
        return Err("only one rail item can use position bottom".to_string());
    }
    Ok(())
}

fn nonempty(field: &str, value: &str) -> Result<(), String> {
    if value.is_empty() {
        Err(format!("{field} is empty"))
    } else {
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;
    use std::path::PathBuf;

    fn templates_dir() -> PathBuf {
        PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../../protocol/templates")
    }

    fn load(name: &str) -> FrameTemplate {
        let text = fs::read_to_string(templates_dir().join(name)).unwrap();
        let template: FrameTemplate = serde_json::from_str(&text).unwrap();
        template.validate().unwrap();
        template
    }

    fn widget(id: &str, col: u32, row: u32, w: u32, h: u32) -> Widget {
        Widget {
            id: id.to_string(),
            kind: "light".to_string(),
            entity_id: EntityRef::One(format!("light.{id}")),
            col,
            row,
            w,
            h,
            options: Map::new(),
        }
    }

    fn page(widgets: Vec<Widget>) -> FrameTemplate {
        FrameTemplate {
            version: 1,
            frame_id: "demo".to_string(),
            profile: None,
            calendars: Vec::new(),
            pages: vec![Page {
                id: "home".to_string(),
                title: "Home".to_string(),
                hidden: false,
                page_type: PageType::Grid,
                widgets,
                options: Map::new(),
            }],
            rail: vec![RailItem {
                page: "home".to_string(),
                icon: "house".to_string(),
                label: "Home".to_string(),
                position: None,
            }],
            idle: Idle {
                home_page: "home".to_string(),
                timeout_s: 60,
                doze_s: None,
                sleep_s: None,
                sleep_brightness: None,
            },
            night: Night {
                lux_on: 3,
                lux_off: 12,
                delay_s: 30,
                quiet: None,
                brightness: None,
                wake_brightness: None,
            },
        }
    }

    #[test]
    fn kueche_flur_and_home_templates_validate() {
        let family = load("kueche-flur.json");
        assert_eq!(family.frame_id, "kueche-flur");
        assert_eq!(family.pages.len(), 5);
        assert!(family
            .pages
            .iter()
            .any(|page| page.hidden && page.id == "diagnose"));
        assert_eq!(family.idle.timeout_s, 60);
        assert_eq!(family.calendars.len(), 3);
        assert_eq!(
            family.weather_entity_ids(),
            vec!["weather.forecast_home".to_string()]
        );
        assert!(family
            .calendar_entity_ids()
            .contains(&"calendar.martina_arbeit".to_string()));
        let live = family.live_set_entity_ids();
        assert!(
            live.iter().any(|id| id.starts_with("light.")),
            "expected light entities in live set"
        );
        assert!(
            live.len() < 80,
            "live set should be template-sized, got {}",
            live.len()
        );
        let wall = load("wand-7zoll-hochkant.json");
        let wall_live = wall.live_set_entity_ids();
        assert!(wall_live.contains(&"light.flur".to_string()));
        assert!(wall_live.contains(&"cover.flur".to_string()));
        assert!(wall_live.contains(&"climate.zuhause_zone_1_circuit_0_climate".to_string()));
        assert_eq!(wall_live.len(), 22);
        let home = family.page("home").unwrap();
        let habitat = home
            .widgets
            .iter()
            .find(|widget| widget.id == "assistent")
            .unwrap();
        assert_eq!(habitat.kind, "assistant");
        assert_eq!(
            (habitat.col, habitat.row, habitat.w, habitat.h),
            (0, 0, 4, 2)
        );
        assert_eq!(
            habitat
                .options
                .get("clock")
                .and_then(serde_json::Value::as_str),
            Some("auto")
        );
        assert!(home.widgets.iter().any(|widget| widget.kind == "room"));
        assert_eq!(
            home.widgets
                .iter()
                .filter(|widget| widget.kind == "room")
                .count(),
            6
        );
        assert!(home.widgets.iter().any(|widget| widget.kind == "scene"));
        assert!(home.widgets.iter().all(|widget| widget.kind != "scene_bar"));
        let weather = home
            .widgets
            .iter()
            .find(|widget| widget.id == "wetter")
            .unwrap();
        assert_eq!(
            (weather.col, weather.row, weather.w, weather.h),
            (4, 0, 2, 2)
        );
        assert!(family
            .pages
            .iter()
            .flat_map(|page| page.widgets.iter())
            .all(|widget| widget.kind != "climate"));
        assert!(family.page("raeume").is_some());
        assert_eq!(
            family
                .calendars
                .iter()
                .find(|source| source.id == "martina")
                .unwrap()
                .color,
            "martina"
        );
        let morning = home
            .widgets
            .iter()
            .find(|widget| widget.id == "sz_morgen")
            .unwrap();
        assert_eq!(
            morning
                .options
                .get("label")
                .and_then(serde_json::Value::as_str),
            Some("Guten Morgen")
        );
        assert_eq!(
            weather
                .options
                .get("climate")
                .and_then(serde_json::Value::as_str),
            Some("climate.zuhause_zone_1_circuit_0_climate")
        );

        let sample = load("home.json");
        assert_eq!(sample.frame_id, "fernanzeiger-flur-eg");
        assert!(sample.pages.iter().any(|page| page.widgets.is_empty()));
    }

    #[test]
    fn wand_7zoll_hochkant_eg_template_validates() {
        let wall = load("wand-7zoll-hochkant.json");
        assert_eq!(wall.frame_id, "wand-7zoll-hochkant");
        assert_eq!(wall.profile_id(), "wall-600x1024");
        let home = wall.page("home").unwrap();
        let habitat = home
            .widgets
            .iter()
            .find(|widget| widget.id == "assistent")
            .unwrap();
        assert_eq!(
            (habitat.col, habitat.row, habitat.w, habitat.h),
            (0, 0, 3, 2)
        );
        assert_eq!(
            home.widgets
                .iter()
                .filter(|widget| widget.kind == "room")
                .count(),
            6
        );
        assert!(home.widgets.iter().any(|widget| widget.kind == "weather"));
        assert!(home.widgets.iter().any(|widget| widget.kind == "calendar"));
        assert!(home.widgets.iter().all(|widget| widget.kind != "scene_bar"));
        let raeume = wall.page("raeume").unwrap();
        assert_eq!(
            raeume
                .widgets
                .iter()
                .filter(|widget| widget.kind == "scene")
                .count(),
            5
        );
        assert!(wall.page("kalender").is_some());
        assert!(wall
            .pages
            .iter()
            .any(|page| page.hidden && page.id == "diagnose"));
    }

    #[test]
    fn rest_settings_are_checked_and_stripped_for_a_frame_that_did_not_ask() {
        let mut template = load("kueche-flur.json");
        template.idle.doze_s = Some(90);
        template.idle.sleep_s = Some(240);
        template.idle.sleep_brightness = Some(25);
        template.night.quiet = Some(Box::new(Quiet {
            from: "22:30".to_string(),
            to: "06:45".to_string(),
        }));
        template.night.brightness = Some(8);
        template.night.wake_brightness = Some(60);
        template
            .validate_in(Profiles::builtin().default_profile())
            .unwrap();
        let json = serde_json::to_value(&template).unwrap();
        assert_eq!(json["idle"]["doze_s"], 90);
        assert_eq!(json["idle"]["sleep_s"], 240);
        assert_eq!(json["idle"]["sleep_brightness"], 25);
        assert_eq!(json["night"]["quiet"]["from"], "22:30");
        assert_eq!(json["night"]["brightness"], 8);
        let plain = serde_json::to_value(template.without_rest()).unwrap();
        for key in ["doze_s", "sleep_s", "sleep_brightness"] {
            assert!(plain["idle"].get(key).is_none(), "{key}");
        }
        for key in ["quiet", "brightness", "wake_brightness"] {
            assert!(plain["night"].get(key).is_none(), "{key}");
        }
        // Without the settings the serialised template is what it was before.
        let before = load("kueche-flur.json");
        assert_eq!(
            serde_json::to_value(&before).unwrap(),
            serde_json::to_value(before.without_rest()).unwrap()
        );
        let default = Profiles::builtin().default_profile();
        let mut bad = template.clone();
        bad.night.quiet = Some(Box::new(Quiet {
            from: "25:00".to_string(),
            to: "07:00".to_string(),
        }));
        assert!(bad.validate_in(default).unwrap_err().contains("HH:MM"));
        bad.night.quiet = Some(Box::new(Quiet {
            from: "22:00".to_string(),
            to: "22:00".to_string(),
        }));
        assert!(bad.validate_in(default).unwrap_err().contains("differ"));
        bad.night.quiet = Some(Box::new(Quiet {
            from: "9:00".to_string(),
            to: "07:00".to_string(),
        }));
        assert!(bad.validate_in(default).unwrap_err().contains("HH:MM"));
        let mut bad = template.clone();
        bad.night.brightness = Some(0);
        assert!(bad.validate_in(default).unwrap_err().contains("brightness"));
        bad.night.brightness = Some(8);
        bad.night.wake_brightness = Some(101);
        assert!(bad
            .validate_in(default)
            .unwrap_err()
            .contains("wake_brightness"));
        let mut bad = template.clone();
        bad.idle.sleep_brightness = Some(0);
        assert!(bad
            .validate_in(default)
            .unwrap_err()
            .contains("sleep_brightness"));
        bad.idle.sleep_brightness = Some(101);
        assert!(bad
            .validate_in(default)
            .unwrap_err()
            .contains("sleep_brightness"));
        let mut bad = template.clone();
        bad.idle.sleep_s = Some(90);
        assert!(bad
            .validate_in(default)
            .unwrap_err()
            .contains("above doze_s"));
        // Either may be 0 (never), and sleeping may stand alone.
        let mut fine = template.clone();
        fine.idle.doze_s = Some(0);
        fine.idle.sleep_s = Some(60);
        fine.validate_in(default).unwrap();
        fine.idle.doze_s = Some(60);
        fine.idle.sleep_s = Some(0);
        fine.validate_in(default).unwrap();
    }

    #[test]
    fn the_seven_inch_wall_template_fills_the_five_by_three_grid() {
        let template = load("wand-7zoll.json");
        assert_eq!(template.profile_id(), "wall-1024x600");
        let home = template.page("home").unwrap();
        let cells: Vec<(&str, u32, u32, u32, u32)> = home
            .widgets
            .iter()
            .map(|w| (w.id.as_str(), w.col, w.row, w.w, w.h))
            .collect();
        assert_eq!(
            cells,
            [
                ("assistent", 0, 0, 4, 2),
                ("licht_gruppe_1", 4, 0, 1, 1),
                ("licht_gruppe_2", 4, 1, 1, 1),
                ("szenen", 0, 2, 5, 1),
            ]
        );
        let bar = home.widgets.iter().find(|w| w.id == "szenen").unwrap();
        assert_eq!(bar.kind, "scene_bar");
        assert_eq!(bar.entity_id.ids().len(), 5);

        // The five-wide bar exists on this grid only; the 6x4 grid has no 5x1.
        let default = Profiles::builtin().default_profile();
        assert!(template
            .validate_in(default)
            .unwrap_err()
            .contains("size 5x1"));
    }

    #[test]
    fn every_example_template_validates() {
        let mut seen = 0;
        for entry in fs::read_dir(templates_dir()).unwrap() {
            let path = entry.unwrap().path();
            if path.extension().is_none_or(|ext| ext != "json") {
                continue;
            }
            let text = fs::read_to_string(&path).unwrap();
            let template: FrameTemplate = serde_json::from_str(&text)
                .unwrap_or_else(|err| panic!("{}: {err}", path.display()));
            template
                .validate()
                .unwrap_or_else(|err| panic!("{}: {err}", path.display()));
            seen += 1;
        }
        assert!(seen >= 3, "found {seen} example templates");
    }

    #[test]
    fn unknown_widget_kind_is_valid() {
        let mut template = page(vec![widget("a", 0, 0, 1, 1)]);
        template.pages[0].widgets[0].kind = "not-a-real-widget".to_string();
        assert!(template.validate().is_ok());
    }

    #[test]
    fn overlap_out_of_bounds_and_bad_size_fail() {
        let overlap = page(vec![widget("a", 0, 0, 2, 1), widget("b", 1, 0, 1, 1)]);
        assert!(overlap.validate().unwrap_err().contains("overlap"));

        let outside = page(vec![widget("a", 5, 0, 2, 1)]);
        assert!(outside.validate().unwrap_err().contains("outside"));

        let size = page(vec![widget("a", 0, 0, 3, 1)]);
        assert!(size.validate().unwrap_err().contains("size"));
    }

    #[test]
    fn documented_spans_fit_the_grid() {
        for profile in Profiles::builtin().iter() {
            for (w, h) in profile.allowed_sizes() {
                let template = page(vec![widget("a", 0, 0, w, h)]);
                assert!(
                    template.validate_in(profile).is_ok(),
                    "{w}x{h} on {}",
                    profile.id
                );
            }
        }
    }

    fn seven_inch() -> &'static Profile {
        Profiles::builtin().get("wall-1024x600").unwrap()
    }

    #[test]
    fn a_template_without_a_profile_is_written_for_the_default() {
        let template = page(vec![]);
        assert_eq!(template.profile_id(), DEFAULT_PROFILE);
        assert!(template.validate().is_ok());
    }

    #[test]
    fn the_profile_is_read_from_the_file_and_never_sent() {
        let parsed: FrameTemplate = serde_json::from_str(
            r#"{
                "version": 1,
                "frame_id": "demo",
                "profile": "wall-1024x600",
                "pages": [{"id": "home", "title": "Home", "type": "grid", "widgets": []}],
                "rail": [],
                "idle": {"home_page": "home"},
                "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30}
            }"#,
        )
        .unwrap();
        assert_eq!(parsed.profile_id(), "wall-1024x600");
        assert!(parsed.validate().is_ok());
        let sent = serde_json::to_value(&parsed).unwrap();
        assert!(sent.get("profile").is_none(), "{sent}");
    }

    #[test]
    fn an_unknown_profile_fails() {
        let mut template = page(vec![]);
        template.profile = Some("wall-800x480".to_string());
        assert!(template
            .validate()
            .unwrap_err()
            .contains("unknown profile wall-800x480"));
    }

    #[test]
    fn the_grid_is_the_grid_of_the_profile() {
        let profile = seven_inch();

        let fits = page(vec![widget("a", 3, 2, 2, 1)]);
        assert!(fits.validate_in(profile).is_ok());

        let sixth_column = page(vec![widget("a", 5, 0, 1, 1)]);
        assert!(sixth_column
            .validate_in(profile)
            .unwrap_err()
            .contains("outside the 5x3 grid of wall-1024x600"));
        assert!(sixth_column.validate().is_ok());

        let fourth_row = page(vec![widget("a", 0, 3, 1, 1)]);
        assert!(fourth_row
            .validate_in(profile)
            .unwrap_err()
            .contains("outside"));
    }

    #[test]
    fn the_full_width_bar_is_as_wide_as_the_profile() {
        let profile = seven_inch();
        let bar = page(vec![widget("a", 0, 0, 5, 1)]);
        assert!(bar.validate_in(profile).is_ok());

        let six_wide = page(vec![widget("a", 0, 0, 6, 1)]);
        let err = six_wide.validate_in(profile).unwrap_err();
        assert!(err.contains("size 6x1"), "{err}");
        assert!(err.contains("5x1"), "{err}");
    }

    #[test]
    fn a_profile_without_a_rail_takes_no_rail_items() {
        let mut profile = Profiles::builtin().default_profile().clone();
        profile.id = "satellite-test".to_string();
        profile.rail = crate::profile::Rail {
            position: RailPosition::None,
            size: 0,
            item: 0,
        };
        profile.margin.x = 72;
        profile.validate().unwrap();

        let with_rail = page(vec![]);
        assert!(with_rail
            .validate_in(&profile)
            .unwrap_err()
            .contains("has no rail"));

        let mut without = page(vec![]);
        without.rail.clear();
        assert!(without.validate_in(&profile).is_ok());
    }

    #[test]
    fn the_same_widget_id_may_repeat_on_another_page() {
        let mut template = page(vec![widget("t", 0, 0, 2, 1)]);
        template.pages.push(Page {
            id: "licht".to_string(),
            title: "Licht".to_string(),
            hidden: false,
            page_type: PageType::Grid,
            widgets: vec![widget("t", 0, 0, 2, 1)],
            options: Map::new(),
        });
        assert!(template.validate().is_ok());
    }

    #[test]
    fn missing_idle_timeout_defaults_to_60() {
        let parsed: FrameTemplate = serde_json::from_str(
            r#"{
                "version": 1,
                "frame_id": "demo",
                "pages": [{"id": "home", "title": "Home", "type": "grid", "widgets": []}],
                "rail": [],
                "idle": {"home_page": "home"},
                "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30}
            }"#,
        )
        .unwrap();
        assert_eq!(parsed.idle.timeout_s, 60);
        assert!(parsed.validate().is_ok());
    }

    #[test]
    fn a_hidden_rail_page_and_a_bad_calendar_ref_fail() {
        let mut template = page(vec![]);
        template.pages[0].hidden = true;
        assert!(template.validate().unwrap_err().contains("hidden"));

        let mut template = page(vec![widget("a", 0, 0, 1, 1)]);
        template.pages[0].widgets[0]
            .options
            .insert("calendars".to_string(), serde_json::json!(["missing"]));
        assert!(template
            .validate()
            .unwrap_err()
            .contains("unknown calendar"));
    }
}
