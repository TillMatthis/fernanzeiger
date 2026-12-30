//! HTTP entrypoint for the hub.
//!
//! `/frame` is the panel WebSocket. The process also advertises
//! `_fernanzeiger._tcp` when it is started from `main`. `/api/v1` is mounted
//! when `FERNANZEIGER_API_TOKEN` is set. `/mcp` is mounted with it and calls the same functions.
//! `/audio` is mounted when voice env (`FERNANZEIGER_AUDIO_TOKEN` plus TTS and
//! either Wyoming ASR or Whistle weights) is set; see `docs/voice-plan.md`.

#![forbid(unsafe_code)]

mod api;
mod assets;
mod audio;
mod catalog;
mod crash;
mod feeds;
mod firmware;
mod frames;
mod inbox;
mod layout;
mod mcp;
mod mdns;
mod pairing;
mod session;

use std::collections::HashMap;
use std::sync::{Arc, Mutex};

use axum::extract::ws::WebSocketUpgrade;
use axum::extract::State;
use axum::response::IntoResponse;
use axum::routing::get;
use axum::{Json, Router};
use fernanzeiger_proto::{accept_inbound, Accept, Config, PROTOCOL_VERSION};
use fernanzeiger_voice::{
    tool_schema_fingerprint, ChatBrain, CorrectionBag, HaToolEntity, KeywordBag,
    OpenAiCompatibleChat, ToolBag, VoiceConfig, VoiceSession,
};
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

#[cfg(feature = "tinyasr")]
use fernanzeiger_voice::TinyAsrStt;
#[cfg(feature = "whistle")]
use fernanzeiger_voice::{NeedleRouter, WhistleStt};

/// Shared Whistle engine (process-global underneath; mutex serialises calls).
#[cfg(feature = "whistle")]
pub(crate) type SharedWhistle = Arc<Mutex<WhistleStt>>;

/// Shared Needle router (same Cactus process lock as Whistle).
#[cfg(feature = "whistle")]
pub(crate) type SharedNeedle = Arc<Mutex<NeedleRouter>>;

/// Shared tinyasr engine (models loaded once; mutex serialises decodes).
#[cfg(feature = "tinyasr")]
pub(crate) type SharedTinyAsr = Arc<Mutex<TinyAsrStt>>;

pub(crate) type SharedChat = Arc<OpenAiCompatibleChat>;

/// Per-frame voice sessions (listen / quiet / confirm / chat follow-up).
pub(crate) type VoiceSessions = Arc<Mutex<HashMap<String, VoiceSession>>>;

