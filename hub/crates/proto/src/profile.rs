//! Screen profiles: the geometry of one screen class on an 8 px lattice.
//!
//! The files are `protocol/profiles/*.json`, checked by
//! `protocol/schema/profile.schema.json`. They are embedded here so the hub has
//! no file to find at run time. A template is written for one profile, and the
//! hub picks the profile of a frame from `hello.screen`.

use std::sync::OnceLock;

use serde::{Deserialize, Serialize};

/// Every length in a profile is a whole number of these.
pub const UNIT: u32 = 8;

/// The profile every frame had before profiles existed.
pub const DEFAULT_PROFILE: &str = "wall-1280x800";

const BUILTIN: &[&str] = &[
    include_str!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../../protocol/profiles/wall-1280x800.json"
    )),
    include_str!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../../protocol/profiles/wall-1024x600.json"
    )),
    include_str!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../../protocol/profiles/wall-600x1024.json"
    )),
];

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum RailPosition {
    Left,
    Top,
    Bottom,
    None,
}

impl RailPosition {
    /// A top or bottom rail takes its size off the height, a left rail off the width.
    pub fn is_across(self) -> bool {
        matches!(self, RailPosition::Top | RailPosition::Bottom)
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum TypeScale {
    Regular,
    Compact,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Rail {
    pub position: RailPosition,
    pub size: u32,
    pub item: u32,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Margin {
    pub x: u32,
    pub y: u32,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Grid {
    pub cols: u32,
    pub rows: u32,
    pub cell: u32,
    pub gutter: u32,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Profile {
    pub id: String,
    pub width: u32,
    pub height: u32,
    pub scale: u32,
    pub rail: Rail,
    pub margin: Margin,
    pub grid: Grid,
    pub type_scale: TypeScale,
}

impl Profile {
    /// Distance between the origins of two neighbouring cells.
    pub fn pitch(&self) -> u32 {
        self.grid.cell + self.grid.gutter
    }

    /// The sums and the lattice. A JSON Schema cannot express the sums.
    pub fn validate(&self) -> Result<(), String> {
        let id = &self.id;
        let well_formed = !id.is_empty()
            && !id.starts_with('-')
            && !id.ends_with('-')
            && id
                .chars()
                .all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || c == '-');
        if !well_formed {
            return Err(format!(
                "profile id {id:?} must be lowercase letters, digits, and dashes"
            ));
        }
        if self.width == 0 || self.height == 0 {
            return Err(format!("profile {id}: the screen size must be positive"));
        }
        if self.scale == 0 {
            return Err(format!("profile {id}: scale must be at least 1"));
        }
        let grid = self.grid;
        if grid.cols == 0 || grid.rows == 0 {
            return Err(format!("profile {id}: the grid needs a column and a row"));
        }
        if grid.cell == 0 {
            return Err(format!("profile {id}: the cell size must be positive"));
        }
        for (name, value) in [
            ("rail.size", self.rail.size),
            ("rail.item", self.rail.item),
            ("margin.x", self.margin.x),
            ("margin.y", self.margin.y),
            ("grid.cell", grid.cell),
            ("grid.gutter", grid.gutter),
        ] {
            if value % UNIT != 0 {
                return Err(format!(
                    "profile {id}: {name} is {value}, not a multiple of {UNIT}"
                ));
            }
        }
        if self.rail.position == RailPosition::None && (self.rail.size != 0 || self.rail.item != 0)
        {
            return Err(format!(
                "profile {id}: a profile without a rail has rail size and item 0"
            ));
        }

        let cols = u64::from(grid.cols);
        let rows = u64::from(grid.rows);
        let cell = u64::from(grid.cell);
        let gutter = u64::from(grid.gutter);
        // The rail counts along the axis it takes space from.
        let (rail_w, rail_h) = match self.rail.position {
            RailPosition::Left => (u64::from(self.rail.size), 0),
            RailPosition::Top | RailPosition::Bottom => (0, u64::from(self.rail.size)),
            RailPosition::None => (0, 0),
        };
        let with_rail = |rail: u64| if rail > 0 { "rail + " } else { "" };
        let width = rail_w + 2 * u64::from(self.margin.x) + cols * cell + (cols - 1) * gutter;
        if width != u64::from(self.width) {
            return Err(format!(
                "profile {id}: {}2 * margin.x + {cols} cells and gutters is {width}, not the width {}",
                with_rail(rail_w),
                self.width
            ));
        }
        let height = rail_h + 2 * u64::from(self.margin.y) + rows * cell + (rows - 1) * gutter;
        if height != u64::from(self.height) {
            return Err(format!(
                "profile {id}: {}2 * margin.y + {rows} cells and gutters is {height}, not the height {}",
                with_rail(rail_h),
                self.height
            ));
        }
        Ok(())
    }

    /// Spans a widget may have on this grid: the small fixed spans that fit,
    /// and the full-width bars (one row, two rows, the whole grid). On 6×4
    /// that is 1×1, 2×1, 2×2, 2×3, 4×2, 6×1, 6×2, and 6×4.
    pub fn allowed_sizes(&self) -> Vec<(u32, u32)> {
        const FIXED: [(u32, u32); 5] = [(1, 1), (2, 1), (2, 2), (2, 3), (4, 2)];
        let Grid { cols, rows, .. } = self.grid;
        let mut sizes: Vec<(u32, u32)> = FIXED
            .into_iter()
            .filter(|&(w, h)| w <= cols && h <= rows)
            .collect();
        for full in [(cols, 1), (cols, 2), (cols, rows)] {
            if full.1 <= rows && !sizes.contains(&full) {
                sizes.push(full);
            }
        }
        sizes
    }
}

/// The profiles this hub knows.
#[derive(Debug)]
pub struct Profiles {
    list: Vec<Profile>,
}

impl Profiles {
    /// The profiles in `protocol/profiles/`, parsed once.
    pub fn builtin() -> &'static Profiles {
        static PROFILES: OnceLock<Profiles> = OnceLock::new();
        PROFILES.get_or_init(|| {
            let list = BUILTIN
                .iter()
                .map(|text| {
                    let profile: Profile =
                        serde_json::from_str(text).expect("a built-in profile parses");
                    profile.validate().expect("a built-in profile is valid");
                    profile
                })
                .collect();
            Profiles { list }
        })
    }

    pub fn get(&self, id: &str) -> Option<&Profile> {
        self.list.iter().find(|profile| profile.id == id)
    }

    pub fn default_profile(&self) -> &Profile {
        self.get(DEFAULT_PROFILE)
            .expect("the default profile is built in")
    }

    /// The profile whose screen is exactly this size.
    pub fn for_exact_screen(&self, width: u32, height: u32) -> Option<&Profile> {
        self.list
            .iter()
            .find(|profile| profile.width == width && profile.height == height)
    }

    /// The profile of a frame: an exact match, else the default profile, which
    /// the frame letterboxes onto its screen as it did before profiles.
    pub fn for_screen(&self, width: u32, height: u32) -> &Profile {
        self.for_exact_screen(width, height)
            .unwrap_or_else(|| self.default_profile())
    }

    pub fn iter(&self) -> impl Iterator<Item = &Profile> {
        self.list.iter()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn wall() -> Profile {
        Profiles::builtin().default_profile().clone()
    }

    #[test]
    fn the_built_in_profiles_satisfy_the_sums_and_the_lattice() {
        let profiles = Profiles::builtin();
        assert_eq!(profiles.iter().count(), 3);
        for profile in profiles.iter() {
            profile.validate().unwrap();
        }
    }

    #[test]
    fn the_default_profile_is_the_panel_grid_of_before() {
        let profile = wall();
        assert_eq!((profile.width, profile.height), (1280, 800));
        assert_eq!((profile.grid.cols, profile.grid.rows), (6, 4));
        assert_eq!((profile.grid.cell, profile.grid.gutter), (176, 16));
        assert_eq!(profile.pitch(), 192);
        assert_eq!(profile.rail.size, 112);
        assert_eq!(profile.rail.size + profile.margin.x, 128);
        assert_eq!(profile.margin.y, 24);
    }

    #[test]
    fn the_seven_inch_panel_is_five_by_three_cells_of_168() {
        let profile = Profiles::builtin().get("wall-1024x600").unwrap();
        assert_eq!((profile.grid.cols, profile.grid.rows), (5, 3));
        assert_eq!(profile.grid.cell, 168);
        assert_eq!(profile.rail.size, 88);
    }

    #[test]
    fn the_seven_inch_panel_in_portrait_is_three_by_five_cells_of_168_above_the_rail() {
        let profile = Profiles::builtin().get("wall-600x1024").unwrap();
        assert_eq!(profile.rail.position, RailPosition::Bottom);
        assert!(profile.rail.position.is_across());
        assert_eq!((profile.grid.cols, profile.grid.rows), (3, 5));
        assert_eq!(profile.grid.cell, 168);
        assert_eq!(profile.rail.size, 88);
        assert_eq!((profile.margin.x, profile.margin.y), (32, 16));
    }

    #[test]
    fn a_rail_across_counts_in_the_height_not_the_width() {
        let mut profile = Profiles::builtin().get("wall-600x1024").unwrap().clone();
        profile.rail.position = RailPosition::Top;
        assert!(profile.validate().is_ok());
        profile.rail.position = RailPosition::Left;
        let err = profile.validate().unwrap_err();
        assert!(err.contains("rail + 2 * margin.x"), "{err}");
        assert!(err.contains("width"), "{err}");
        let mut profile = Profiles::builtin().get("wall-600x1024").unwrap().clone();
        profile.rail.size = 96;
        let err = profile.validate().unwrap_err();
        assert!(err.contains("rail + 2 * margin.y"), "{err}");
    }

    #[test]
    fn a_screen_picks_its_profile_and_an_unknown_one_gets_the_default() {
        let profiles = Profiles::builtin();
        assert_eq!(profiles.for_screen(1024, 600).id, "wall-1024x600");
        assert_eq!(profiles.for_screen(600, 1024).id, "wall-600x1024");
        assert_eq!(profiles.for_screen(1280, 800).id, "wall-1280x800");
        assert_eq!(profiles.for_screen(1366, 768).id, DEFAULT_PROFILE);
        assert!(profiles.for_exact_screen(1366, 768).is_none());
    }

    #[test]
    fn a_wrong_sum_or_a_length_off_the_lattice_fails() {
        let mut profile = wall();
        profile.grid.cols = 5;
        assert!(profile.validate().unwrap_err().contains("width"));

        let mut profile = wall();
        profile.margin.y = 28;
        assert!(profile.validate().unwrap_err().contains("multiple of 8"));

        let mut profile = wall();
        profile.grid.rows = 3;
        assert!(profile.validate().unwrap_err().contains("height"));
    }

    #[test]
    fn a_profile_without_a_rail_has_no_rail_size() {
        let mut profile = wall();
        profile.rail.position = RailPosition::None;
        assert!(profile.validate().unwrap_err().contains("without a rail"));
        profile.rail.size = 0;
        profile.rail.item = 0;
        profile.margin.x = 16 + 56;
        assert!(profile.validate().is_ok());
    }

    #[test]
    fn a_bad_id_fails() {
        for bad in ["", "Wall", "wall_1", "-wall", "wall-"] {
            let mut profile = wall();
            profile.id = bad.to_string();
            assert!(profile.validate().is_err(), "{bad:?}");
        }
    }

    #[test]
    fn the_spans_of_the_default_profile_are_the_ones_of_before() {
        let mut sizes = wall().allowed_sizes();
        sizes.sort_unstable();
        let mut before = vec![
            (1, 1),
            (2, 1),
            (6, 1),
            (2, 2),
            (2, 3),
            (4, 2),
            (6, 2),
            (6, 4),
        ];
        before.sort_unstable();
        assert_eq!(sizes, before);
    }

    #[test]
    fn the_seven_inch_spans_swap_the_bars_for_five_wide_ones() {
        let mut sizes = Profiles::builtin()
            .get("wall-1024x600")
            .unwrap()
            .allowed_sizes();
        sizes.sort_unstable();
        assert_eq!(
            sizes,
            vec![
                (1, 1),
                (2, 1),
                (2, 2),
                (2, 3),
                (4, 2),
                (5, 1),
                (5, 2),
                (5, 3)
            ]
        );
    }

    #[test]
    fn the_file_schema_and_the_structs_agree_on_the_fields() {
        let schema: serde_json::Value = serde_json::from_str(include_str!(concat!(
            env!("CARGO_MANIFEST_DIR"),
            "/../../../protocol/schema/profile.schema.json"
        )))
        .unwrap();
        let mut required: Vec<&str> = schema["required"]
            .as_array()
            .unwrap()
            .iter()
            .map(|name| name.as_str().unwrap())
            .collect();
        required.sort_unstable();
        let value = serde_json::to_value(wall()).unwrap();
        let mut fields: Vec<&str> = value
            .as_object()
            .unwrap()
            .keys()
            .map(String::as_str)
            .collect();
        fields.sort_unstable();
        assert_eq!(required, fields);
    }
}
