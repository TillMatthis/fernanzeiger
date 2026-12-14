//! Templates the hub sends in `config`.
//!
//! A file is the template object, not an envelope and not the old tile list.
//! See `protocol/README.md`. A template is written for one profile and, in a
//! directory, for one frame.

use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::Arc;

use fernanzeiger_proto::{
    Config, FrameTemplate, Hello, NightMode, Profiles, FEATURE_LAYOUT_PROFILE, FEATURE_REST,
};

pub fn empty_layout() -> Config {
    Config {
        night_mode: NightMode::Auto,
        profile: None,
        template: None,
    }
}

/// Read a template file and wrap it in `config` with `night_mode` `auto`. The
/// geometry is checked against the profile the file names.
pub fn load_template(path: &Path) -> Result<Config, String> {
    let text = fs::read_to_string(path).map_err(|err| err.to_string())?;
    parse_template(&text)
}

/// The same as [`load_template`] for the text of a file.
pub fn parse_template(text: &str) -> Result<Config, String> {
    let template: FrameTemplate = serde_json::from_str(text).map_err(|err| err.to_string())?;
    template.validate()?;
    Ok(Config {
        night_mode: NightMode::Auto,
        profile: None,
        template: Some(template),
    })
}

/// What [`load_templates`] found in a directory.
#[derive(Debug, Default)]
pub struct LoadedTemplates {
    /// Valid templates by `frame_id`.
    pub frames: BTreeMap<String, Config>,
    /// Files that were left out, with the reason.
    pub skipped: Vec<(PathBuf, String)>,
}

/// Read `<frame_id>.json` for every frame in `dir`. A file that does not parse,
/// does not fit its profile, or is named for another frame is skipped and
/// reported; the rest still load. Files that do not end in `.json` are ignored.
pub fn load_templates(dir: &Path) -> Result<LoadedTemplates, String> {
    let mut paths: Vec<PathBuf> = fs::read_dir(dir)
        .map_err(|err| format!("{}: {err}", dir.display()))?
        .filter_map(|entry| entry.ok().map(|entry| entry.path()))
        .filter(|path| path.extension().is_some_and(|ext| ext == "json") && path.is_file())
        .collect();
    paths.sort();

    let mut loaded = LoadedTemplates::default();
    for path in paths {
        let config = match load_template(&path) {
            Ok(config) => config,
            Err(err) => {
                loaded.skipped.push((path, err));
                continue;
            }
        };
        let frame_id = config
            .template
            .as_ref()
            .map(|template| template.frame_id.clone())
            .unwrap_or_default();
        let stem = path
            .file_stem()
            .and_then(|stem| stem.to_str())
            .unwrap_or_default();
        if stem != frame_id {
            loaded.skipped.push((
                path.clone(),
                format!("the file is named {stem} but the template is for frame {frame_id}"),
            ));
            continue;
        }
        loaded.frames.insert(frame_id, config);
    }
    Ok(loaded)
}

/// The templates of a hub: one per frame, and the one every other frame gets.
///
/// Shared behind a lock so the API can validate, store, and distribute a new
/// template while frames are connected.
#[derive(Debug, Clone)]
pub struct Layouts {
    inner: Arc<std::sync::RwLock<Inner>>,
}

#[derive(Debug)]
struct Inner {
    fallback: Config,
    frames: BTreeMap<String, Config>,
}

impl Layouts {
    pub fn new(fallback: Config, frames: BTreeMap<String, Config>) -> Self {
        Self {
            inner: Arc::new(std::sync::RwLock::new(Inner { fallback, frames })),
        }
    }

    /// One template for every frame, as before per-frame templates.
    pub fn single(config: Config) -> Self {
        Self::new(config, BTreeMap::new())
    }

    pub fn frame_ids(&self) -> Vec<String> {
        self.inner
            .read()
            .expect("layouts")
            .frames
            .keys()
            .cloned()
            .collect()
    }

    /// The fallback and the per-frame templates, for listing over the API.
    pub fn list_all(&self) -> (Config, BTreeMap<String, Config>) {
        let inner = self.inner.read().expect("layouts");
        (inner.fallback.clone(), inner.frames.clone())
    }

    /// The template stored for one frame, if any.
    pub fn get_frame(&self, frame_id: &str) -> Option<Config> {
        self.inner
            .read()
            .expect("layouts")
            .frames
            .get(frame_id)
            .cloned()
    }

    /// Store or replace the template of one frame (already validated).
    pub fn set_frame(&self, frame_id: String, config: Config) {
        self.inner
            .write()
            .expect("layouts")
            .frames
            .insert(frame_id, config);
    }

    /// Remove a per-frame template so the frame falls back. `false` when none was stored.
    pub fn remove_frame(&self, frame_id: &str) -> bool {
        self.inner
            .write()
            .expect("layouts")
            .frames
            .remove(frame_id)
            .is_some()
    }

