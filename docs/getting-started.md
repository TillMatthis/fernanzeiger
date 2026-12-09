# Getting started

Install Fernanzeiger on **your** Home Assistant house: hub on a Linux LAN host,
one panel (ESP32 preferred for voice; Android for display-only), optional agents
via REST or MCP.

Source-available / evaluation — see the repository [LICENSE](../LICENSE). Ask
for beta use via the contact on the [README](../README.md) if you need that.

This page is the outsider install path. Deeper hub reference: [hub.md](hub.md).
Voice architecture (not required to boot): [voice-plan.md](voice-plan.md).

## What you need

| Piece | Notes |
| --- | --- |
| Linux host on the LAN | Docker with `network_mode: host` (real Linux; not Docker Desktop on macOS/Windows for mDNS). ~8 GB RAM is the voice target host size. |
| Home Assistant | Reachable from the hub. Long-lived access token for the hub. |
| Panel | ESP32-P4 7″ (tap-to-talk) and/or Android 6+ landscape tablet (draw + taps; mic not used). |
| Cactus weights | Whistle + Needle `.cact` files — [cactus-weights.md](cactus-weights.md). |
| Piper (Wyoming) | Spoken replies. Speech-to-Phrase Wyoming is optional fallback if Whistle is unset. |

## 1. Clone and env

```bash
git clone https://github.com/TillMatthis/fernanzeiger.git
cd fernanzeiger
cp deploy/.env.example deploy/.env
```

Edit `deploy/.env`:

1. `FERNANZEIGER_HA_URL` — HA base URL (`http://<ha-host>:8123`).
2. `FERNANZEIGER_HA_TOKEN` — long-lived access token.
3. `FERNANZEIGER_AUDIO_TOKEN` — shared secret for the panel `/audio` WebSocket (pick a random string).
4. `FERNANZEIGER_WYOMING_TTS` — Piper Wyoming URI (default `tcp://127.0.0.1:10200` if engines run on the same host).
5. Uncomment and set `FERNANZEIGER_WHISTLE_WEIGHTS` / `FERNANZEIGER_NEEDLE_WEIGHTS` after the next step.
6. Optional: `FERNANZEIGER_API_TOKEN` to enable `/api/v1` and `/mcp`.

## 2. Cactus weights

```bash
sudo ./scripts/fetch-cactus-weights.sh /var/lib/fernanzeiger/cactus
```

Then in `deploy/.env`:

```bash
FERNANZEIGER_WHISTLE_WEIGHTS=/var/lib/fernanzeiger/cactus/whistle.cact
FERNANZEIGER_NEEDLE_WEIGHTS=/var/lib/fernanzeiger/cactus/needle3.cact
```

Pins, checksums, and Compose mount details: [cactus-weights.md](cactus-weights.md).

## 3. Wyoming TTS (Piper)

Spoken replies need Piper on Wyoming. A minimal stack lives under `deploy/voice/`
(Speech-to-Phrase + Piper). For Whistle-first installs you mainly need **Piper**
listening on the URI in `FERNANZEIGER_WYOMING_TTS`.

```bash
cd deploy/voice
cp .env.example .env   # set HA_WS_URI / HA_TOKEN if you also run Speech-to-Phrase
docker compose up -d
```

Wait until Piper is up; Speech-to-Phrase may train for several minutes on first
start if you enable it. Details and measurement scripts in that folder are
reference material — this getting-started path only needs a working TTS URI.

## 4. Start the hub

```bash
cd /path/to/fernanzeiger
docker compose -f deploy/compose.yaml up --build -d
curl -sS http://127.0.0.1:8787/health
```

Expect JSON with entities (once HA is connected) and voice enabled when weights
loaded. Hub logs should mention Whistle/Needle and templates under
`/etc/fernanzeiger/templates`.

`deploy/compose.yaml` always mounts `protocol/templates` as
`FERNANZEIGER_TEMPLATES`. Add or copy a JSON template named for your panel’s
`frame_id` (ESP default is `wand-7zoll-hochkant`). Templates are written for one
screen profile — see [protocol/README.md](../protocol/README.md) and
[clients.md](clients.md).

### Home Assistant hygiene (generic)

Voice quality depends on **your** Assist setup, not on hard-coded room lists in
Fernanzeiger:

- Give areas clear names in the language you speak.
- Expose only the entities Assist should control.
- Add entity / area aliases for words your STT mangles.
- Prefer friendly names that include the room when useful.

After HA catalog or registry changes, the hub refreshes the Whistle keyword bag
from the HA area registry (area names + area aliases), Assist entity aliases, and
entity names — whatever areas/aliases your HA instance has, no fixed room list.
Renaming an area or adding an alias in HA is picked up automatically (the hub
re-fetches the registries on `area_registry_updated` / `entity_registry_updated`).
Watch the hub log for `voice STT: keyword refresh ok (keywords=N)` with `N ≤ 100`.

## 5. Connect a panel

### Android (display)

