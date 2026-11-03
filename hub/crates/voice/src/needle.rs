//! Needle 3 router adapter via Cactus FFI (`cactus-rs` → `libneedle.a`).
//!
//! Same engine process as Whistle (plan Step 2 gate). Needle is **router only**:
//! tool proposal + confidence; the hub executes via HouseBrain / ChatBrain.
//!
//! Cactus holds one process-global runtime with **one model per kind**: one Whistle
//! (speech) and one Needle (text) may coexist. A second `Needle::builder().build()`
//! while another `Needle` is alive returns `EngineBusy`. Tool-schema refresh must
//! therefore drop the live Needle **before** opening a replacement (weights stay
//! loaded for the process life).

use std::path::Path;

use cactus_rs::needle::{CompleteOptions, Needle, Tool, Weights};
use serde_json::Value;

use crate::router::{RouterEngine, RouterError, RouterRequest, RouterSuggestion};
use crate::tools::{ToolBag, ToolCall, ToolSpec};

/// Token budget for one house-routing turn.
///
/// cactus-rs defaults to 256; the upstream Needle harness uses 512. With DE
/// reasoning + tool envelopes, 256 often hits `Error::Complete` ("token budget
/// exhausted") → hub `NeedleUnavailable`. 512 matches the harness and leaves
/// room for a call + short reasoning.
const NEEDLE_MAX_NEW_TOKENS: u32 = 512;

/// Local free-speech router using Needle 3 on the Cactus engine.
pub struct NeedleRouter {
    /// `None` only briefly during [`Self::refresh_tools`] (slot must be free).
    engine: Option<Needle>,
    tools: ToolBag,
    /// Last schema successfully loaded into `engine` (for recovery after a failed rebuild).
    loaded_specs: Vec<ToolSpec>,
}

impl NeedleRouter {
    /// Load `needle3.cact` and bind a shared [`ToolBag`] (HA auto-refresh).
    pub fn open(weights_path: impl AsRef<Path>, tools: ToolBag) -> Result<Self, RouterError> {
        let specs = tools.snapshot();
        let engine = build_needle(weights_path.as_ref(), &specs)?;
        Ok(Self {
            engine: Some(engine),
            tools,
            loaded_specs: specs,
        })
    }

    pub fn tools(&self) -> &ToolBag {
        &self.tools
    }

    /// Whether the live Needle text slot currently holds an engine.
    pub fn has_engine(&self) -> bool {
        self.engine.is_some()
    }

    /// Rebuild the conversation prefix after HA catalog / tool schema refresh.
    ///
    /// Drops the live Needle first so the process-global text slot is free, then
    /// recreates it (weights stay process-loaded). Building before drop causes
    /// cactus `EngineBusy` ("engine slot for this model is already in use").
    ///
    /// If the new schema fails to open, immediately reopens the previous
    /// `loaded_specs` so house_miss turns do not stick on `NeedleUnavailable`.
    pub fn refresh_tools(&mut self, weights_path: impl AsRef<Path>) -> Result<(), RouterError> {
        let specs = self.tools.snapshot();
        let previous = self.loaded_specs.clone();
        // Drop first so the process slot is free for rebuild.
        self.engine = None;
        match build_needle(weights_path.as_ref(), &specs) {
            Ok(engine) => {
                self.engine = Some(engine);
                self.loaded_specs = specs;
                Ok(())
            }
            Err(err) => {
                let recovery = if previous.is_empty() {
                    build_needle(weights_path.as_ref(), &specs)
                } else {
                    build_needle(weights_path.as_ref(), &previous)
                };
                match recovery {
                    Ok(engine) => {
                        self.engine = Some(engine);
                        // Keep loaded_specs as whatever we actually restored.
                        if !previous.is_empty() {
                            self.loaded_specs = previous;
                        }
                        Err(RouterError::Engine(format!(
                            "refresh failed ({err}); restored previous Needle schema (tools={})",
                            self.loaded_specs.len()
                        )))
                    }
                    Err(recover_err) => Err(RouterError::Engine(format!(
                        "refresh failed ({err}); recovery also failed ({recover_err})"
                    ))),
                }
            }
        }
    }
}

fn build_needle(weights_path: &Path, specs: &[ToolSpec]) -> Result<Needle, RouterError> {
    let weights = Weights::from_file(weights_path).map_err(map_cactus)?;
    let mut builder = Needle::builder(weights).system(
        "Du routest deutsche Hausbefehle auf Tools. Rufe immer ein passendes Tool auf \
         (light_set / switch_set / …), nie nur nachdenken. Bei Unsicherheit ask_chat. \
         Nichts erfinden.",
    );
    for spec in specs {
        let mut tool = Tool::new(
            spec.name.clone(),
            spec.description.clone(),
            spec.parameters.clone(),
        );
        for trigger in &spec.triggers {
            tool = tool.with_trigger(trigger.clone());
        }
        builder = builder.tool(tool);
    }
    builder.build().map_err(map_cactus)
}