    fn templates(&self) -> Vec<FrameTemplate> {
        let inner = self.inner.read().expect("layouts");
        inner
            .frames
            .values()
            .chain(std::iter::once(&inner.fallback))
            .filter_map(|config| config.template.clone())
            .collect()
    }

    /// Weather entities to forecast, over every template.
    pub(crate) fn weather_entity_ids(&self) -> Vec<String> {
        let ids: BTreeSet<String> = self
            .templates()
            .iter()
            .flat_map(FrameTemplate::weather_entity_ids)
            .collect();
        ids.into_iter().collect()
    }

    /// Calendar entities to poll, over every template.
    pub(crate) fn calendar_entity_ids(&self) -> Vec<String> {
        let ids: BTreeSet<String> = self
            .templates()
            .iter()
            .flat_map(FrameTemplate::calendar_entity_ids)
            .collect();
        ids.into_iter().collect()
    }

    /// The `config` for a frame that just said hello: its own template, else
    /// the fallback. A template written for another profile than the frame's
    /// is not sent, so a frame keeps the template it cached.
    ///
    /// The profile id goes into `profile` only for a frame that listed
    /// `layout_profile`: the frame parser rejects fields it does not know.
    pub(crate) fn config_for(&self, hello: &Hello) -> Config {
        let (frame_id, width, height) = (
            hello.frame_id.as_str(),
            hello.screen.width,
            hello.screen.height,
        );
        let profiles = Profiles::builtin();
        let profile = profiles.for_screen(width, height);
        if profiles.for_exact_screen(width, height).is_none() {
            eprintln!(
                "frame {frame_id} has the screen {width}x{height}, which has no profile; using {}",
                profile.id
            );
        }
        let stored = {
            let inner = self.inner.read().expect("layouts");
            inner
                .frames
                .get(frame_id)
                .unwrap_or(&inner.fallback)
                .clone()
        };
        let mut config = match &stored.template {
            Some(template) if template.profile_id() != profile.id => {
                eprintln!(
                    "frame {frame_id} is {} ({width}x{height}), but its template is written for {}; sending no template",
                    profile.id,
                    template.profile_id()
                );
                empty_layout()
            }
            _ => stored.clone(),
        };
        if hello.has_feature(FEATURE_LAYOUT_PROFILE) {
            config.profile = Some(profile.id.to_string());
        }
        // The frame parser rejects fields it does not know: the rest settings go only to a
        // frame that listed `rest`.
        if !hello.has_feature(FEATURE_REST) {
            config.template = config.template.as_ref().map(FrameTemplate::without_rest);
        }
        config
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use fernanzeiger_proto::Screen;

    fn hello(frame_id: &str, width: u32, height: u32, features: &[&str]) -> Hello {
        Hello {
            frame_id: frame_id.to_string(),
            app_version: "0.1.0".to_string(),
            protocol_version: 1,
            screen: Screen { width, height },
            features: features.iter().map(|name| (*name).to_string()).collect(),
            token: None,
            pair: false,
        }
    }

    fn templates_dir() -> PathBuf {
        PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../../protocol/templates")
    }

    #[test]
    fn the_family_template_loads() {
        let config = load_template(&templates_dir().join("kueche-flur.json")).expect("template");
        assert_eq!(config.night_mode, NightMode::Auto);
        let template = config.template.expect("template");
        assert_eq!(template.frame_id, "kueche-flur");
        assert_eq!(template.pages.len(), 5);
    }

    #[test]
    fn an_unknown_field_is_rejected() {
        let path = std::env::temp_dir().join("fernanzeiger-template-bad.json");
        fs::write(
            &path,
            r#"{"version":1,"frame_id":"x","pages":[],"rail":[],"idle":{"home_page":"home"},"night":{"lux_on":3,"lux_off":12,"delay_s":30},"extra":true}"#,
        )
        .unwrap();
        assert!(load_template(&path).is_err());
        let _ = fs::remove_file(path);
    }

    #[test]
    fn an_overlapping_template_is_rejected() {
        let path = std::env::temp_dir().join("fernanzeiger-template-overlap.json");
        fs::write(
            &path,
            r#"{
                "version": 1,
                "frame_id": "x",
                "pages": [{
                    "id": "home",
                    "title": "Home",
                    "type": "grid",
                    "widgets": [
                        {"id": "a", "kind": "light", "entity_id": "light.a", "col": 0, "row": 0, "w": 2, "h": 1},
                        {"id": "b", "kind": "light", "entity_id": "light.b", "col": 1, "row": 0, "w": 1, "h": 1}
                    ]
                }],
                "rail": [],
                "idle": {"home_page": "home", "timeout_s": 60},
                "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30}
            }"#,
        )
        .unwrap();
        let err = load_template(&path).unwrap_err();
        assert!(err.contains("overlap"), "{err}");
        let _ = fs::remove_file(path);
    }

