//! MCP server on `/mcp`.
//!
//! The tools call the same functions as the `/api/v1` routes (see
//! [`crate::api`]), so a tool and a route cannot drift apart. `/mcp` is mounted
//! with the API and uses the same bearer token.
//!
//! The service is stateless: no sessions, and a plain JSON reply for every
//! request. Bots reach it over Streamable HTTP.

use std::sync::Arc;
use std::time::Duration;

use axum::extract::{Request, State};
use axum::middleware::{from_fn_with_state, Next};
use axum::response::Response;
use axum::Router;
use rmcp::handler::server::router::tool::ToolRouter;
use rmcp::handler::server::wrapper::Parameters;
use rmcp::model::{CallToolResult, Implementation, ServerCapabilities, ServerConfig};
use rmcp::transport::streamable_http_server::session::local::LocalSessionManager;
use rmcp::transport::streamable_http_server::{StreamableHttpServerConfig, StreamableHttpService};
use rmcp::{tool, tool_handler, tool_router, ErrorData, ServerHandler};
use schemars::JsonSchema;
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use tokio::sync::broadcast::error::RecvError;

use crate::api::{self, ApiOutcome};
use crate::AppState;

/// Sender recorded for a message that names none.
const MCP_SENDER: &str = "mcp";
const DEFAULT_WAIT_S: u64 = 10;
const MAX_WAIT_S: u64 = 30;
const DEFAULT_EVENTS: usize = 20;
const MAX_EVENTS: usize = 100;

const INSTRUCTIONS: &str = "Fernanzeiger hub: wall panels (frames), the Home Assistant entity \
snapshot, assistant cues, a message queue, and Home Assistant service calls. Frames dial the \
hub; a call that names a frame only works while that frame is connected. Use list_frames first \
to see which ids exist.";

/// `/mcp`, behind the API token. Merged into the API routes.
pub(crate) fn routes(state: &AppState) -> Router<AppState> {
    let mut config = StreamableHttpServerConfig::default().enforce_origin_validation();
    config.legacy_session_mode = false;
    config.json_response = true;
    config = match state.mcp_allowed_hosts() {
        [] => config.disable_allowed_hosts(),
        hosts => config.with_allowed_hosts(hosts.iter().cloned()),
    };
    let tools_state = state.clone();
    let service = StreamableHttpService::new(
        move || Ok(HubTools::new(tools_state.clone())),
        Arc::new(LocalSessionManager::default()),
        config,
    );
    Router::new()
        .nest_service("/mcp", service)
        .layer(from_fn_with_state(state.clone(), require_token))
}

async fn require_token(State(state): State<AppState>, request: Request, next: Next) -> Response {
    if let Some(response) = api::auth_failure(&state, request.headers()) {
        return response;
    }
    next.run(request).await
}

#[derive(Clone)]
pub(crate) struct HubTools {
    state: AppState,
    tool_router: ToolRouter<Self>,
}

#[derive(Debug, Clone, Copy, Deserialize, Serialize, JsonSchema)]
#[serde(rename_all = "lowercase")]
pub(crate) enum PriorityParam {
    Info,
    Normal,
    Important,
    Critical,
}