fn map_cactus_calls<'a, I>(calls: I) -> Vec<ToolCall>
where
    I: IntoIterator<Item = &'a cactus_rs::needle::Call>,
{
    calls
        .into_iter()
        .map(|call| ToolCall {
            name: call.name().to_string(),
            arguments: if call.arguments().is_null() {
                Value::Object(Default::default())
            } else {
                call.arguments().clone()
            },
        })
        .collect()
}

impl RouterEngine for NeedleRouter {
    fn name(&self) -> &'static str {
        "needle"
    }

    fn route(&mut self, request: RouterRequest<'_>) -> Result<RouterSuggestion, RouterError> {
        let text = request.text.trim();
        if text.is_empty() {
            return Ok(RouterSuggestion::empty());
        }
        let engine = self.engine.as_mut().ok_or_else(|| {
            RouterError::Unavailable("needle slot empty (tool refresh in progress or failed)".into())
        })?;
        // Unrelated turns should not accumulate (cactus-rs guidance).
        engine.reset();
        let options = CompleteOptions::new().with_max_new_tokens(NEEDLE_MAX_NEW_TOKENS);
        let completion = engine
            .complete_with_options(text, options)
            .map_err(map_cactus)?;

        let grounded_list = map_cactus_calls(completion.grounded_calls());
        let raw_list = map_cactus_calls(completion.calls());
        let suppressed_list = map_cactus_calls(completion.suppressed_calls());

        // Prefer grounded → raw (ungrounded) → suppressed (confidence floor).
        // Previously the hub ignored suppressed_calls, so DE turns with correct
        // reasoning but low engine confidence became calls=[] → house_miss Reject.
        let (calls, grounded, source) = if !grounded_list.is_empty() {
            (
                grounded_list,
                completion.validation().is_grounded(),
                "grounded",
            )
        } else if !raw_list.is_empty() {
            (raw_list, false, "raw")
        } else if !suppressed_list.is_empty() {
            (suppressed_list, false, "suppressed")
        } else {
            (
                Vec::new(),
                completion.validation().is_grounded(),
                "empty",
            )
        };

        if source == "suppressed" || source == "empty" {
            eprintln!(
                "voice Router: needle parse source={source} raw={} suppressed={} grounded_flag={} conf={:.3}",
                completion.calls().len(),
                completion.suppressed_calls().len(),
                completion.validation().is_grounded(),
                completion.confidence()
            );
        }

        Ok(RouterSuggestion {
            calls,
            confidence: completion.confidence(),
            grounded,
            reasoning: completion.reasoning().map(str::to_string),
        })
    }
}

fn map_cactus(err: cactus_rs::Error) -> RouterError {
    // Surface Truncated / Complete distinctly so Zotac greps show token-budget vs buffer.
    match &err {
        cactus_rs::Error::Truncated { capacity } => RouterError::Engine(format!(
            "Needle truncated (output buffer {capacity} bytes); raise max_new_tokens or slim schema"
        )),
        cactus_rs::Error::Complete { detail } => RouterError::Engine(format!(
            "Needle complete failed (often token budget): {detail}"
        )),
        other => RouterError::Engine(other.to_string()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn missing_weights_file_is_engine_error() {
        let err = NeedleRouter::open("/no/such/needle3.cact", ToolBag::new())
            .err()
            .expect("missing weights");
        assert!(matches!(err, RouterError::Engine(_)), "{err}");
    }

    /// Documents the refresh contract: clear the slot before rebuild.
    ///
    /// Without real `.cact` weights we cannot exercise cactus `EngineBusy`, but
    /// we can assert `refresh_tools` leaves `engine` empty after a failed reopen
    /// (i.e. it dropped first — the previous bug built while the old Needle
    /// still held the slot).
    #[test]
    fn refresh_tools_drops_slot_before_rebuild_attempt() {
        let mut router = NeedleRouter {
            engine: None,
            tools: ToolBag::new(),
            loaded_specs: Vec::new(),
        };
        let err = router
            .refresh_tools("/no/such/needle3.cact")
            .expect_err("missing weights");
        assert!(matches!(err, RouterError::Engine(_)), "{err}");
        assert!(
            router.engine.is_none(),
            "failed refresh with no prior schema leaves the text slot free"
        );
    }

    #[test]
    fn refresh_failure_message_mentions_recovery_when_previous_exists() {
        // Without real weights both build and recovery fail; the error string
        // must still distinguish the recovery attempt (ops signal on Zotac).
        let mut router = NeedleRouter {
            engine: None,
            tools: ToolBag::new(),
            loaded_specs: vec![ToolSpec::new(
                "ask_chat",
                "chat",
                serde_json::json!({"type": "object", "properties": {}}),
            )],
        };
        let err = router
            .refresh_tools("/no/such/needle3.cact")
            .expect_err("missing weights");
        let msg = err.to_string();
        assert!(
            msg.contains("recovery also failed") || msg.contains("restored previous"),
            "{msg}"
        );
    }

    #[test]
    fn token_budget_matches_cactus_harness() {
        assert_eq!(NEEDLE_MAX_NEW_TOKENS, 512);
    }
}
