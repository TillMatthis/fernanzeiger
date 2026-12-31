//! tinyasr-wyoming binary: config from CLI args and env, then serve forever.
//!
//! ```text
//! usage: tinyasr-wyoming --model PATH [--bind ADDR] [--vad PATH]
//!                        [--threads N] [--lang CODE] [--beam N]
//! ```
//!
//! Every option also reads an env var; CLI args win:
//!
//! | arg        | env              | default                              |
//! |------------|------------------|--------------------------------------|
//! | `--bind`   | `TINYASR_BIND`   | `127.0.0.1:10301`                    |
//! | `--model`  | `TINYASR_MODEL`  | required (e.g. `fr-de.tzf`)          |
//! | `--vad`    | `TINYASR_VAD`    | `silero_vad.onnx` next to the model  |
//! | `--threads`| `TINYASR_THREADS`| `1`                                  |
//! | `--lang`   | `TINYASR_LANG`   | `de`                                 |
//! | `--beam`   | `TINYASR_BEAM`   | tinyasr default beam                 |
//!
//! Needs Rust >= 1.89 to build (tinyasr uses AVX-512 intrinsics stabilized in
//! 1.89). The hub points `FERNANZEIGER_WYOMING_ASR=tcp://127.0.0.1:10301` at
//! this server; `FERNANZEIGER_WHISTLE_WEIGHTS` must be empty, otherwise the
//! hub prefers its in-process Whistle engine over any Wyoming ASR.

use std::net::TcpListener;
use std::path::PathBuf;
use std::process::ExitCode;
use std::sync::{Arc, Mutex};

use tinyasr_wyoming::{info_data, log, serve, Config, Engine};

const DEFAULT_BIND: &str = "127.0.0.1:10301";
const DEFAULT_LANG: &str = "de";

struct Args {
    bind: String,
    model: Option<PathBuf>,
    vad: Option<PathBuf>,
    threads: Option<usize>,
    lang: Option<String>,
    beam: Option<usize>,
}

fn env_var(name: &str) -> Option<String> {
    std::env::var(name).ok().filter(|value| !value.is_empty())
}

fn parse_args() -> Result<Args, String> {
    let mut args = Args {
        bind: env_var("TINYASR_BIND").unwrap_or_else(|| DEFAULT_BIND.to_string()),
        model: env_var("TINYASR_MODEL").map(PathBuf::from),
        vad: env_var("TINYASR_VAD").map(PathBuf::from),
        threads: env_var("TINYASR_THREADS")
            .map(|v| {
                v.trim()
                    .parse()
                    .map_err(|_| format!("TINYASR_THREADS={v:?} is not a positive integer"))
            })
            .transpose()?,
        lang: env_var("TINYASR_LANG"),
        beam: env_var("TINYASR_BEAM")
            .map(|v| {
                v.trim()
                    .parse()
                    .map_err(|_| format!("TINYASR_BEAM={v:?} is not a positive integer"))
            })
            .transpose()?,
    };
    let mut argv = std::env::args().skip(1);
    while let Some(arg) = argv.next() {
        let mut value = |arg: &str| argv.next().ok_or_else(|| format!("{arg} needs a value"));
        match arg.as_str() {
            "--bind" => args.bind = value("--bind")?,
            "--model" => args.model = Some(PathBuf::from(value("--model")?)),
            "--vad" => args.vad = Some(PathBuf::from(value("--vad")?)),
            "--threads" => {
                let v = value("--threads")?;
                args.threads = Some(
                    v.trim()
                        .parse()
                        .map_err(|_| format!("--threads {v:?} is not a positive integer"))?,
                );
            }
            "--lang" => args.lang = Some(value("--lang")?),
            "--beam" => {
                let v = value("--beam")?;
                args.beam = Some(
                    v.trim()
                        .parse()
                        .map_err(|_| format!("--beam {v:?} is not a positive integer"))?,
                );
            }
            "-h" | "--help" => return Err(usage()),
            other => return Err(format!("unknown argument {other:?}\n{}", usage())),
        }
    }
    Ok(args)
}

fn usage() -> String {
    "usage: tinyasr-wyoming --model PATH [--bind ADDR] [--vad PATH] [--threads N] [--lang CODE] [--beam N]\n\
     env: TINYASR_BIND TINYASR_MODEL TINYASR_VAD TINYASR_THREADS TINYASR_LANG TINYASR_BEAM"
        .to_string()
}

fn main() -> ExitCode {
    let args = match parse_args() {
        Ok(args) => args,
        Err(err) => {
            log!("tinyasr-wyoming: {err}");
            return ExitCode::from(2);
        }
    };
    let Some(model) = args.model else {
        log!(
            "tinyasr-wyoming: no model given (--model or TINYASR_MODEL)\n{}",
            usage()
        );
        return ExitCode::from(2);
    };
    let vad = args
        .vad
        .unwrap_or_else(|| model.with_file_name("silero_vad.onnx"));
    let config = Config {
        model: model.clone(),
        vad: vad.clone(),
        threads: args.threads.unwrap_or(1),
        language: args.lang.unwrap_or_else(|| DEFAULT_LANG.to_string()),
        beam: args.beam.unwrap_or(tinyasr::DEFAULT_BEAM),
    };
    let engine = match Engine::load(&config) {
        Ok(engine) => engine,
        Err(err) => {
            log!(
                "tinyasr-wyoming: {err} (model {}, vad {})",
                model.display(),
                vad.display()
            );
            return ExitCode::FAILURE;
        }
    };
    log!(
        "tinyasr-wyoming: models loaded (model {}, vad {}, lang {}, langs {:?}, threads {}, beam {})",
        model.display(),
        vad.display(),
        engine.language(),
        engine.langs(),
        config.threads,
        config.beam
    );
    let info = info_data(&engine, env!("CARGO_PKG_VERSION"));
    let engine = Arc::new(Mutex::new(engine));
    let listener = match TcpListener::bind(&args.bind) {
        Ok(listener) => listener,
        Err(err) => {
            log!("tinyasr-wyoming: cannot bind {}: {err}", args.bind);
            return ExitCode::FAILURE;
        }
    };
    let local = listener
        .local_addr()
        .map(|addr| addr.to_string())
        .unwrap_or_else(|_| args.bind.clone());
    // The bound address goes to stderr unbuffered so a supervisor (or test)
    // can learn the actual port when binding port 0.
    log!("tinyasr-wyoming: listening on {local}");
    if let Err(err) = serve(listener, engine, info) {
        log!("tinyasr-wyoming: serve failed: {err}");
        return ExitCode::FAILURE;
    }
    ExitCode::SUCCESS
}