#[derive(Debug, Clone, Copy, Deserialize, Serialize, JsonSchema)]
#[serde(rename_all = "lowercase")]
pub(crate) enum ClockParam {
    Auto,
    Large,
    Small,
    Hidden,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct LookParam {
    /// Horizontal position of the eye pair, 0 (left) to 1 (right).
    x: f64,
    /// Vertical position of the eye pair, 0 (top) to 1 (bottom).
    y: f64,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct AssistantParams {
    /// Frame id, or "all" for every connected frame. Defaults to "all".
    #[serde(skip_serializing_if = "Option::is_none")]
    frame: Option<String>,
    /// Preset name, for example "freut_sich".
    #[serde(skip_serializing_if = "Option::is_none")]
    preset: Option<String>,
    /// Sequence name from assistant-motion.json.
    #[serde(skip_serializing_if = "Option::is_none")]
    sequence: Option<String>,
    /// Where the eye pair looks.
    #[serde(skip_serializing_if = "Option::is_none")]
    look: Option<LookParam>,
    /// Habitat clock. "auto" follows the preset.
    #[serde(skip_serializing_if = "Option::is_none")]
    clock: Option<ClockParam>,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct MessageParams {
    /// The message text. Must not be empty.
    text: String,
    /// Short title above the text.
    #[serde(skip_serializing_if = "Option::is_none")]
    title: Option<String>,
    /// How the frame shows it: info is a badge, normal and important a bubble,
    /// critical a full-screen takeover that needs an acknowledgement.
    priority: PriorityParam,
    /// Seconds until the message expires.
    #[serde(skip_serializing_if = "Option::is_none")]
    ttl_s: Option<u64>,
    /// Who sent it. Defaults to "mcp". The limit of 8 messages a minute is per sender.
    #[serde(skip_serializing_if = "Option::is_none")]
    sender: Option<String>,
    /// Frame id. Without it the message goes to every frame.
    #[serde(skip_serializing_if = "Option::is_none")]
    frame: Option<String>,
    /// A later message with the same key replaces the queued one.
    #[serde(skip_serializing_if = "Option::is_none")]
    dedupe_key: Option<String>,
}

#[derive(Debug, Deserialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct DeleteParams {
    /// Message id from send_message or list_messages.
    id: String,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct FrameIdParams {
    /// The frame id from a hello, e.g. the one list_pairing shows as pending.
    frame_id: String,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct ServiceParams {
    /// Home Assistant entity id, for example "light.kitchen".
    entity_id: String,
    /// Service as "domain.service", for example "light.turn_on".
    service: String,
    /// Optional service data object, for example {"brightness": 80}.
    #[serde(skip_serializing_if = "Option::is_none")]
    data: Option<Value>,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct TemplateParams {
    /// Frame id the template is stored for.
    frame_id: String,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct SetTemplateParams {
    /// Frame id the template is stored for; the template's own `frame_id` must match.
    frame_id: String,
    /// The template object, the same JSON as a `<frame_id>.json` file.
    template: Value,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct SpeakParams {
    /// What the panel should say.
    text: String,
    /// Frame id, or "all" for every connected frame with audio_out. Defaults to "all".
    #[serde(skip_serializing_if = "Option::is_none")]
    frame: Option<String>,
    /// Quiet hours mute everything but critical. Defaults to "normal".
    #[serde(skip_serializing_if = "Option::is_none")]
    priority: Option<PriorityParam>,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct SoundParams {
    /// Sound id from the frame's catalog, for example "tick", "soft", "chime", "alarm".
    sound: String,
    /// Frame id, or "all" for every connected frame. Defaults to "all".
    #[serde(skip_serializing_if = "Option::is_none")]
    frame: Option<String>,
    /// Quiet hours mute everything but critical. Defaults to "normal".
    #[serde(skip_serializing_if = "Option::is_none")]
    priority: Option<PriorityParam>,
}

#[derive(Debug, Deserialize, Serialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct WaitMessageParams {
    /// Message id from send_message or list_messages.
    id: String,
    /// Seconds to wait for the message to finish, 1 to 30. Defaults to 10.
    #[serde(skip_serializing_if = "Option::is_none")]
    timeout_s: Option<u64>,
}

#[derive(Debug, Deserialize, JsonSchema)]
#[serde(deny_unknown_fields)]
pub(crate) struct WaitParams {
    /// Seconds to wait for events, 1 to 30. Defaults to 10.
    timeout_s: Option<u64>,
    /// Stop after this many events, 1 to 100. Defaults to 20.
    max_events: Option<usize>,
}

/// An [`ApiOutcome`] as a tool result: the body as structured content, and an
/// error flag for any status that is not a success.
fn reply(outcome: ApiOutcome) -> CallToolResult {
    if outcome.status.is_success() {
        CallToolResult::structured(outcome.body)
    } else {
        CallToolResult::structured_error(outcome.body)
    }
}

fn to_value<T: Serialize>(params: &T) -> Result<Value, ErrorData> {
    serde_json::to_value(params).map_err(|err| ErrorData::internal_error(err.to_string(), None))
}

#[tool_router(router = tool_router)]
impl HubTools {
    fn new(state: AppState) -> Self {
        Self {
            state,
            tool_router: Self::tool_router(),
        }
    }

    #[tool(
        description = "List the wall panels (frames) that are connected right now, with app version, screen size, and connect time.",
        annotations(read_only_hint = true)
    )]
    async fn list_frames(&self) -> CallToolResult {
        reply(api::list_frames(&self.state))
    }

    #[tool(
        description = "The Home Assistant entities the hub knows: lights, switches, sensors, binary sensors, and climate.",
        annotations(read_only_hint = true)
    )]
    async fn get_state(&self) -> CallToolResult {
        reply(api::entity_state(&self.state))
    }

    #[tool(
        description = "Make the assistant on one frame (or all) play a preset or sequence, look somewhere, or change the habitat clock. At least one of preset, sequence, look, or clock is required."
    )]
    async fn set_assistant(
        &self,
        Parameters(params): Parameters<AssistantParams>,
    ) -> Result<CallToolResult, ErrorData> {
        Ok(reply(api::set_assistant(&self.state, &to_value(&params)?)))
    }

    #[tool(
        description = "Queue a message for the frames. It is shown as a badge, a bubble, or a takeover depending on priority, and quiet hours apply."
    )]
    async fn send_message(
        &self,
        Parameters(params): Parameters<MessageParams>,
    ) -> Result<CallToolResult, ErrorData> {
        Ok(reply(api::send_message(
            &self.state,
            &to_value(&params)?,
            MCP_SENDER,
        )))
    }

    #[tool(
        description = "List queued and finished messages with their status.",
        annotations(read_only_hint = true)
    )]
    async fn list_messages(&self) -> CallToolResult {
        reply(api::list_messages(&self.state))
    }

    #[tool(
        description = "Remove a message that has not finished yet. A frame that shows it clears it.",
        annotations(destructive_hint = true)
    )]
    async fn delete_message(&self, Parameters(params): Parameters<DeleteParams>) -> CallToolResult {
        reply(api::delete_message(&self.state, &params.id))
    }

    #[tool(
        description = "Call a Home Assistant service on one entity — the same call a panel command makes, for example light.turn_on with {\"brightness\": 80}. Changes the real house.",
        annotations(destructive_hint = true)
    )]
    async fn call_service(
        &self,
        Parameters(params): Parameters<ServiceParams>,
    ) -> Result<CallToolResult, ErrorData> {
        Ok(reply(
            api::call_service(&self.state, &to_value(&params)?).await,
        ))
    }

    #[tool(
        description = "List frames waiting for pairing approval and frames already paired. Pairing codes are never listed here.",
        annotations(read_only_hint = true)
    )]
    async fn list_pairing(&self) -> CallToolResult {
        reply(api::list_pairing(&self.state))
    }

    #[tool(
        description = "Approve a pending frame for pairing. Returns a one-time 6-digit code, shown once: the user types it on the frame's keypad, the frame sends `pair`, and the hub issues its token."
    )]
    async fn approve_pairing(
        &self,
        Parameters(params): Parameters<FrameIdParams>,
    ) -> CallToolResult {
        reply(api::approve_pairing(&self.state, &params.frame_id))
    }

    #[tool(
        description = "Reject a pending pairing request. The frame is unpaired and must start joining again.",
        annotations(destructive_hint = true)
    )]
    async fn reject_pairing(
        &self,
        Parameters(params): Parameters<FrameIdParams>,
    ) -> CallToolResult {
        reply(api::reject_pairing(&self.state, &params.frame_id))
    }

    #[tool(
        description = "Revoke a paired frame: its token stops working immediately and it must pair again.",
        annotations(destructive_hint = true)
    )]
    async fn revoke_frame(&self, Parameters(params): Parameters<FrameIdParams>) -> CallToolResult {
        reply(api::revoke_frame(&self.state, &params.frame_id))
    }

    #[tool(
        description = "Issue a fresh token for a paired frame. Returns it once; the old token stops working and the frame must store the new one (re-pair).",
        annotations(destructive_hint = true)
    )]
    async fn rotate_frame(&self, Parameters(params): Parameters<FrameIdParams>) -> CallToolResult {
        reply(api::rotate_frame(&self.state, &params.frame_id))
    }

    #[tool(
        description = "List the fallback template and every per-frame template the hub holds.",
        annotations(read_only_hint = true)
    )]
    async fn list_templates(&self) -> CallToolResult {
        reply(api::list_templates(&self.state))
    }

    #[tool(
        description = "The template stored for one frame.",
        annotations(read_only_hint = true)
    )]
    async fn get_template(&self, Parameters(params): Parameters<TemplateParams>) -> CallToolResult {
        reply(api::get_template(&self.state, &params.frame_id))
    }

    #[tool(
        description = "Validate and store a template for one frame (the template's frame_id must match), then push the new config to the frame when it is connected. The template is the same JSON object as a <frame_id>.json file.",
        annotations(destructive_hint = true)
    )]
    async fn set_template(
        &self,
        Parameters(params): Parameters<SetTemplateParams>,
    ) -> Result<CallToolResult, ErrorData> {
        Ok(reply(api::set_template(
            &self.state,
            &params.frame_id,
            &params.template,
        )))
    }

    #[tool(
        description = "Remove a per-frame template so the frame gets the fallback template again.",
        annotations(destructive_hint = true)
    )]
    async fn delete_template(
        &self,
        Parameters(params): Parameters<TemplateParams>,
    ) -> CallToolResult {
        reply(api::delete_template(&self.state, &params.frame_id))
    }

    #[tool(
        description = "Play a built-in sound (tick, listen, soft, chime, alarm) on one frame's speaker or all of them. Quiet hours on the frame mute everything except priority critical."
    )]
    async fn play_sound(
        &self,
        Parameters(params): Parameters<SoundParams>,
    ) -> Result<CallToolResult, ErrorData> {
        Ok(reply(api::play_sound(&self.state, &to_value(&params)?)))
    }

    #[tool(
        description = "Make a panel speak: synthesize the text with the hub's TTS and stream it to the frame's speaker (frames need the audio_out feature). Quiet hours mute everything except priority critical. Needs TTS configured on the hub."
    )]
    async fn speak(
        &self,
        Parameters(params): Parameters<SpeakParams>,
    ) -> Result<CallToolResult, ErrorData> {
        Ok(reply(api::speak(&self.state, &to_value(&params)?).await))
    }

    #[tool(
        description = "Wait until a queued message is acked, expires, or is deleted (a bot's reply channel: the acked message carries the tapped action id). Returns finished=false on timeout.",
        annotations(read_only_hint = true)
    )]
    async fn wait_for_message(
        &self,
        Parameters(params): Parameters<WaitMessageParams>,
    ) -> Result<CallToolResult, ErrorData> {
        Ok(reply(
            api::wait_for_message(&self.state, &params.id, params.timeout_s.unwrap_or(10)).await,
        ))
    }

    #[tool(
        description = "Wait for hub events (connect, disconnect, tap, ack) and return those that arrive within the time limit. Events between two calls are not replayed.",
        annotations(read_only_hint = true)
    )]
    async fn wait_for_events(&self, Parameters(params): Parameters<WaitParams>) -> CallToolResult {
        let wait = Duration::from_secs(
            params
                .timeout_s
                .unwrap_or(DEFAULT_WAIT_S)
                .clamp(1, MAX_WAIT_S),
        );
        let max = params
            .max_events
            .unwrap_or(DEFAULT_EVENTS)
            .clamp(1, MAX_EVENTS);
        let mut rx = self.state.directory().subscribe();
        let deadline = tokio::time::Instant::now() + wait;
        let mut events = Vec::new();
        while events.len() < max {
            match tokio::time::timeout_at(deadline, rx.recv()).await {
                Ok(Ok(event)) => events.push(json!({"event": event.name, "data": event.data})),
                Ok(Err(RecvError::Lagged(_))) => continue,
                Ok(Err(RecvError::Closed)) | Err(_) => break,
            }
        }
        reply(ApiOutcome::ok(json!({"ok": true, "events": events})))
    }
}