    const SEVEN_INCH: &str = r#"{
        "version": 1,
        "frame_id": "wohnen",
        "profile": "wall-1024x600",
        "pages": [{"id": "home", "title": "Home", "type": "grid", "widgets": [
            {"id": "bar", "kind": "scene_bar", "entity_id": null, "col": 0, "row": 2, "w": 5, "h": 1}
        ]}],
        "rail": [{"page": "home", "icon": "house", "label": "Home"}],
        "idle": {"home_page": "home"},
        "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30}
    }"#;

    fn scratch(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!(
            "fernanzeiger-layouts-{}-{name}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    fn family() -> Config {
        load_template(&templates_dir().join("kueche-flur.json")).unwrap()
    }

    fn seven_inch() -> Config {
        parse_template(SEVEN_INCH).unwrap()
    }

    #[test]
    fn a_template_is_checked_against_the_profile_it_names() {
        let config = seven_inch();
        let template = config.template.unwrap();
        assert_eq!(template.profile_id(), "wall-1024x600");

        let wide = SEVEN_INCH.replace(r#""w": 5"#, r#""w": 6"#);
        let err = parse_template(&wide).unwrap_err();
        assert!(err.contains("size 6x1"), "{err}");
    }

    #[test]
    fn a_directory_loads_one_template_per_frame_and_reports_the_rest() {
        let dir = scratch("directory");
        fs::write(dir.join("wohnen.json"), SEVEN_INCH).unwrap();
        fs::copy(
            templates_dir().join("kueche-flur.json"),
            dir.join("kueche-flur.json"),
        )
        .unwrap();
        fs::copy(
            templates_dir().join("kueche-flur.json"),
            dir.join("anderer-name.json"),
        )
        .unwrap();
        fs::write(dir.join("kaputt.json"), "{").unwrap();
        fs::write(dir.join("notes.txt"), "not a template").unwrap();

        let loaded = load_templates(&dir).unwrap();
        let ids: Vec<&String> = loaded.frames.keys().collect();
        assert_eq!(ids, ["kueche-flur", "wohnen"]);
        let mut skipped: Vec<String> = loaded
            .skipped
            .iter()
            .map(|(path, _)| path.file_name().unwrap().to_string_lossy().into_owned())
            .collect();
        skipped.sort();
        assert_eq!(skipped, ["anderer-name.json", "kaputt.json"]);
        let named = loaded
            .skipped
            .iter()
            .find(|(path, _)| path.ends_with("anderer-name.json"))
            .unwrap();
        assert!(named.1.contains("kueche-flur"), "{}", named.1);
        let _ = fs::remove_dir_all(dir);

        assert!(load_templates(Path::new("/nonexistent/templates")).is_err());
    }

    fn layouts() -> Layouts {
        let mut frames = BTreeMap::new();
        frames.insert("wohnen".to_string(), seven_inch());
        Layouts::new(family(), frames)
    }

    fn sent(config: &Config) -> Option<&str> {
        config.template.as_ref().map(|t| t.frame_id.as_str())
    }

    #[test]
    fn a_frame_gets_its_own_template_before_the_fallback() {
        let layouts = layouts();
        assert_eq!(
            sent(&layouts.config_for(&hello("wohnen", 1024, 600, &[]))),
            Some("wohnen")
        );
        assert_eq!(
            sent(&layouts.config_for(&hello("kueche-flur", 1280, 800, &[]))),
            Some("kueche-flur")
        );
        assert_eq!(
            sent(&layouts.config_for(&hello("irgendein-panel", 1280, 800, &[]))),
            Some("kueche-flur")
        );
        assert_eq!(layouts.frame_ids(), ["wohnen".to_string()]);
    }

    #[test]
    fn templates_can_be_replaced_and_removed_at_runtime() {
        let layouts = layouts();
        let stored = layouts.get_frame("wohnen").expect("wohnen template");
        assert_eq!(sent(&stored), Some("wohnen"));
        assert!(layouts.get_frame("unbekannt").is_none());

        // Replace the template of a frame.
        let replacement = parse_template(&SEVEN_INCH.replace("wohnen", "wohnen-neu")).unwrap();
        layouts.set_frame("wohnen".to_string(), replacement);
        let replaced = layouts.get_frame("wohnen").expect("replaced template");
        assert_eq!(sent(&replaced), Some("wohnen-neu"));
        // The frame gets the new template on its next hello.
        assert_eq!(
            sent(&layouts.config_for(&hello("wohnen", 1024, 600, &[]))),
            Some("wohnen-neu")
        );

        // Remove it: a 1280x800 frame falls back to the fallback template again.
        assert!(layouts.remove_frame("wohnen"));
        assert!(!layouts.remove_frame("wohnen"));
        assert!(layouts.get_frame("wohnen").is_none());
        assert_eq!(
            sent(&layouts.config_for(&hello("wohnen", 1280, 800, &[]))),
            Some("kueche-flur")
        );

        let (fallback, frames) = layouts.list_all();
        assert_eq!(sent(&fallback), Some("kueche-flur"));
        assert!(frames.is_empty());
    }

    #[test]
    fn a_template_for_another_profile_is_not_sent() {
        let layouts = layouts();
        // The 1280x800 template of the fallback, to a 1024x600 frame.
        assert!(layouts
            .config_for(&hello("irgendein-panel", 1024, 600, &[]))
            .template
            .is_none());
        // The 1024x600 template, to a frame that says it is 1280x800.
        assert!(layouts
            .config_for(&hello("wohnen", 1280, 800, &[]))
            .template
            .is_none());
    }

    #[test]
    fn an_unknown_screen_size_keeps_the_template_of_before() {
        let layouts = layouts();
        assert_eq!(
            sent(&layouts.config_for(&hello("irgendein-panel", 1366, 768, &[]))),
            Some("kueche-flur")
        );
        assert!(layouts
            .config_for(&hello("wohnen", 1366, 768, &[]))
            .template
            .is_none());
    }

    #[test]
    fn the_profile_is_named_only_to_a_frame_that_asked_for_it() {
        let layouts = layouts();
        let plain = layouts.config_for(&hello("wohnen", 1024, 600, &[]));
        assert_eq!(plain.profile, None);
        let asked = layouts.config_for(&hello("wohnen", 1024, 600, &["layout_profile"]));
        assert_eq!(asked.profile.as_deref(), Some("wall-1024x600"));
        assert_eq!(sent(&asked), Some("wohnen"));
        // Unknown features are ignored.
        let other = layouts.config_for(&hello("wohnen", 1024, 600, &["sparkles"]));
        assert_eq!(other.profile, None);
    }

    #[test]
    fn the_rest_settings_go_only_to_a_frame_that_listed_rest() {
        let with_rest = SEVEN_INCH.replace(
            r#""night": {"#,
            r#""night": {"quiet": {"from": "22:00", "to": "07:00"}, "brightness": 10, "wake_brightness": 50, "#,
        )
        .replace(
            r#""idle": {"#,
            r#""idle": {"doze_s": 120, "sleep_s": 300, "sleep_brightness": 30, "#,
        );
        let layouts = Layouts::single(parse_template(&with_rest).unwrap());
        let plain = layouts.config_for(&hello("wohnen", 1024, 600, &["layout_profile"]));
        let template = serde_json::to_value(plain.template.unwrap()).unwrap();
        assert!(template["idle"].get("doze_s").is_none());
        assert!(template["idle"].get("sleep_s").is_none());
        assert!(template["idle"].get("sleep_brightness").is_none());
        assert!(template["night"].get("quiet").is_none());
        let asked = layouts.config_for(&hello("wohnen", 1024, 600, &["rest"]));
        let template = serde_json::to_value(asked.template.unwrap()).unwrap();
        assert_eq!(template["idle"]["doze_s"], 120);
        assert_eq!(template["idle"]["sleep_s"], 300);
        assert_eq!(template["idle"]["sleep_brightness"], 30);
        assert_eq!(template["night"]["quiet"]["to"], "07:00");
        assert_eq!(template["night"]["wake_brightness"], 50);
    }

    #[test]
    fn a_frame_without_a_template_still_learns_its_profile() {
        let layouts = layouts();
        // The 1024x600 template does not fit a 1280x800 frame, so no template is sent.
        let config = layouts.config_for(&hello("wohnen", 1280, 800, &["layout_profile"]));
        assert!(config.template.is_none());
        assert_eq!(config.profile.as_deref(), Some("wall-1280x800"));
        // An unknown screen size is told the profile it was given, not its own size.
        let odd = layouts.config_for(&hello("irgendein-panel", 1366, 768, &["layout_profile"]));
        assert_eq!(odd.profile.as_deref(), Some("wall-1280x800"));
    }

    #[test]
    fn feeds_follow_every_template() {
        let mut frames = BTreeMap::new();
        frames.insert("wohnen".to_string(), seven_inch());
        let both = Layouts::new(family(), frames.clone());
        assert_eq!(
            both.weather_entity_ids(),
            vec!["weather.forecast_home".to_string()]
        );
        assert!(both
            .calendar_entity_ids()
            .contains(&"calendar.arbeit".to_string()));

        let none = Layouts::new(empty_layout(), frames);
        assert!(none.weather_entity_ids().is_empty());
        assert!(none.calendar_entity_ids().is_empty());
    }
}
