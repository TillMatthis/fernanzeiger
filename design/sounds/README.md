# Panel sounds

Built-in UI ticks and alert stingers for the frame speaker. Same format as the voice path: PCM 16 kHz, mono, signed 16-bit little-endian.

| Id | Use |
| --- | --- |
| `tick` | Light UI confirm |
| `listen` | Assistant tap → listening (`zuhoeren`) |
| `soft` | Message priority `normal` |
| `chime` | Message priority `important` |
| `alarm` | Message priority `critical` |

`sounds.json` is the catalog the ESP32 host tests check. Regenerate samples with:

```bash
python3 design/sounds/gen.py
```

Listen on a computer: `ffplay -nodisp -autoexit design/sounds/pcm/listen.wav`.

The portable mixer that plays these is `clients/esp32/components/fz_audio`. The hub's `play_sound` route (gated on the frame's `audio_out` feature) reaches the ESP32 client, which plays through the mixer; the PCM pump into the board's speaker codec is still bring-up (`docs/esp32-bringup.md` section 5). Codec and `/audio` streaming come later (`docs/voice-concept.md`). Quiet hours mute everything except `alarm`.
