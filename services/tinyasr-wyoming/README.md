# tinyasr-wyoming

A small [Wyoming](https://github.com/rhasspy/wyoming) **ASR server** around the
[tinyasr](https://github.com/dkaraush/tinyasr) speech recognition engine
(pinned to rev `39021c5`). It runs as a **separate process**; the Fernanzeiger
hub talks to it over TCP as a plain Wyoming ASR client.

## Why a separate process (license separation)

tinyasr is **GPL-3.0-or-later**; the Fernanzeiger hub is proprietary ("all
rights reserved", see `../../LICENSE` and `../../NOTICE`). Statically linking
tinyasr into the hub would make the hub a GPL combined work. So the hub does
**not** link tinyasr at all: this service owns the tinyasr dependency, and the
two programs communicate **only over the Wyoming TCP protocol** (a plain
text/binary wire format, no shared code). This directory is its own Cargo
project — deliberately **not** a member of the `hub/` workspace — with its own
`Cargo.lock` and its own license (`LICENSE`, GPL-3.0-or-later).

## Build

Needs **Rust >= 1.89**: tinyasr uses AVX-512 intrinsics that were unstable
before 1.89 (on 1.88 it fails with E0658). The hub itself stays on Rust 1.88.

```bash
cd services/tinyasr-wyoming
cargo +1.89.0 build --release     # or +stable
cargo +1.89.0 test                 # unit tests + clip test (skips without models)
```

## Run

```bash
tinyasr-wyoming --model /var/lib/fernanzeiger/tinyasr/fr-de.tzf \
                --bind 127.0.0.1:10301
```

Config via CLI args and env (CLI wins):

| arg         | env              | default                             |
|-------------|------------------|-------------------------------------|
| `--bind`    | `TINYASR_BIND`   | `127.0.0.1:10301`                   |
| `--model`   | `TINYASR_MODEL`  | required (e.g. `fr-de.tzf`)         |
| `--vad`     | `TINYASR_VAD`    | `silero_vad.onnx` next to the model |
| `--threads` | `TINYASR_THREADS`| `1`                                 |
| `--lang`    | `TINYASR_LANG`   | `de`                                |
| `--beam`    | `TINYASR_BEAM`   | tinyasr default beam                |

Model download (uncompressed `.tzf` + Silero VAD `.onnx`): see
`../../docs/hub.md` (Voice). Each utterance logs
`tinyasr-wyoming: decode=Nms bytes=M transcript="…"`.

## Protocol

Wyoming over TCP: one JSON header line per event,
`{"type": …, "data": {…}, optional "data_length": N, optional "payload_length": M}`,
followed by N bytes of extra data JSON and M bytes of payload. Per utterance
(exactly what the hub's client sends):

```text
→ {"type":"transcribe","data":{"language":"de"}}
→ {"type":"audio-start","data":{"rate":16000,"width":2,"channels":1}}
→ {"type":"audio-chunk","data":{…},"payload_length":N}\n<N bytes PCM s16le>
→ {"type":"audio-stop","data":{}}
← {"type":"transcript","data":{"text":"…"}}
```

- Audio is 16 kHz mono s16le; anything else gets an `error` event.
- Decoding is offline (file mode) per utterance; empty audio → empty transcript.
- `describe` is answered with an `info` event (`data.asr[0]` names the server,
  its version and the model's languages) — standard Wyoming discovery.
- Multiple sequential and concurrent connections work (thread per connection);
  decodes are serialised through a mutex.

## Hub configuration

Point the hub's Wyoming ASR at this server:

```bash
FERNANZEIGER_WYOMING_ASR=tcp://127.0.0.1:10301
```

**`FERNANZEIGER_WHISTLE_WEIGHTS` must be empty**: when Whistle weights are
configured the hub prefers its in-process Whistle engine over any Wyoming ASR
(see `stt_transcript` in `hub/crates/server/src/audio.rs`). The hub's transcript
correction (`FERNANZEIGER_STT_CORRECTION`, default on) applies to this backend
like to any other. `deploy/compose.yaml` has a ready service entry.
