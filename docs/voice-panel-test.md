# Voice panel test (V2)

> Internal documentation, not a setup guide for third parties.

Hub `/audio` + engines must already be up (`voice: true` on `/health`). Then flash firmware with the audio token.

Codec I2S is a **boot-time DMA owner** (with C6 SDIO) — see `docs/esp32-memory-architecture.md` Phase E. Do not expect codec init on first tap.

## V1a wire contract (16 kHz + ACK)

After pulling a build that includes Voice V1a (hub resample + playback ACK + panel PCM inbox):

**Hub (homeserver):**
```bash
cd ~/fernanzeiger && git pull
docker compose -f deploy/compose.yaml up --build -d
docker compose -f deploy/compose.yaml logs -f hub | grep -E 'voice (utterance|turn|playback)'
```

**Panel:** flash PR **#69** tip (`cursor/audio-pcm-inbox-harden-3664`, commit `c52b397` or later) until that lands on `main`. Must log `playback pcm N bytes` — older builds drop TTS chunks. Then tap-to-talk.

| Expect | Log |
| --- | --- |
| Wire rate | Panel: `playback_start rate=16000` (not 22050) |
| Full reply | `playback pcm N bytes @ 16000 Hz` then spoken answer; hub: `voice playback ack` |
| STT diagnosis | Hub: `voice utterance … peak=… mean_abs=…` then `voice turn stt=empty\|unmatched\|ok …` |

`stt=empty` + low `peak` → mic/gain/timing. `stt=empty` + high `peak` → Speech-to-Phrase phrases (V1b: expand `deploy/voice/custom_sentences/de/sentences.yaml`, recreate STP). `stt=unmatched` → Assist.

**Board (Oct 2026):** wire+playback OK. Working transcript example: `schalte Licht in der Küche aus/ein`. High-peak `stt=empty` = wording outside the trained phrase list, not a mic failure. Red `TCP_CLOSED_FIN` / `transport_ws` **after** `playback pcm` + ACK is normal socket hang-up — only mid-phrase FIN was the old cut-off bug.

**V1b retrain (hub host):**
```bash
cd ~/fernanzeiger && git pull   # pick up custom_sentences
cd deploy/voice && docker compose up -d --force-recreate speech-to-phrase
docker compose logs -f speech-to-phrase   # wait for train
```
Then retry natural variants („Schalte das Licht…“, „Licht Küche aus“, „mach das Licht…“).

## Build / flash

In `menuconfig` → Fernanzeiger → Network:

- Wi-Fi SSID / password
- **Hub URL** preferred (`ws://<hub-lan-ip>:8787/frame`) — avoids mDNS on a thin heap
- Frame id: `wand-7zoll-hochkant`
- **Hub /audio token:** same as `FERNANZEIGER_AUDIO_TOKEN` on the hub (e.g. `dev-audio-token`)
- Max listen window: **8000** ms (`FZ_AUDIO_LISTEN_MS`; NVS `fz` / `audio_ms` overrides). Speak soon after the tap; energy VAD may end earlier.

Also confirm (or re-apply) in `sdkconfig`:

```bash
# sdkconfig.defaults pins these; an old sdkconfig will not pick them up alone
grep SPIRAM_MALLOC_ sdkconfig
# expect RESERVE_INTERNAL=131072 and ALWAYSINTERNAL=256
```

```bash
# PCM inbox harden (PR #69) — until merged, do not flash plain main for playback proof
git fetch && git checkout cursor/audio-pcm-inbox-harden-3664 && git pull
cd clients/esp32
idf.py set-target esp32p4   # once per tree
# idf.py menuconfig         # only if Wi-Fi / hub URL / audio token need a change
idf.py -p /dev/cu.usbmodemXXXX build flash monitor
# tip must include c52b397 (or later); expect: playback pcm NNNNN bytes @ 16000 Hz
```

Speaker on the `SPK` PH2.0 header.

## Boot log (order matters)

