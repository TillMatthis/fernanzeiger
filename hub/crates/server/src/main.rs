//! Bind the hub HTTP server.
//!
//! `FERNANZEIGER_BIND` overrides the listen address (default `0.0.0.0:8787`).
//! `FERNANZEIGER_BACKEND` selects the upstream (default `ha`; unknown names warn and run
//! without one). `FERNANZEIGER_HA_URL` and `FERNANZEIGER_HA_TOKEN` connect Home Assistant.
//! Either one missing leaves the snapshot empty. `FERNANZEIGER_TEMPLATES` is a
//! directory with one `<frame_id>.json` per frame. `FERNANZEIGER_TEMPLATE` is
//! the template file for every other frame (`FERNANZEIGER_LAYOUT` is the same
//! path if `TEMPLATE` is unset). Nothing set means an empty `config`. mDNS
//! failure does not stop the HTTP server.
//!
//! Voice (`/audio`): `FERNANZEIGER_AUDIO_TOKEN`, `FERNANZEIGER_WYOMING_TTS`,
//! and an STT backend — tinyasr (`FERNANZEIGER_TINYASR_MODEL`, default selectable
//! via `FERNANZEIGER_STT_BACKEND`), Whistle (`FERNANZEIGER_WHISTLE_WEIGHTS`),
//! or Wyoming ASR (`FERNANZEIGER_WYOMING_ASR`). See `docs/voice-concept.md`
//! and `docs/hub.md`.
//!
//! Firmware (`/api/v1/firmware/…`): `FERNANZEIGER_FIRMWARE_DIR` is a directory with one
//! `<board>.bin` per board plus an optional `<board>.json` (`{"version": "x.y.z", "sha256": "…"}`).
//! Frames poll it for OTA updates (E6).
//!
//! Pairing: `FERNANZEIGER_PAIRING` is `open` (default, legacy: any `hello` is
//! accepted) or `required` (a frame must present the token issued after the
//! user approved it via `/api/v1/pairing`). `FERNANZEIGER_FRAMES_FILE` is where
//! paired frames are persisted (default `frames.json`, token hashes only).

#![forbid(unsafe_code)]

use std::env;

use fernanzeiger_ha::HaConfig;
use fernanzeiger_server::{
    advertise, api_router, empty_layout, load_template, load_templates, serve_with, AppState,
    HubVoiceConfig, Layouts,
};
use std::path::Path;
use tokio::net::TcpListener;

const DEFAULT_BIND: &str = "0.0.0.0:8787";

fn template_path() -> Option<String> {
    env::var("FERNANZEIGER_TEMPLATE")
        .ok()
        .filter(|path| !path.is_empty())
        .or_else(|| {
            env::var("FERNANZEIGER_LAYOUT")
                .ok()
                .filter(|path| !path.is_empty())
        })
}

fn templates_dir() -> Option<String> {
    env::var("FERNANZEIGER_TEMPLATES")
        .ok()
        .filter(|path| !path.is_empty())
}

/// The template of every frame that has no file of its own.
fn read_layout() -> fernanzeiger_proto::Config {
    let Some(path) = template_path() else {
        eprintln!("FERNANZEIGER_TEMPLATE is unset; a frame without its own template gets none");
        return empty_layout();
    };
    match load_template(Path::new(&path)) {
        Ok(layout) => {
            let pages = layout
                .template
                .as_ref()
                .map(|template| template.pages.len())
                .unwrap_or(0);
            eprintln!("template loaded from {path} ({pages} pages)");
            layout
        }
        Err(err) => {
            eprintln!("template file {path} failed ({err}); sending no template");
            empty_layout()
        }
    }
}

fn read_layouts() -> Layouts {
    let fallback = read_layout();
    let Some(dir) = templates_dir() else {
        return Layouts::single(fallback);
    };
    match load_templates(Path::new(&dir)) {
        Ok(loaded) => {
            for (path, err) in &loaded.skipped {
                eprintln!("template file {} skipped ({err})", path.display());
            }
            let ids: Vec<&str> = loaded.frames.keys().map(String::as_str).collect();
            eprintln!(
                "templates loaded from {dir}: {} ({})",
                loaded.frames.len(),
                ids.join(", ")
            );
            Layouts::new(fallback, loaded.frames)
        }
        Err(err) => {
            eprintln!("FERNANZEIGER_TEMPLATES {err}; using only FERNANZEIGER_TEMPLATE");
            Layouts::single(fallback)
        }
    }
}

