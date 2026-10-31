//! Needle 3 router adapter via Cactus FFI (`cactus-rs` → `libneedle.a`).
//!
//! Same engine process as Whistle (plan Step 2 gate). Needle is **router only**:
//! tool proposal + confidence; the hub executes via HouseBrain / ChatBrain.

use std::path::Path;

use cactus_rs::needle::{Needle, Tool, Weights};
use serde_json::Value;

use crate::router::{RouterEngine, RouterError, RouterRequest, RouterSuggestion};
use crate::tools::{ToolBag, ToolCall, ToolSpec};

/// Local free-speech router using Needle 3 on the Cactus engine.
pub struct NeedleRouter {
    engine: Needle,
    tools: ToolBag,
}

impl NeedleRouter {
    /// Load `needle3.cact` and bind a shared [`ToolBag`] (HA auto-refresh).
    pub fn open(weights_path: impl AsRef<Path>, tools: ToolBag) -> Result<Self, RouterError> {
        let specs = tools.snapshot();
        let engine = build_needle(weights_path.as_ref(), &specs)?;
        Ok(Self { engine, tools })
    }

    pub fn tools(&self) -> &ToolBag {
        &self.tools
    }

    /// Rebuild the conversation prefix after HA catalog / tool schema refresh.
    ///
    /// Drops and recreates the Needle value (weights stay process-loaded).
    pub fn refresh_tools(&mut self, weights_path: impl AsRef<Path>) -> Result<(), RouterError> {
        let specs = self.tools.snapshot();
        // Drop first so the process slot is free for rebuild.
        let replacement = build_needle(weights_path.as_ref(), &specs)?;
        self.engine = replacement;
        Ok(())
    }
}

fn build_needle(weights_path: &Path, specs: &[ToolSpec]) -> Result<Needle, RouterError> {
    let weights = Weights::from_file(weights_path).map_err(map_cactus)?;
    let mut builder = Needle::builder(weights).system(
        "Du routest deutsche Hausbefehle auf Tools. Rufe nur passende Tools auf. \
         Bei Unsicherheit nichts erfinden. Nutze ask_chat nur für allgemeine Fragen.",
    );
    for spec in specs {
        builder = builder.tool(Tool::new(
            spec.name.clone(),
            spec.description.clone(),
            spec.parameters.clone(),
        ));
    }
    builder.build().map_err(map_cactus)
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
        // Unrelated turns should not accumulate (cactus-rs guidance).
        self.engine.reset();
        let completion = self.engine.complete(text).map_err(map_cactus)?;
        let calls: Vec<ToolCall> = completion
            .grounded_calls()
            .iter()
            .map(|call| ToolCall {
                name: call.name().to_string(),
                arguments: call.arguments().clone(),
            })
            .collect();
        // If grounding emptied the list but raw calls exist, still surface them
        // with grounded=false so the hub gate asks instead of silently dropping.
        let (calls, grounded) = if calls.is_empty() && !completion.calls().is_empty() {
            let raw: Vec<ToolCall> = completion
                .calls()
                .iter()
                .map(|call| ToolCall {
                    name: call.name().to_string(),
                    arguments: if call.arguments().is_null() {
                        Value::Object(Default::default())
                    } else {
                        call.arguments().clone()
                    },
                })
                .collect();
            (raw, false)
        } else {
            (calls, completion.validation().is_grounded())
        };
        Ok(RouterSuggestion {
            calls,
            confidence: completion.confidence(),
            grounded,
            reasoning: completion.reasoning().map(str::to_string),
        })
    }
}

fn map_cactus(err: cactus_rs::Error) -> RouterError {
    RouterError::Engine(err.to_string())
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
}