#[derive(Clone)]
pub struct AppState {
    catalog: catalog::Catalog,
    feeds: feeds::Feeds,
    directory: frames::FrameDirectory,
    inbox: inbox::Inbox,
    api_token: Option<String>,
    api_on_hub: bool,
    mcp_hosts: Vec<String>,
    backend: Option<std::sync::Arc<dyn fernanzeiger_core::Backend>>,
    voice: Option<VoiceConfig>,
    /// HA-derived Whistle keywords; refreshed when the catalog changes.
    stt_keywords: KeywordBag,
    /// HA-derived transcript-correction vocabulary; refreshed with the catalog
    /// for every STT backend (not only Whistle).
    stt_correction: CorrectionBag,
    /// Needle tool schema from HA; refreshed with keywords.
    tool_bag: ToolBag,
    voice_sessions: VoiceSessions,
    /// TOFU pairing: paired frames (persisted) and pending approvals (memory).
    pairing: pairing::Pairing,
    /// One active `/audio` connection per frame; guards the voice-session race.
    audio_connections: audio::AudioConnections,
    chat: Option<SharedChat>,
    #[cfg(feature = "whistle")]
    whistle: Option<SharedWhistle>,
    #[cfg(feature = "whistle")]
    needle: Option<SharedNeedle>,
    #[cfg(feature = "tinyasr")]
    tinyasr: Option<SharedTinyAsr>,
    layouts: Layouts,
    /// The weather/calendar entity ids the feed poller was last started with.
    feed_ids: Arc<std::sync::RwLock<(Vec<String>, Vec<String>)>>,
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
            backend: None,
            voice: None,
            stt_keywords: KeywordBag::new(),
            stt_correction: CorrectionBag::new(),
            tool_bag: ToolBag::new(),
            voice_sessions: Arc::new(Mutex::new(HashMap::new())),
            pairing: pairing::Pairing::open_in_memory(),
            audio_connections: audio::AudioConnections::default(),
            chat: None,
            #[cfg(feature = "whistle")]
            whistle: None,
            #[cfg(feature = "whistle")]
            needle: None,
            #[cfg(feature = "tinyasr")]
            tinyasr: None,
            layouts: Layouts::single(layout::empty_layout()),
            feed_ids: Arc::new(std::sync::RwLock::new((Vec::new(), Vec::new()))),
        }
    }

    /// Enable `/audio` with the given Wyoming / Whistle / Needle / Chat settings.
    pub fn enable_voice(&mut self, config: VoiceConfig) {
        self.chat = None;
        if let Some(chat_cfg) = config.chat.clone() {
            match OpenAiCompatibleChat::new(chat_cfg) {
                Ok(chat) => {
                    eprintln!("voice ChatBrain: {} ({})", chat.name(), chat.keyword());
                    self.chat = Some(Arc::new(chat));
                }
                Err(err) => eprintln!("voice ChatBrain: init failed ({err})"),
            }
        }

        #[cfg(feature = "whistle")]
        {
            self.whistle = None;
            self.needle = None;
            let mut started_refresh = false;
            if let Some(path) = config.whistle_weights.as_ref() {
                match WhistleStt::open(path, self.stt_keywords.clone()) {
                    Ok(engine) => {
                        eprintln!("voice STT: Whistle FFI ({})", path.display());
                        self.whistle = Some(Arc::new(Mutex::new(engine)));
                        started_refresh = true;
                    }
                    Err(err) => {
                        eprintln!(
                            "voice STT: Whistle load failed ({err}); falling back to Wyoming ASR if configured"
                        );
                    }
                }
            }
            if let Some(path) = config.needle_weights.as_ref() {
                refresh_tools_from_catalog(&self.catalog, &self.tool_bag);
                match NeedleRouter::open(path, self.tool_bag.clone()) {
                    Ok(engine) => {
                        eprintln!(
                            "voice Router: Needle FFI ({}) tools={}",
                            path.display(),
                            self.tool_bag.len()
                        );
                        self.needle = Some(Arc::new(Mutex::new(engine)));
                        started_refresh = true;
                    }
                    Err(err) => {
                        eprintln!("voice Router: Needle load failed ({err}); HA-miss stays local");
                    }
                }
            }
            if started_refresh {
                self.spawn_voice_catalog_refresh(config.needle_weights.clone());
            }
        }
        #[cfg(not(feature = "whistle"))]
        {
            if config.whistle_weights.is_some() {
                eprintln!(
                    "voice STT: FERNANZEIGER_WHISTLE_WEIGHTS set but hub built without `whistle` feature"
                );
            }
            if config.needle_weights.is_some() {
                eprintln!(
                    "voice Router: FERNANZEIGER_NEEDLE_WEIGHTS set but hub built without `whistle` feature"
                );
            }
            // Still refresh tool bag for diagnostics / future adapters.
            refresh_tools_from_catalog(&self.catalog, &self.tool_bag);
            self.spawn_tool_refresh_only();
        }
        #[cfg(feature = "tinyasr")]
        {
            self.tinyasr = None;
            if config.prefers_tinyasr() {
                let model = config
                    .tinyasr_model
                    .clone()
                    .expect("prefers_tinyasr requires a model path");
                let vad = config
                    .tinyasr_vad_path()
                    .expect("prefers_tinyasr requires a model path");
                match TinyAsrStt::open(&model, &vad, config.tinyasr_threads, &config.language) {
                    Ok(engine) => {
                        eprintln!(
                            "voice STT: tinyasr (model {}, vad {}, lang {}, threads {})",
                            model.display(),
                            vad.display(),
                            engine.language(),
                            config.tinyasr_threads
                        );
                        self.tinyasr = Some(Arc::new(Mutex::new(engine)));
                    }
                    Err(err) => {
                        eprintln!(
                            "voice STT: tinyasr load failed ({err}); falling back to Whistle / Wyoming ASR if configured"
                        );
                    }
                }
            }
        }
        #[cfg(not(feature = "tinyasr"))]
        {
            if config.prefers_tinyasr() {
                eprintln!(
                    "voice STT: FERNANZEIGER_TINYASR_MODEL set but hub built without `tinyasr` feature; using Whistle / Wyoming ASR"
                );
            }
        }
        // Transcript correction gets the HA names for every STT backend.
        self.spawn_correction_catalog_refresh();
        self.voice = Some(config);
    }

    pub(crate) fn voice(&self) -> Option<&VoiceConfig> {
        self.voice.as_ref()
    }

    pub(crate) fn stt_keywords(&self) -> &KeywordBag {
        &self.stt_keywords
    }

    pub(crate) fn stt_correction(&self) -> &CorrectionBag {
        &self.stt_correction
    }

    pub(crate) fn tool_bag(&self) -> &ToolBag {
        &self.tool_bag
    }

    pub(crate) fn voice_sessions(&self) -> VoiceSessions {
        Arc::clone(&self.voice_sessions)
    }

    pub(crate) fn pairing(&self) -> pairing::Pairing {
        self.pairing.clone()
    }

    pub(crate) fn audio_connections(&self) -> audio::AudioConnections {
        self.audio_connections.clone()
    }

    /// Turn on TOFU pairing. `required` rejects `hello` without a valid token;
    /// `file` persists the paired frames (token hashes only).
    pub fn set_pairing(&mut self, required: bool, file: Option<std::path::PathBuf>) {
        let mode = if required {
            pairing::PairingMode::Required
        } else {
            pairing::PairingMode::Open
        };
        self.pairing = pairing::Pairing::new(mode, file);
    }

    pub(crate) fn chat(&self) -> Option<SharedChat> {
        self.chat.clone()
    }

    #[cfg(feature = "whistle")]
    pub(crate) fn whistle(&self) -> Option<SharedWhistle> {
        self.whistle.clone()
    }

    #[cfg(feature = "whistle")]
    pub(crate) fn needle(&self) -> Option<SharedNeedle> {
        self.needle.clone()
    }

    #[cfg(feature = "tinyasr")]
    pub(crate) fn tinyasr(&self) -> Option<SharedTinyAsr> {
        self.tinyasr.clone()
    }

    /// Keep Whistle keywords + Needle tool schema in sync with HA (plan auto-refresh).
    #[cfg(feature = "whistle")]
    fn spawn_voice_catalog_refresh(&self, needle_weights: Option<std::path::PathBuf>) {
        let catalog = self.catalog.clone();
        let keywords = self.stt_keywords.clone();
        let tools = self.tool_bag.clone();
        let needle = self.needle.clone();
        // Subscribe before the seed rebuild so catalog events during seeding are
        // queued (broadcast drops with zero receivers). Seed rebuild is required
        // because subscribe only sees *future* events: a snapshot that arrived
        // before this point left Needle on an empty/stale schema with no further
        // HA churn — perpetual NeedleReject after house_miss.
        let mut events = catalog.subscribe();
        refresh_keywords_from_catalog(&catalog, &keywords);
        refresh_tools_from_catalog(&catalog, &tools);
        let mut last_fp = None;
        rebuild_needle_tools(&tools, &needle, needle_weights.as_deref(), &mut last_fp);
        tokio::spawn(async move {
            loop {
                match events.recv().await {
                    Ok(_) | Err(tokio::sync::broadcast::error::RecvError::Lagged(_)) => {}
                    Err(tokio::sync::broadcast::error::RecvError::Closed) => break,
                }
                // Coalesce HA state storms: many deltas often share one schema.
                tokio::time::sleep(std::time::Duration::from_millis(400)).await;
                loop {
                    match events.try_recv() {
                        Ok(_) => {}
                        Err(tokio::sync::broadcast::error::TryRecvError::Lagged(_)) => {}
                        Err(
                            tokio::sync::broadcast::error::TryRecvError::Empty
                            | tokio::sync::broadcast::error::TryRecvError::Closed,
                        ) => break,
                    }
                }
                refresh_keywords_from_catalog(&catalog, &keywords);
                refresh_tools_from_catalog(&catalog, &tools);
                rebuild_needle_tools(&tools, &needle, needle_weights.as_deref(), &mut last_fp);
            }
        });
    }

    #[cfg(not(feature = "whistle"))]
    fn spawn_tool_refresh_only(&self) {
        let catalog = self.catalog.clone();
        let tools = self.tool_bag.clone();
        refresh_tools_from_catalog(&catalog, &tools);
        let mut events = catalog.subscribe();
        tokio::spawn(async move {
            while let Ok(_) | Err(tokio::sync::broadcast::error::RecvError::Lagged(_)) =
                events.recv().await
            {
                refresh_tools_from_catalog(&catalog, &tools);
            }
        });
    }

    /// Keep the transcript-correction vocabulary in sync with HA. Runs for
    /// every STT backend — the Whistle keyword refresh is whistle-only.
    fn spawn_correction_catalog_refresh(&self) {
        let catalog = self.catalog.clone();
        let correction = self.stt_correction.clone();
        // Subscribe before the seed rebuild so catalog events during seeding
        // are queued (broadcast drops with zero receivers).
        let mut events = catalog.subscribe();
        refresh_correction_from_catalog(&catalog, &correction);
        tokio::spawn(async move {
            loop {
                match events.recv().await {
                    Ok(_) | Err(tokio::sync::broadcast::error::RecvError::Lagged(_)) => {}
                    Err(tokio::sync::broadcast::error::RecvError::Closed) => break,
                }
                // Coalesce HA state storms like the keyword refresh does.
                tokio::time::sleep(std::time::Duration::from_millis(400)).await;
                loop {
                    match events.try_recv() {
                        Ok(_) => {}
                        Err(tokio::sync::broadcast::error::TryRecvError::Lagged(_)) => {}
                        Err(
                            tokio::sync::broadcast::error::TryRecvError::Empty
                            | tokio::sync::broadcast::error::TryRecvError::Closed,
                        ) => break,
                    }
                }
                refresh_correction_from_catalog(&catalog, &correction);
            }
        });
    }

    /// The home-automation upstream (HA today; the port for ioBroker/KNX later).
    pub fn backend(&self) -> Option<&std::sync::Arc<dyn fernanzeiger_core::Backend>> {
        self.backend.as_ref()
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

    pub(crate) fn layouts(&self) -> &Layouts {
        &self.layouts
    }

    /// Poll forecasts and calendar events when both Home Assistant and a template exist.
    fn start_feeds(&self) {
        let Some(backend) = self.backend.clone() else {
            return;
        };
        let weather = self.layouts.weather_entity_ids();
        let calendars = self.layouts.calendar_entity_ids();
        *self.feed_ids.write().expect("feed ids") = (weather.clone(), calendars.clone());
        self.feeds.follow(backend, weather, calendars);
    }

    /// Store a validated per-frame template, restart the feed poller when its
    /// entity ids moved, and push the new `config` to the frame when connected.
    /// Returns the frames the config was delivered to.
    pub(crate) fn set_frame_template(
        &self,
        frame_id: &str,
        config: fernanzeiger_proto::Config,
    ) -> Vec<String> {
        self.layouts.set_frame(frame_id.to_string(), config);
        self.restart_feeds_if_ids_changed();
        self.deliver_config(frame_id)
    }

    /// Remove a per-frame template (the frame falls back). `None` when none was
    /// stored; otherwise the frames the new `config` was delivered to.
    pub(crate) fn remove_frame_template(&self, frame_id: &str) -> Option<Vec<String>> {
        if !self.layouts.remove_frame(frame_id) {
            return None;
        }
        self.restart_feeds_if_ids_changed();
        Some(self.deliver_config(frame_id))
    }

    fn restart_feeds_if_ids_changed(&self) {
        let Some(backend) = self.backend.clone() else {
            return;
        };
        let weather = self.layouts.weather_entity_ids();
        let calendars = self.layouts.calendar_entity_ids();
        let mut known = self.feed_ids.write().expect("feed ids");
        if *known == (weather.clone(), calendars.clone()) {
            return;
        }
        *known = (weather.clone(), calendars.clone());
        drop(known);
        eprintln!("templates changed: restarting the weather/calendar poller");
        self.feeds.follow(backend, weather, calendars);
    }

    /// Recompute the frame's `config` from its last `hello` and push it.
    fn deliver_config(&self, frame_id: &str) -> Vec<String> {
        let Some(info) = self
            .directory
            .list()
            .into_iter()
            .find(|frame| frame.id == frame_id)
        else {
            return Vec::new();
        };
        let config = self.layouts.config_for(&frames::hello_of(&info));
        match self.directory.send_config(frame_id, config) {
            frames::AssistDelivery::Sent { delivered, .. } => delivered,
            _ => Vec::new(),
        }
    }

    /// Spawn the Home Assistant client and feed its entities into the catalog.
    ///
    /// The handle is installed before the router clones this state.
    pub fn with_home_assistant(config: HaConfig) -> Self {
        let mut state = Self::standalone();
        let client = fernanzeiger_ha::HaClient::spawn(config);
        let backend: std::sync::Arc<dyn fernanzeiger_core::Backend> =
            std::sync::Arc::new(fernanzeiger_ha::HaBackend::new(client));
        state.catalog.follow(backend.clone());
        state.backend = Some(backend);
        state.start_feeds();
        state
    }
}

