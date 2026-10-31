//! HTTP entrypoint for the hub.
//!
//! `/frame` is the panel WebSocket. The process also advertises
//! `_fernanzeiger._tcp` when it is started from `main`. `/api/v1` is mounted
//! when `FERNANZEIGER_API_TOKEN` is set. `/mcp` is mounted with it and calls the same functions.
//! `/audio` is mounted when voice env (`FERNANZEIGER_AUDIO_TOKEN` plus TTS and
//! either Wyoming ASR or Whistle weights) is set; see `docs/voice-plan.md`.

#![forbid(unsafe_code)]

mod api;
mod audio;
mod catalog;
mod feeds;
mod frames;
mod inbox;
mod layout;
mod mcp;
mod mdns;
mod session;

use std::sync::{Arc, Mutex};

use axum::extract::ws::WebSocketUpgrade;
use axum::extract::State;
use axum::response::IntoResponse;
use axum::routing::get;
use axum::{Json, Router};
use fernanzeiger_proto::{accept_inbound, Accept, Config, PROTOCOL_VERSION};
use fernanzeiger_voice::{KeywordBag, VoiceConfig};
use serde_json::{json, Value};
use tokio::net::TcpListener;

// Keep the hyper-util pin (see the workspace manifest) in the crate graph.
use hyper_util as _;

pub use fernanzeiger_ha::HaConfig;
pub use fernanzeiger_voice::VoiceConfig as HubVoiceConfig;
pub use layout::{
    empty_layout, load_template, load_templates, parse_template, Layouts, LoadedTemplates,
};
pub use mdns::advertise;

#[cfg(feature = "whistle")]
use fernanzeiger_voice::WhistleStt;

/// Shared Whistle engine (process-global underneath; mutex serialises calls).
#[cfg(feature = "whistle")]
pub(crate) type SharedWhistle = Arc<Mutex<WhistleStt>>;

#[derive(Clone)]
pub struct AppState {
    catalog: catalog::Catalog,
    feeds: feeds::Feeds,
    directory: frames::FrameDirectory,
    inbox: inbox::Inbox,
    api_token: Option<String>,
    api_on_hub: bool,
    mcp_hosts: Vec<String>,
    ha: Option<fernanzeiger_ha::HaHandle>,
    voice: Option<VoiceConfig>,
    /// HA-derived Whistle keywords; refreshed when the catalog changes.
    stt_keywords: KeywordBag,
    #[cfg(feature = "whistle")]
    whistle: Option<SharedWhistle>,
    layouts: Layouts,
}

impl AppState {
    /// Hub with an empty snapshot and `home_assistant_not_configured` acks.
    pub fn standalone() -> Self {
        let directory = frames::FrameDirectory::new();
        Self {
            catalog: catalog::Catalog::new(),
            feeds: feeds::Feeds::new(),
            inbox: inbox::Inbox::new(directory.clone()),
            directory,
            api_token: None,
            api_on_hub: false,
            mcp_hosts: Vec::new(),
            ha: None,
            voice: None,
            stt_keywords: KeywordBag::new(),
            #[cfg(feature = "whistle")]
            whistle: None,
            layouts: Layouts::single(layout::empty_layout()),
        }
    }

    /// Enable `/audio` with the given Wyoming / Whistle and token settings.
    pub fn enable_voice(&mut self, config: VoiceConfig) {
        #[cfg(feature = "whistle")]
        {
            self.whistle = None;
            if let Some(path) = config.whistle_weights.as_ref() {
                match WhistleStt::open(path, self.stt_keywords.clone()) {
                    Ok(engine) => {
                        eprintln!("voice STT: Whistle FFI ({})", path.display());
                        self.whistle = Some(Arc::new(Mutex::new(engine)));
                        self.spawn_keyword_refresh();
                    }
                    Err(err) => {
                        eprintln!(
                            "voice STT: Whistle load failed ({err}); falling back to Wyoming ASR if configured"
                        );
                    }
                }
            }
        }
        #[cfg(not(feature = "whistle"))]
        if config.whistle_weights.is_some() {
            eprintln!(
                "voice STT: FERNANZEIGER_WHISTLE_WEIGHTS set but hub built without `whistle` feature"
            );
        }
        self.voice = Some(config);
    }

    pub(crate) fn voice(&self) -> Option<&VoiceConfig> {
        self.voice.as_ref()
    }

    pub(crate) fn stt_keywords(&self) -> &KeywordBag {
        &self.stt_keywords
    }

    #[cfg(feature = "whistle")]
    pub(crate) fn whistle(&self) -> Option<SharedWhistle> {
        self.whistle.clone()
    }