#[tokio::main]
async fn main() {
    let bind = env::var("FERNANZEIGER_BIND").unwrap_or_else(|_| DEFAULT_BIND.to_string());
    let listener = TcpListener::bind(&bind)
        .await
        .unwrap_or_else(|err| panic!("failed to bind {bind}: {err}"));
    let local = listener
        .local_addr()
        .unwrap_or_else(|err| panic!("failed to read the bound address: {err}"));
    // W5: the backend is selectable, HA first. Unknown names warn and run without a backend.
    let backend_name = env::var("FERNANZEIGER_BACKEND").unwrap_or_else(|_| "ha".to_string());
    let mut state = match backend_name.as_str() {
        "ha" => match HaConfig::from_env() {
            Some(config) => {
                eprintln!(
                    "backend=ha: home assistant client started for {}",
                    config.url()
                );
                AppState::with_home_assistant(config)
            }
            None => {
                eprintln!(
                    "FERNANZEIGER_HA_URL or FERNANZEIGER_HA_TOKEN is unset; snapshot stays empty"
                );
                AppState::standalone()
            }
        },
        other => {
            eprintln!(
                "FERNANZEIGER_BACKEND={other} is not a known backend (ha); snapshot stays empty"
            );
            AppState::standalone()
        }
    };
    state.set_layouts(read_layouts());
    {
        let required = match env::var("FERNANZEIGER_PAIRING").as_deref() {
            Ok("required") => true,
            Ok("open") | Err(_) => false,
            Ok(other) => {
                eprintln!("FERNANZEIGER_PAIRING={other} is not known; using open");
                false
            }
        };
        if !required {
            eprintln!(
                "FERNANZEIGER_PAIRING=open: /frame accepts any hello without a token (legacy mode); set FERNANZEIGER_PAIRING=required for TOFU pairing"
            );
        } else {
            eprintln!("FERNANZEIGER_PAIRING=required: frames must pair via /api/v1/pairing");
        }
        let file = env::var("FERNANZEIGER_FRAMES_FILE")
            .ok()
            .filter(|path| !path.is_empty())
            .map(std::path::PathBuf::from)
            .unwrap_or_else(|| std::path::PathBuf::from("frames.json"));
        state.set_pairing(required, Some(file));
    }
    if let Ok(hosts) = env::var("FERNANZEIGER_MCP_ALLOWED_HOSTS") {
        state.set_mcp_allowed_hosts(
            hosts
                .split(',')
                .map(str::trim)
                .filter(|host| !host.is_empty())
                .map(str::to_string),
        );
    }
    match env::var("FERNANZEIGER_API_TOKEN") {
        Ok(token) if !token.is_empty() => {
            let separate = env::var("FERNANZEIGER_API_BIND")
                .ok()
                .filter(|value| !value.is_empty());
            if let Some(api_bind) = separate {
                match TcpListener::bind(&api_bind).await {
                    Ok(api_listener) => {
                        state.enable_api(token, false);
                        let api_state = state.clone();
                        eprintln!("fernanzeiger API and MCP (/mcp) listening on {api_bind}");
                        tokio::spawn(async move {
                            if let Err(err) = axum::serve(api_listener, api_router(api_state)).await
                            {
                                eprintln!("fernanzeiger API stopped: {err}");
                            }
                        });
                    }
                    Err(err) => {
                        eprintln!("FERNANZEIGER_API_BIND {api_bind} failed ({err}); API disabled");
                    }
                }
            } else {
                state.enable_api(token, true);
                eprintln!("fernanzeiger API and MCP (/mcp) on the hub port");
            }
        }
        _ => eprintln!("FERNANZEIGER_API_TOKEN is unset; HTTP API and MCP disabled"),
    }
    match HubVoiceConfig::from_env() {
        Some(voice) => {
            let stt = if voice.prefers_tinyasr() {
                format!(
                    "tinyasr {}",
                    voice
                        .tinyasr_model
                        .as_ref()
                        .map(|p| p.display().to_string())
                        .unwrap_or_default()
                )
            } else if voice.uses_whistle() {
                format!(
                    "whistle {}",
                    voice
                        .whistle_weights
                        .as_ref()
                        .map(|p| p.display().to_string())
                        .unwrap_or_default()
                )
            } else {
                format!("wyoming {}:{}", voice.asr_host, voice.asr_port)
            };
            let needle = if voice.uses_needle() {
                "needle"
            } else {
                "no-needle"
            };
            let chat = if voice.chat.is_some() {
                "chat"
            } else {
                "no-chat"
            };
            eprintln!(
                "voice /audio enabled (stt {stt}, tts {}:{}, {needle}, {chat})",
                voice.tts_host, voice.tts_port
            );
            state.enable_voice(voice);
        }
        None => eprintln!(
            "voice unset; need FERNANZEIGER_AUDIO_TOKEN, FERNANZEIGER_WYOMING_TTS, and FERNANZEIGER_WYOMING_ASR, FERNANZEIGER_WHISTLE_WEIGHTS or FERNANZEIGER_TINYASR_MODEL"
        ),
    }
    let _advertisement = match advertise(local) {
        Ok(advertisement) => {
            eprintln!(
                "mdns registered _fernanzeiger._tcp on port {}",
                local.port()
            );
            Some(advertisement)
        }
        Err(err) => {
            eprintln!("mdns advertisement failed: {err}");
            None
        }
    };
    eprintln!("fernanzeiger-hub listening on {bind}");
    // Returning from main drops the advertisement, which sends mDNS goodbyes.
    tokio::select! {
        served = serve_with(listener, state) => served.expect("http server exited"),
        () = shutdown_signal() => eprintln!("fernanzeiger-hub stopping"),
    }
}

/// Ctrl-C, or SIGTERM from `docker stop` and service managers.
async fn shutdown_signal() {
    #[cfg(unix)]
    {
        use tokio::signal::unix::{signal, SignalKind};
        match signal(SignalKind::terminate()) {
            Ok(mut terminate) => {
                tokio::select! {
                    _ = tokio::signal::ctrl_c() => {}
                    _ = terminate.recv() => {}
                }
            }
            Err(_) => {
                let _ = tokio::signal::ctrl_c().await;
            }
        }
    }
    #[cfg(not(unix))]
    {
        let _ = tokio::signal::ctrl_c().await;
    }
}
