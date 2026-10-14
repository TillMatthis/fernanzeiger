//! Bind the hub HTTP server.
//!
//! `FERNANZEIGER_BIND` overrides the listen address (default `0.0.0.0:8787`).
//! `FERNANZEIGER_HA_URL` and `FERNANZEIGER_HA_TOKEN` connect Home Assistant.
//! Either one missing leaves the snapshot empty. `FERNANZEIGER_LAYOUT` is the
//! tile file; unset means an empty `config`. mDNS failure does not stop the
//! HTTP server.

#![forbid(unsafe_code)]

use std::env;

use fernanzeiger_ha::HaConfig;
use fernanzeiger_server::{advertise, empty_layout, load_layout, serve_with, AppState};
use std::path::Path;
use tokio::net::TcpListener;

const DEFAULT_BIND: &str = "0.0.0.0:8787";

fn read_layout() -> fernanzeiger_proto::Config {
    match env::var("FERNANZEIGER_LAYOUT") {
        Ok(path) => match load_layout(Path::new(&path)) {
            Ok(layout) => {
                eprintln!("layout loaded from {path} ({} tiles)", layout.tiles.len());
                layout
            }
            Err(err) => {
                eprintln!("layout file {path} failed ({err}); sending no tiles");
                empty_layout()
            }
        },
        Err(_) => {
            eprintln!("FERNANZEIGER_LAYOUT is unset; sending no tiles");
            empty_layout()
        }
    }
}

#[tokio::main]
async fn main() {
    let bind = env::var("FERNANZEIGER_BIND").unwrap_or_else(|_| DEFAULT_BIND.to_string());
    let listener = TcpListener::bind(&bind)
        .await
        .unwrap_or_else(|err| panic!("failed to bind {bind}: {err}"));
    let port = listener
        .local_addr()
        .unwrap_or_else(|err| panic!("failed to read the bound port: {err}"))
        .port();
    let mut state = match HaConfig::from_env() {
        Some(config) => {
            eprintln!("home assistant client started for {}", config.url());
            AppState::with_home_assistant(config)
        }
        None => {
            eprintln!(
                "FERNANZEIGER_HA_URL or FERNANZEIGER_HA_TOKEN is unset; snapshot stays empty"
            );
            AppState::standalone()
        }
    };
    state.set_layout(read_layout());
    let _advertisement = match advertise(port) {
        Ok(advertisement) => {
            eprintln!("mdns advertising _fernanzeiger._tcp on port {port}");
            Some(advertisement)
        }
        Err(err) => {
            eprintln!("mdns advertisement failed: {err}");
            None
        }
    };
    eprintln!("fernanzeiger-hub listening on {bind}");
    serve_with(listener, state)
        .await
        .expect("http server exited");
}
