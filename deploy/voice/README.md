# Voice V0 (homeserver whistle-test)

> Internal documentation, not a setup guide for third parties.

Run Speech-to-Phrase and Piper on the hub host, talk to Home Assistant with text only. No panel. Matches step **V0** in `docs/voice-concept.md`.

## What this is

| Port | Service | Role |
| --- | --- | --- |
| `10300` | `rhasspy/wyoming-speech-to-phrase:1.4.3` | German house-command STT (phrases from Assist-exposed entities) |
| `10200` | `rhasspy/wyoming-piper` | German TTS `de_DE-thorsten-medium` |

The hub does not use these yet. `measure.py` is the spike client: WAV → STT → `conversation/process` → Piper, with timings against the V0 budget.

## Prerequisites

- Docker on the homeserver
- Home Assistant on the Pi reachable over the LAN
- A long-lived HA token (same kind as `FERNANZEIGER_HA_TOKEN`)
- Assist already cleaned up (GrokBot pass): areas set, junk players out of Assist

## Start the engines

```bash
cd deploy/voice
cp .env.example .env
# edit .env: HA_WS_URI=ws://<pi-ip>:8123/api/websocket  and HA_TOKEN=...

docker compose up -d
docker compose logs -f speech-to-phrase   # wait until training finishes
```

First Speech-to-Phrase start downloads models and trains on HA entities; that can take several minutes. Piper downloads Thorsten on first synthesize.

### V1b — wider German house phrases

`custom_sentences/de/sentences.yaml` extends Speech-to-Phrase with natural light/area wording
(e.g. with/without „das“, „mach …“, „Licht Küche aus“). After editing:

```bash
cd deploy/voice
docker compose up -d --force-recreate speech-to-phrase
docker compose logs -f speech-to-phrase   # wait until retrain finishes
```

Hub diagnosis: `stt=empty` + high `peak` → wording still outside the trained list (add more
sentences here). `stt=ok` + HA „nicht verstanden“ → Assist exposure / intent, not STT.
Do **not** swap ASR in V1 — freer STT stays V3 (Wyoming / xAI).

For **Frag Grok** (V3 later): also add an HA sentence trigger on the Pi so training picks it up.

## Measure

```bash
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt

# 1) Piper only (sanity)
.venv/bin/python measure.py --tts-only "Licht Küche ist aus"

# 2) HA only (sanity after GrokBot cleanup)
.venv/bin/python measure.py --ha-only "Schalte das Licht in der Küche aus" --speak-reply

# 3) Full path: record a real utterance on the homeserver (16 kHz mono)
arecord -f S16_LE -r 16000 -c 1 -d 4 samples/licht_kueche_aus.wav
.venv/bin/python measure.py --wav samples/licht_kueche_aus.wav
```

Budgets printed by the script (from `docs/voice-concept.md`):

| Step | Budget |
| --- | --- |
| Speech-to-Phrase | ≤ 500 ms |
| `conversation/process` | ≤ 300 ms |
| STT + HA (light switches) | ≤ 1300 ms |
| Piper first audio | ≤ 500 ms |

Paste the `=== V0 measure ===` block into `docs/voice-concept.md` (V0 results) when you have numbers.

## Samples

Put WAVs in `samples/` (gitignored). Use short, clear German commands that Assist can run, for example:

- Schalte das Licht in der Küche aus
- Licht Wohnzimmer an
- Öffne die Rollos im Büro

Synthetic Piper audio is a weak STT test; prefer a real microphone recording.

## Stop

```bash
docker compose down
```

Volumes keep models/voices so the next start is faster.

## Hub `/audio` (V1)

With this compose up, point the hub at the engines:

```bash
export FERNANZEIGER_AUDIO_TOKEN=dev-audio-token
export FERNANZEIGER_WYOMING_ASR=tcp://127.0.0.1:10300
export FERNANZEIGER_WYOMING_TTS=tcp://127.0.0.1:10200
# same HA as the hub already uses:
# export FERNANZEIGER_HA_URL=...
# export FERNANZEIGER_HA_TOKEN=...
cargo run -p fernanzeiger-server --bin fernanzeiger-hub
```

Clients open `ws://<hub>/audio?token=dev-audio-token&frame_id=<id>`, send `{"t":"start","cause":"tap"}`, stream PCM 16 kHz mono s16le, then `{"t":"end_of_speech"}`. The hub replies with `playback_start`, binary PCM, and `playback_done`.

## Next

- Paste V0 measure numbers into `docs/voice-concept.md`
- `fz_sim` (or a small laptop client) as the `/audio` panel stand-in
- Board: speaker bring-up, then `fz_audio` → ES8311
