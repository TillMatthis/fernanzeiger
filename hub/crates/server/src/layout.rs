//! Tile list the hub sends in `config`.
//!
//! The file is the `config` body, not a full envelope. See `protocol/README.md`.

use std::fs;
use std::path::Path;

use fernanzeiger_proto::{Config, NightMode};

pub fn empty_layout() -> Config {
    Config {
        night_mode: NightMode::Auto,
        tiles: Vec::new(),
    }
}

/// Read a layout file. Unknown fields and bad kinds are errors.
pub fn load_layout(path: &Path) -> Result<Config, String> {
    let text = fs::read_to_string(path).map_err(|err| err.to_string())?;
    serde_json::from_str(&text).map_err(|err| err.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;
    use fernanzeiger_proto::TileKind;
    use std::path::PathBuf;

    #[test]
    fn the_example_file_is_two_tiles() {
        let path = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../fernanzeiger.layout.json");
        let layout = load_layout(&path).expect("example layout");
        assert_eq!(layout.night_mode, NightMode::Auto);
        assert_eq!(layout.tiles.len(), 2);
        assert_eq!(layout.tiles[0].entity_id, "light.kitchen");
        assert_eq!(layout.tiles[0].label, "Kitchen");
        assert_eq!(layout.tiles[0].kind, TileKind::Light);
        assert_eq!(layout.tiles[1].entity_id, "light.dining");
        assert_eq!(layout.tiles[1].kind, TileKind::Dimmer);
    }

    #[test]
    fn an_unknown_field_is_rejected() {
        let dir = std::env::temp_dir();
        let path = dir.join("fernanzeiger-layout-bad.json");
        fs::write(&path, r#"{"night_mode":"auto","extra":true}"#).unwrap();
        assert!(load_layout(&path).is_err());
        let _ = fs::remove_file(path);
    }
}