1. `fz_mem: pre-wifi` / `post-wifi`
2. `fz_codec: codec ready 16000 Hz …` (and `fz_mem: codec-ready`)
3. Display / `panel up` / `fz_mem: panel-up`
4. `fz_voice: voice enabled for frame wand-7zoll-hochkant`
5. Later: hub hello — free internal must stay above the Phase E floor (fps line warns if not)

If you only see `codec init failed` / no `codec ready` before panel-up, do not chase tap bugs — boot DRAM claim failed.

## On the wall

1. Panel online (`/health` → `"frames":1`).
2. Wait for log `fz_voice: hub live set ready; /audio allowed` (after first Snapshot+Config).  
   Taps before that log `tap ignored: wait for hub snapshot+config` and do **not** open `/audio`.
3. Tap the assistant tile.
4. Within ~8 s say a house command (e.g. „Schalte das Licht in der Küche aus“).  
   The panel ends early after speech + ~0.9 s silence (`energy VAD end` in the log); `listen timeout` means the max window was hit. Both reasons appear in `end_of_speech sent; reason=…`.
5. Expect: eyes → listening / thinking / speaking (hub cues), light changes, spoken reply on the speaker.

**Note:** Temporal isolation (item 1) only orders voice vs hub dump. Idle hub DRAM crash is fixed by item 2 (frame-scoped snapshot) — see `docs/esp32-memory-phase-f.md`.

## If it fails

| Symptom | Check |
| --- | --- |
| No `voice enabled` | `FZ_AUDIO_TOKEN` empty, or codec not ready at boot |
| No `codec ready` before panel-up | DMA too thin at boot; confirm Wi‑Fi-before-display and reserve |
| `sdio_rx_get_buffer` / free internal ~0–5 KB | Hub DRAM diet / ALWAYSINTERNAL; set Hub URL; reflash with Phase E |
| `dial /audio failed` | Hub `voice:true`, token match, same LAN; or DRAM floor refuse |
| `skip listen: DRAM/DMA below…` | Steady floor breached — soak fps line; prefer Hub URL |
| Empty / wrong STT | Speak sooner; raise listen ms; Assist phrases |
| No sound | Speaker wiring / `PA_CTRL`; volume in `board_audio` |
| Wrong pitch / crackle | Hub must send `playback_start rate=16000`; if log shows 22050, redeploy hub (wire resample). Panel fallback-resamples only as defense. |
| Early `TCP_CLOSED_FIN` / cut-off / stutter @ rate=16000 | Flash panel with PCM inbox fix (AudioLink no longer drops binary chunks). Expect `playback pcm N bytes` then full reply. |
| Red `TCP_CLOSED_FIN` **after** full `playback pcm` + hub ack | Expected: panel `hang_up` / peer close. Ignore unless audio was cut mid-phrase. |
| Hub `stt=empty` + `peak`≈0 | Mic / gain / wiring — almost silence on the wire. |
| Hub `path=SilentSkip` (low peak/mean) | Near-silence capture; hub stays quiet (no „nicht verstanden“). Often a stacked tap during the previous turn — panel now ignores taps while busy. |
| Hub `stt=empty` + high `peak` | ASR phrases / language; speak the Speech-to-Phrase form. |
| Hub `stt=empty`; `ms≈` very short | Spoke after the listen window; raise `listen_ms`. |
| No listening/thinking eyes | Hub logs `voice cue … delivery=missing` → frame_id / frame WS; `delivery=ok` but eyes bounce only → flash panel with local `zuhoeren` on voice tap. Night face ignores hub cues. |
| Hub `stt=unmatched` | Assist did not run the intent (HA „nicht verstanden“ variants count). |
| Hub `stt=ok` + odd transcript (e.g. `lichter ausschalten`) | Expose the light to Assist / retrain Speech-to-Phrase; use the Assist sentence form. |
| Hub `stt=ok` but wrong action | HA intent / area exposure. |

ESP-SR (VAD, AEC) is not in this cut — energy VAD ends after speech + ~900 ms silence; max window is still `listen_ms` (default 8 s).