    /// Keep Whistle keywords in sync with HA entity names (plan auto-refresh).
    #[cfg(feature = "whistle")]
    fn spawn_keyword_refresh(&self) {
        let catalog = self.catalog.clone();
        let keywords = self.stt_keywords.clone();
        refresh_keywords_from_catalog(&catalog, &keywords);
        let mut events = catalog.subscribe();
        tokio::spawn(async move {
            loop {
                match events.recv().await {
                    Ok(_) => refresh_keywords_from_catalog(&catalog, &keywords),
                    Err(tokio::sync::broadcast::error::RecvError::Lagged(_)) => {
                        refresh_keywords_from_catalog(&catalog, &keywords);
                    }
                    Err(tokio::sync::broadcast::error::RecvError::Closed) => break,
                }
            }
        });
    }

    pub(crate) fn ha(&self) -> Option<&fernanzeiger_ha::HaHandle> {
        self.ha.as_ref()
    }

    /// Turn on `/api/v1`. `on_hub_port` mounts it beside `/frame`; otherwise the
    /// caller serves [`api_router`] on its own listener.
    pub fn enable_api(&mut self, token: impl Into<String>, on_hub_port: bool) {
        let token = token.into();
        if token.is_empty() {
            self.api_token = None;
            self.api_on_hub = false;
            return;
        }
        self.api_token = Some(token);
        self.api_on_hub = on_hub_port;
    }

    pub fn api_token(&self) -> Option<&str> {
        self.api_token.as_deref()
    }

    /// `Host` values `/mcp` accepts, such as `hub.local:8787`. Empty (the
    /// default) accepts any host, because the bearer token is the gate.
    pub fn set_mcp_allowed_hosts(&mut self, hosts: impl IntoIterator<Item = impl Into<String>>) {
        self.mcp_hosts = hosts.into_iter().map(Into::into).collect();
    }

    pub(crate) fn mcp_allowed_hosts(&self) -> &[String] {
        &self.mcp_hosts
    }

    pub(crate) fn directory(&self) -> frames::FrameDirectory {
        self.directory.clone()
    }

    pub(crate) fn catalog(&self) -> catalog::Catalog {
        self.catalog.clone()
    }

    pub(crate) fn inbox(&self) -> inbox::Inbox {
        self.inbox.clone()
    }

    pub(crate) fn tick_messages(&self) {
        self.inbox.tick();
    }

    /// Decide when it is quiet hours for messages. The default reads the clock
    /// of the machine (22:00 to 07:00); a test sets it so it does not depend on
    /// the time of day.
    pub fn set_quiet_hours(&mut self, quiet: impl Fn() -> bool + Send + Sync + 'static) {
        self.inbox = self.inbox.clone().with_quiet(std::sync::Arc::new(quiet));
    }

    /// Send one template to every frame after its `hello`.
    pub fn set_layout(&mut self, layout: Config) {
        self.set_layouts(Layouts::single(layout));
    }

    /// Replace the templates sent after each `hello`: one per frame, and the
    /// fallback for every other frame.
    pub fn set_layouts(&mut self, layouts: Layouts) {
        self.layouts = layouts;
        self.start_feeds();
    }

    /// Poll forecasts and calendar events when both Home Assistant and a template exist.
    fn start_feeds(&self) {
        let Some(ha) = self.ha.clone() else {
            return;
        };
        self.feeds.follow(
            ha,
            self.layouts.weather_entity_ids(),
            self.layouts.calendar_entity_ids(),
        );
    }

    /// Spawn the Home Assistant client and feed its entities into the catalog.
    ///
    /// The handle is installed before the router clones this state.
    pub fn with_home_assistant(config: HaConfig) -> Self {
        let mut state = Self::standalone();
        let client = fernanzeiger_ha::HaClient::spawn(config);
        state.ha = Some(client.handle());
        state.catalog.follow(client);
        state.start_feeds();
        state
    }
}

#[cfg(feature = "whistle")]
fn refresh_keywords_from_catalog(catalog: &catalog::Catalog, keywords: &KeywordBag) {
    let (_generation, entities) = catalog.snapshot();
    let names: Vec<String> = entities.into_iter().map(|e| e.name).collect();
    let next = fernanzeiger_voice::normalize_keywords(names);
    keywords.replace(next);
}

/// Classify one inbound frame message.
///
/// [`Accept::Reject`] is the envelope to write back. The session closes after
/// the fatal codes in [`fernanzeiger_proto::ErrorCode::closes_session`].
pub fn accept_frame_message(raw: &str, outbound_seq: u64) -> Accept {
    accept_inbound(raw, outbound_seq)
}