#[cfg(feature = "whistle")]
fn refresh_keywords_from_catalog(catalog: &catalog::Catalog, keywords: &KeywordBag) {
    let (_generation, entities) = catalog.snapshot();
    let registries = catalog.registries();
    // Entity names + HA area registry labels (areas/aliases of this house) +
    // Assist entity aliases + fixed DE core lemmas (plan keyword hygiene).
    let labels = fernanzeiger_voice::HaCatalogLabels {
        entity_names: entities.into_iter().map(|e| e.name).collect(),
        area_labels: registries.area_labels(),
        entity_aliases: registries.all_entity_aliases(),
    };
    let next = fernanzeiger_voice::stt_keywords_from_ha_catalog(labels);
    // Skip replace/log when unchanged — HA state churn would otherwise spam every delta.
    if keywords.snapshot() == next {
        return;
    }
    let count = next.len();
    let sample =
        fernanzeiger_voice::format_keyword_sample(&next, fernanzeiger_voice::KEYWORD_LOG_SAMPLE);
    keywords.replace(next);
    if count == 0 {
        eprintln!("voice STT: keyword refresh WARN empty bag (no HA names / core lemmas)");
    } else {
        eprintln!("voice STT: keyword refresh ok (keywords={count}) sample=[{sample}]");
    }
}

