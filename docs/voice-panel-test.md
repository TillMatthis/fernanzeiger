# Voice panel test (V2)

Hub `/audio` + engines must already be up (`voice: true` on `/health`). Then flash firmware with the audio token.

## Build / flash

In `menuconfig` → Fernanzeiger → Network:

- Wi-Fi SSID / password
- Hub URL or leave empty for mDNS
- Frame id: `wand-7zoll-hochkant`
- **Hub /audio token:** same as `FERNANZEIGER_AUDIO_TOKEN` on the hub (e.g. `dev-audio-token`)
- Listen window: 4000 ms (speak right after the tap)

```bash
cd clients/esp32
idf.py set-target esp32p4
idf.py menuconfig
idf.py build flash monitor
```

Speaker on the `SPK` PH2.0 header. Logs should show `voice enabled for frame wand-7zoll-hochkant` after boot.

## On the wall

1. Panel online (`/health` → `"frames":1`).
2. Tap the assistant tile.
3. Within ~4 s say a house command (e.g. „Schalte das Licht in der Küche aus“).
4. Expect: eyes → listening / thinking / speaking (hub cues), light changes, spoken reply on the speaker.

## If it fails

| Symptom | Check |
| --- | --- |
| No `voice enabled` | `FZ_AUDIO_TOKEN` empty |
| `dial /audio failed` | Hub `voice:true`, token match, same LAN |
| `codec init failed` | BSP audio; flash a Waveshare `06_i2s_codec` echo first |
| Empty / wrong STT | Speak sooner; raise listen ms; Assist phrases |
| No sound | Speaker wiring / `PA_CTRL`; volume in `board_audio` |

ESP-SR (VAD, AEC) is not in this cut — the listen window is fixed.