Easiest: download the debug-signed APK from the
[`apk-latest` pre-release](https://github.com/TillMatthis/fernanzeiger/releases/tag/apk-latest)
(built by CI on every merge to `main`), enable "install from unknown sources" on the
tablet, and `adb install fernanzeiger-<version>-<sha>.apk` or sideload it.

Or build locally:

```bash
cd clients/android
./gradlew assembleDebug
# install app/build/outputs/apk/debug/app-debug.apk
```

The app discovers `_fernanzeiger._tcp` or you long-press the rail to set
`ws://<hub-lan-ip>:8787/frame`. Mic path is not used; this client is display +
taps. More: [android-frame.md](android-frame.md).

### ESP32-P4 7″ (display + tap-to-talk)

Flash with ESP-IDF (pinned in `clients/esp32/`). Set Wi-Fi and preferably a
manual hub URL in `idf.py menuconfig` → Fernanzeiger → Network. Match
`frame_id` to a template file. Audio uses `FERNANZEIGER_AUDIO_TOKEN`.

```bash
cd clients/esp32
. ~/esp/esp-idf/export.sh
patches/apply-idf-patches.sh
idf.py set-target esp32p4
idf.py menuconfig
idf.py -p /dev/ttyUSB0 build flash monitor
```

Board-specific notes: [esp32-client.md](esp32-client.md) and
`clients/esp32/README.md`. If no Wi-Fi is configured, the board offers
**BLE provisioning (Improv)**: connect with a provisioning app to the
`fernanzeiger-<mac>` BLE service, send SSID + password, and they are stored
in NVS. OTA:

- Set `FERNANZEIGER_FIRMWARE_DIR` on the hub to a directory with
  `esp32-p4.bin` + `esp32-p4.json` (`{"version": "0.2.0", "sha256": "…"}`), and
  `FERNANZEIGER_API_TOKEN` (the frame sends it as `FZ_API_TOKEN`).
- The frame polls `GET /api/v1/firmware/esp32-p4` every 30 min (and 1 min after
  boot); when the version is newer it flashes the other OTA slot and reboots.

The partition table has dual OTA slots (`ota_0`/`ota_1`) plus an `assets`
partition (`clients/esp32/partitions.csv`). Boards flashed with an older
single-`factory` table must be reflashed once over USB — a partition table
change erases flash. `idf.py flash` writes `ota_0` and `otadata` for you.

On success the hub lists the frame under `/health` / `/api/v1/frames`, and a tap
on the panel starts listen → local STT → HA / Needle → Piper playback.

## 6. API and MCP smoke (optional)

Set `FERNANZEIGER_API_TOKEN` in `deploy/.env` and recreate the hub container.

```bash
export FERNANZEIGER_API_TOKEN=…   # same value
export FERNANZEIGER_API_URL=http://127.0.0.1:8787

curl -sS -H "Authorization: Bearer $FERNANZEIGER_API_TOKEN" \
  "$FERNANZEIGER_API_URL/api/v1/frames"

curl -sS -H "Authorization: Bearer $FERNANZEIGER_API_TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"preset":"freut_sich"}' \
  "$FERNANZEIGER_API_URL/api/v1/assistant"

curl -sS -H "Authorization: Bearer $FERNANZEIGER_API_TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"entity_id":"light.example","service":"light.turn_on","data":{"brightness":80}}' \
  "$FERNANZEIGER_API_URL/api/v1/service"

hub/scripts/fz frames
hub/scripts/fz assistant freut_sich
hub/scripts/fz msg "Hello from an agent" --prio normal
hub/scripts/fz service light.example light.turn_on '{"brightness":80}'
```

MCP (Streamable HTTP, same bearer):

```bash
claude mcp add --transport http fernanzeiger http://<hub>:8787/mcp \
  --header "Authorization: Bearer $FERNANZEIGER_API_TOKEN"
```

Tools: `list_frames`, `get_state`, `set_assistant`, `send_message`,
`list_messages`, `delete_message`, `call_service`, `list_templates`,
`get_template`, `set_template`, `delete_template`, `wait_for_message`,
`play_sound`, `speak`, `wait_for_events`.
See [hub.md](hub.md).

## 7. Report back

If something fails in **your** environment, open a GitHub issue or write to the
contact on the README. Include:

1. Host OS / Docker version (and that you used Linux host networking).
2. `curl -sS http://127.0.0.1:8787/health` (redact tokens; entity counts OK).
3. Hub log lines for voice (Whistle/Needle open, `keyword refresh ok`).
4. Client: Android or ESP; whether `/frame` connected; for voice, one spoken
   phrase and what the hub logged for the utterance / path.
5. Whether API/MCP smoke worked.

Do **not** send long-lived tokens or full HA exports.

## Limits of this first cut

- No wake word (tap-to-talk only).
- ESP OTA / Improv / assets partition still open.
- Backends other than Home Assistant are not built.
- License is evaluation / source-available until you have permission for more.
