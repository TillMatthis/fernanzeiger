//! Bind the hub HTTP server.
//!
//! `FERNANZEIGER_BIND` overrides the listen address (default `0.0.0.0:8787`).
//! `FERNANZEIGER_HA_URL` and `FERNANZEIGER_HA_TOKEN` connect Home Assistant.
//! Either one missing leaves the snapshot empty. mDNS failure does not stop
//! the HTTP server.

#![forbid(unsafe_code)]

use std::env;

use fernanzeiger_ha::HaConfig;
use fernanzeiger_server::{advertise, serve_with, AppState};
use tokio::net::TcpListener;

const DEFAULT_BIND: &str = "0.0.0.0:8787";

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
    let state = match HaConfig::from_env() {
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
