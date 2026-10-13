//! Bind the hub HTTP server.
//!
//! `FERNANZEIGER_BIND` overrides the listen address (default `0.0.0.0:8787`).

#![forbid(unsafe_code)]

use std::env;

use fernanzeiger_server::app;
use tokio::net::TcpListener;

const DEFAULT_BIND: &str = "0.0.0.0:8787";

#[tokio::main]
async fn main() {
    let bind = env::var("FERNANZEIGER_BIND").unwrap_or_else(|_| DEFAULT_BIND.to_string());
    let listener = TcpListener::bind(&bind)
        .await
        .unwrap_or_else(|err| panic!("failed to bind {bind}: {err}"));
    eprintln!("fernanzeiger-hub listening on {bind}");
    axum::serve(listener, app())
        .await
        .expect("http server exited");
}
