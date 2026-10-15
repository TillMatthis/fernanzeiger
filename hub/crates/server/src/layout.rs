//! Per-frame template the hub sends in `config`.
//!
//! The file is the template object, not an envelope and not the old tile list.
//! See `protocol/README.md`.

use std::fs;
use std::path::Path;

use fernanzeiger_proto::{Config, FrameTemplate, NightMode};

pub fn empty_layout() -> Config {
    Config {
        night_mode: NightMode::Auto,
        template: None,
    }
}

/// Read a template file and wrap it in `config` with `night_mode` `auto`.
pub fn load_template(path: &Path) -> Result<Config, String> {
    let text = fs::read_to_string(path).map_err(|err| err.to_string())?;
    let template: FrameTemplate = serde_json::from_str(&text).map_err(|err| err.to_string())?;
    template.validate()?;
    Ok(Config {
        night_mode: NightMode::Auto,
        template: Some(template),
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::PathBuf;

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
}