#[tool_handler(router = self.tool_router)]
impl ServerHandler for HubTools {
    fn get_info(&self) -> ServerConfig {
        let mut config = ServerConfig::new(ServerCapabilities::builder().enable_tools().build());
        config.server_info = Implementation::new("fernanzeiger-hub", env!("CARGO_PKG_VERSION"));
        config.instructions = Some(INSTRUCTIONS.to_string());
        config
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use fernanzeiger_core::{parse_assistant_request, Priority};

    /// The string values a unit-only enum offers in its JSON Schema.
    fn schema_values<T: JsonSchema>() -> Vec<String> {
        let schema = serde_json::to_value(schemars::schema_for!(T)).unwrap();
        schema["enum"]
            .as_array()
            .unwrap_or_else(|| panic!("no enum in {schema}"))
            .iter()
            .map(|value| value.as_str().unwrap().to_string())
            .collect()
    }

    #[test]
    fn priority_values_match_the_hub() {
        let values = schema_values::<PriorityParam>();
        assert_eq!(values, ["info", "normal", "important", "critical"]);
        for value in values {
            let priority = Priority::parse(&value).unwrap_or_else(|| panic!("hub rejects {value}"));
            assert_eq!(priority.as_wire(), value);
        }
    }

    #[test]
    fn clock_values_match_the_hub() {
        let values = schema_values::<ClockParam>();
        assert_eq!(values, ["auto", "large", "small", "hidden"]);
        for value in values {
            let request = parse_assistant_request(&json!({"clock": value}))
                .unwrap_or_else(|err| panic!("hub rejects {value}: {err}"));
            assert_eq!(request.clock.unwrap().as_wire(), value);
        }
    }

    #[test]
    fn an_empty_assistant_call_serializes_to_nothing() {
        let params: AssistantParams = serde_json::from_value(json!({})).unwrap();
        assert_eq!(to_value(&params).unwrap(), json!({}));
    }

    #[test]
    fn a_failed_outcome_is_an_error_result() {
        let failed = reply(ApiOutcome {
            status: axum::http::StatusCode::NOT_FOUND,
            body: json!({"ok": false}),
        });
        assert_eq!(failed.is_error, Some(true));
        let fine = reply(ApiOutcome::ok(json!({"ok": true})));
        assert_eq!(fine.is_error, Some(false));
        assert_eq!(fine.structured_content, Some(json!({"ok": true})));
    }
}