/// Correction vocabulary from the HA catalog (area labels, entity names,
/// aliases) plus the fixed DE command words. Not feature-gated: correction
/// must work for the tinyasr backend and without the whistle feature.
fn refresh_correction_from_catalog(catalog: &catalog::Catalog, correction: &CorrectionBag) {
    let (_generation, entities) = catalog.snapshot();
    let registries = catalog.registries();
    let labels = fernanzeiger_voice::HaCatalogLabels {
        entity_names: entities.into_iter().map(|e| e.name).collect(),
        area_labels: registries.area_labels(),
        entity_aliases: registries.all_entity_aliases(),
    };
    let next = fernanzeiger_voice::CorrectionVocabulary::from_ha_catalog(labels);
    // Skip replace/log when unchanged — HA state churn would otherwise spam every delta.
    if correction.snapshot() == next {
        return;
    }
    let count = next.len();
    correction.replace(next);
    eprintln!("voice STT correction: vocabulary refresh ok (entries={count})");
}

fn refresh_tools_from_catalog(catalog: &catalog::Catalog, tools: &ToolBag) {
    let (_generation, entities) = catalog.snapshot();
    let registries = catalog.registries();
    let ha: Vec<HaToolEntity> = entities
        .into_iter()
        .map(|e| {
            let domain =
                e.id.split_once('.')
                    .map(|(d, _)| d.to_string())
                    .unwrap_or_else(|| "unknown".to_string());
            HaToolEntity {
                id: e.id.clone(),
                domain,
                name: e.name,
                device_class: e.device_class,
                area: registries.entity_area_name(&e.id),
                aliases: registries.entity_aliases(&e.id),
            }
        })
        .collect();
    tools.replace_from_ha_with_areas(ha, registries.area_labels());
}