pub fn app() -> Router {
    router(AppState::standalone())
}

pub fn router(state: AppState) -> Router {
    let mut router = Router::new()
        .route("/health", get(health))
        .route("/frame", get(frame_socket));
    if state.api_on_hub {
        router = router.merge(api::routes(&state));
    }
    router = router.merge(audio::routes(&state));
    router.with_state(state)
}

/// API routes only. Used when `FERNANZEIGER_API_BIND` is its own address.
pub fn api_router(state: AppState) -> Router {
    api::routes(&state).with_state(state)
}

/// Serve a standalone hub on an already-bound listener.
pub async fn serve_on(listener: TcpListener) -> std::io::Result<()> {
    axum::serve(listener, app()).await
}

/// Serve `state` on an already-bound listener.
pub async fn serve_with(listener: TcpListener, state: AppState) -> std::io::Result<()> {
    let ticking = state.clone();
    tokio::spawn(async move {
        let mut interval = tokio::time::interval(std::time::Duration::from_millis(200));
        loop {
            interval.tick().await;
            ticking.tick_messages();
        }
    });
    axum::serve(listener, router(state)).await
}

async fn frame_socket(State(state): State<AppState>, ws: WebSocketUpgrade) -> impl IntoResponse {
    let directory = state.directory.clone();
    let inbox = state.inbox.clone();
    let catalog = state.catalog.clone();
    let ha = state.ha.clone();
    let layouts = state.layouts.clone();
    let feeds = state.feeds.clone();
    ws.on_upgrade(move |socket| session::run(socket, directory, inbox, catalog, ha, layouts, feeds))
}

async fn health(State(state): State<AppState>) -> Json<Value> {
    Json(json!({
        "ok": true,
        "service": "fernanzeiger-hub",
        "protocol": PROTOCOL_VERSION,
        "entities": state.catalog.len(),
        "frames": state.directory.len(),
        "voice": state.voice.is_some(),
    }))
}

#[cfg(test)]
mod tests {
    use super::*;
    use axum::body::Body;
    use axum::http::{Request, StatusCode};
    use http_body_util::BodyExt;
    use tower::ServiceExt;

    #[tokio::test]
    async fn health_reports_the_protocol_version() {
        let response = app()
            .oneshot(
                Request::builder()
                    .uri("/health")
                    .body(Body::empty())
                    .unwrap(),
            )
            .await
            .unwrap();

        assert_eq!(response.status(), StatusCode::OK);
        let bytes = response.into_body().collect().await.unwrap().to_bytes();
        let body: Value = serde_json::from_slice(&bytes).unwrap();
        assert_eq!(body["ok"], json!(true));
        assert_eq!(body["service"], "fernanzeiger-hub");
        assert_eq!(body["protocol"], PROTOCOL_VERSION);
        assert_eq!(body["entities"], 0);
        assert_eq!(body["frames"], 0);
        assert_eq!(body["voice"], false);
    }

    #[test]
    fn mismatched_version_is_an_error_reply() {
        let accept = accept_frame_message(r#"{"t":"hello","v":9,"seq":1}"#, 1);
        let Accept::Reject(envelope) = accept else {
            panic!("v9 must be rejected");
        };
        assert_eq!(envelope.t, "error");
        assert_eq!(envelope.v, PROTOCOL_VERSION);
        assert_eq!(envelope.seq, 1);
        let body = envelope.body.expect("error body");
        assert_eq!(body["code"], "version_mismatch");
        assert_eq!(body["peer_v"], 9);
    }

    #[test]
    fn store_kinds_match_protocol_kinds() {
        use fernanzeiger_core::EntityKind as StoreKind;
        use fernanzeiger_proto::EntityKind as WireKind;

        let pairs = [
            (StoreKind::Light, WireKind::Light),
            (StoreKind::Switch, WireKind::Switch),
            (StoreKind::Sensor, WireKind::Sensor),
            (StoreKind::BinarySensor, WireKind::BinarySensor),
            (StoreKind::Climate, WireKind::Climate),
            (StoreKind::Scene, WireKind::Scene),
            (StoreKind::Cover, WireKind::Cover),
            (StoreKind::Fan, WireKind::Fan),
            (StoreKind::Todo, WireKind::Todo),
        ];
        for (store, wire) in pairs {
            assert_eq!(
                serde_json::Value::String(store.as_wire_name().to_string()),
                serde_json::to_value(wire).unwrap()
            );
        }
    }
}