/// Rebuild Needle's conversation prefix from the current [`ToolBag`].
///
/// Skips the expensive drop/rebuild when the tool schema fingerprint is unchanged
/// (HA state churn otherwise spammed `tool refresh ok` and emptied the Needle slot).
/// [`NeedleRouter::refresh_tools`] restores the previous schema if the new open
/// fails — a bare empty slot after #79/#82 caused dominant `NeedleUnavailable`.
#[cfg(feature = "whistle")]
fn rebuild_needle_tools(
    tools: &ToolBag,
    needle: &Option<SharedNeedle>,
    weights: Option<&std::path::Path>,
    last_fingerprint: &mut Option<String>,
) {
    let (Some(weights), Some(shared)) = (weights, needle) else {
        return;
    };
    let snapshot = tools.snapshot();
    let fingerprint = tool_schema_fingerprint(&snapshot);
    if last_fingerprint.as_ref() == Some(&fingerprint) {
        return;
    }
    let Ok(mut engine) = shared.lock() else {
        eprintln!("voice Router: tool refresh failed (needle lock poisoned)");
        return;
    };
    match engine.refresh_tools(weights) {
        Ok(()) => {
            let names: Vec<&str> = snapshot.iter().map(|t| t.name.as_str()).collect();
            eprintln!(
                "voice Router: tool refresh ok (tools={}) names=[{}]",
                snapshot.len(),
                names.join(", ")
            );
            *last_fingerprint = Some(fingerprint);
        }
        Err(err) => {
            let alive = engine.has_engine();
            eprintln!("voice Router: tool refresh failed ({err}); engine_alive={alive}");
            // Do not adopt the new fingerprint: retry when the catalog settles.
            // If recovery restored the previous schema, turns can still route.
        }
    }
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
            ticking.pairing().sweep();
        }
    });
    axum::serve(listener, router(state)).await
}

async fn frame_socket(State(state): State<AppState>, ws: WebSocketUpgrade) -> impl IntoResponse {
    let directory = state.directory.clone();
    let inbox = state.inbox.clone();
    let catalog = state.catalog.clone();
    let backend = state.backend.clone();
    let layouts = state.layouts.clone();
    let feeds = state.feeds.clone();
    let pairing = state.pairing();
    ws.on_upgrade(move |socket| {
        session::run(
            socket,
            session::SessionContext {
                directory,
                inbox,
                catalog,
                backend,
                layouts,
                feeds,
                pairing,
            },
        )
    })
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
