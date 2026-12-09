# Voice

> Internal documentation, not a setup guide for third parties.

Status: concept in progress. V0 runbook is in `deploy/voice/` (compose + measure script). V1 hub path is in: `/audio` WebSocket, Wyoming client (`hub/crates/voice`), and Home Assistant `conversation/process` on the existing HA socket. Panel codec / `fz_sim` mic and Grok mode are not built yet. Numbers marked *(estimate)* are measured in spike V0 before anything depends on them.

## What it has to do

- Talk to the house in German: lights, scenes, covers, climate. Fast, and without the cloud.
- Talk to an external model, xAI Grok first, back and forth. The cloud is fine here, because you address it on purpose.
- Speak with one designed character voice, built from voice samples, for every answer.
- Start with a tap, later with a wake word.

## The rule for the cloud

Room audio and everything about the house stay on the LAN. Audio leaves the house only after you have addressed an external model on purpose (below), and only that one utterance or conversation. While it does, the panel shows it: the microphone mark gets a second state for "external".

## Machines

| Machine | Runs |
| --- | --- |
| Panel (ESP32-P4) | Echo cancellation, noise suppression and voice detection (ESP-SR), the wake word, playback. No speech recognition. |
| homeserver (small CPU, 8 GB, no GPU) | The hub, the voice pipeline in the hub, and the engines as containers: Speech-to-Phrase (STT for house commands) and Piper (TTS). |
| Home Assistant host | Home Assistant. It only gets text (`conversation/process`), no audio. |

The hub talks to the engines over Wyoming, the open protocol of the Home Assistant voice stack (JSON lines, then binary audio, over TCP). So an engine can move to another machine by changing its address, for example to a faster box if free speech in German ever has to run locally.

## The path

```
Panel: tap or wake word → zuhoeren → PCM 16 kHz over /audio → end of speech (device VAD)
Hub:   Speech-to-Phrase ──→ text ──→ HA conversation/process ──→ answer text ──→ Piper ──→ panel (spricht)
          │ "Frag Grok" (a phrase like any other)
          └──→ Grok mode: next utterance(s) → xAI STT → Grok chat → answer text → Piper → panel
```

### House commands

1. The panel streams the utterance to the hub on `/audio` (`docs/esp32-client.md`).
2. The hub sends it to Speech-to-Phrase. It recognises only the phrases it built from the entities and areas Home Assistant exposes, and that is the point: it is fast on small machines (under a second on a Raspberry Pi 4, by its authors) and does not mishear a free sentence into a wrong command. German is supported.
3. The hub sends the text to Home Assistant's `conversation/process` with the language `de` and the frame's area. Home Assistant matches the intent and acts. The panel sees the state change through the normal `delta`, before anything is spoken.
4. The hub has Piper speak the answer ("Okay", "Licht Küche ist aus") and streams it to the panel.

No match: the panel says so briefly ("Das habe ich nicht verstanden"). It does not fall through to the cloud on its own, because that would send audio out that you did not address to anyone.

Why the hub calls Home Assistant with text, and not its whole voice pipeline (`assist_pipeline/run` with audio): the hub keeps the routing, the presets and the playback in one place, the Pi gets no audio load, and Grok mode uses the same pieces. Home Assistant stays the part that knows the house.

### Grok mode

You enter it on purpose: the phrase "Frag Grok" (Speech-to-Phrase knows it like any command), a Grok tile on the screen, or later its own wake word. The panel answers "Ja?" and listens; the next utterance is for Grok.

1. The hub sends the recorded utterance to xAI's speech-to-text (`/v1/stt`, batch). That is your idea of sending the sample instead of local STT: no local free-speech model is needed in this phase, and the German is better than what a small CPU can run.
2. The hub sends the text to the Grok chat API with the conversation so far. The hub keeps that history per frame; the API does not know your grok.com chats.
3. Piper speaks the answer in the character voice, sentence by sentence as the text streams in.
4. After the answer the panel listens again for a few seconds without the wake word, so it is a conversation. Silence, "Danke" or a tap ends it, and the history is dropped.

Delay is not a goal in this phase *(estimate: 2 to 5 s from the end of speech to the first word)*.

Not chosen for now: Grok's realtime voice agent (`wss://api.x.ai/v1/realtime`, the OpenAI Realtime protocol). It takes audio and answers in audio, faster and with interruptions, but it always speaks itself, in xAI's voices or a custom voice made at xAI. Our character voice would then live at xAI and sound different from the house answers. It stays the option for a later "conversation mode". The same bridge would then also speak to OpenAI's realtime API.

Later, not now: Grok gets tools from the hub (the same functions as `/api/v1` and MCP), so "Frag Grok, ob irgendwo noch Licht an ist" works. Other models (Claude, ChatGPT) are a second entry phrase and a second client in the hub; the path is the same.

## Agents speaking on the panel

The reverse direction: an agent wants the panel to say something. The hub gets `speak` (route and MCP tool: frame, text, priority), and Piper turns it into audio on the hub. It obeys the quiet hours from `docs/system-api-plan.md` (Sound). This is the "announcements" part of `audio_out`.

## Wake word

On the panel, after the ESP-SR front end, so the hub never hears a room unless the panel was woken or tapped.

1. First: tap on the assistant tile. No wake word.
2. Then: a stock ESP-SR WakeNet word. It runs out of the box on the P4, and because the codec output is wired into ES7210 channel 3 as the echo reference (vendor docs), it also works while the panel is talking.
3. Then: our own word, the name of the character, trained with microWakeWord from synthetic samples. Those samples come from the character voice (below) plus other voices. microWakeWord is packaged for ESPHome, not for plain ESP-IDF, so it needs a port (TensorFlow Lite Micro and its feature front end). A spike decides; the fallback is Espressif's paid WakeNet training for a custom word.

A second word for Grok ("Hey Grok") is possible with microWakeWord and would replace "Frag Grok".

## The character voice

Piper cannot clone a voice by itself, but it can be trained on one, and a trained Piper voice runs in real time on a small CPU. So the character voice is distilled into Piper:

1. Samples of the designed voice: a few minutes of clean speech at least, more is better. We need the right to use them; no voice of a real person who has not agreed.
2. A cloning model that speaks German (XTTS v2 or F5-TTS; both are non-commercial licences, fine for a private house) reads 1,500 to 3,000 German sentences in that voice, including the house words: rooms, devices, numbers, times.
3. Bad takes are filtered out: by an STT check (the text must come back) and by listening to a sample.
4. A Piper voice is fine-tuned on that set, starting from an existing German Piper voice (Thorsten).
5. The result is one ONNX file and its JSON, mounted into the Piper container on the homeserver.

Steps 2 to 4 need a GPU once, for some hours. Only the samples and the generated sentences go there, never room audio. Which GPU is open (below).

Until the voice exists, Piper speaks with the stock German voice `de_DE-thorsten-medium`.

## Making it fast for house commands

Budget from the end of speech to the light switching *(estimate)*:

| Step | Time |
| --- | --- |
| Silence until the device ends the utterance (VAD) | 300 to 500 ms |
| Speech-to-Phrase on the homeserver | under 500 ms |
| `conversation/process` on the Pi, and the service call | 100 to 300 ms |
| Total, the light switches | about 1 to 1.3 s |
| Piper, first audio of a short answer | 200 to 500 ms after that |

What keeps it fast:

- The action does not wait for the spoken answer. The tile changes as soon as Home Assistant reports it.
- The panel reacts at once to the tap or the wake word: a short sound and `zuhoeren`.
- Short answers. A command the screen already shows as done can answer with a sound instead of a sentence (a setting).
- Audio streams in both directions while it is being made; nothing waits for a whole file except the Grok STT request.

## Protocol and hub changes

- `hello.features`: `audio_in`, `audio_out` (constants in `fernanzeiger-proto`; reserved in `docs/clients.md`).
- `/audio`: as in `docs/esp32-client.md`. Auth today is a shared secret `FERNANZEIGER_AUDIO_TOKEN` as query `token=` plus `frame_id=` (first piece of per-client tokens). Control messages (JSON text): `start` (optional `cause`: `tap` or `wake`), `end_of_speech`, `playback_start` (hub → panel, with `rate` / `transcript` / `text`), `playback_done` (hub → panel: stream ended; panel → hub: playback drained ACK), `mode` (`house` or `external`), `error`. Binary frames are PCM s16le mono **16 kHz both ways**. Piper may synthesize at 22.05 kHz; the hub resamples to 16 kHz before streaming and keeps the socket open until the panel ACKs `playback_done`.
- Hub: `fernanzeiger-voice` (Wyoming STT/TTS) and `HaHandle::conversation_process`. Env: `FERNANZEIGER_AUDIO_TOKEN`, `FERNANZEIGER_WYOMING_ASR`, `FERNANZEIGER_WYOMING_TTS`, optional `FERNANZEIGER_VOICE_LANGUAGE` (default `de`). Still open: xAI client, per-frame Grok history, `speak`, per-device tokens.
- Fixtures for every new *frame* message in `protocol/fixtures/`. `/audio` control is not on the `/frame` envelope.

## Order

| Step | What | Done when |
| --- | --- | --- |
| V0 | Spike on the homeserver, no panel: Speech-to-Phrase and Piper as containers, connected to Home Assistant; a script plays recorded German commands and measures. xAI STT with the same recordings. Runbook: `deploy/voice/` (`compose.yaml` + `measure.py`). | Times and hit rates filled in below, against the budget above. |

### V0 results

Measured on the homeserver, 2026-10-29. Sample phrase hit: `schalte das Licht in der Küche aus` → HA `Licht ausgeschaltet`. The homeserver has no capture device (`arecord` / ALSA card 0 missing); WAV was supplied separately. Piper-only first audio ~363 ms OK.

```
=== V0 measure ===
transcript: 'schalte das Licht in der Küche aus'
ha reply:   'Licht ausgeschaltet'
STT (Speech-to-Phrase)          622.1 ms OVER (budget 500 ms)
HA conversation/process         241.1 ms OK
Piper first audio               398.6 ms OK
Piper total                     399.5 ms
STT+HA (to switch)              863.2 ms OK
```

STT alone is ~120 ms over the 500 ms budget; **STT+HA to switch (863 ms) is under the 1.3 s budget**, so V0 is accepted. xAI STT not measured yet (V3). Pronunciation-guess warnings for English / junk Assist names are expected until Assist exposure is cleaned further.

| V1 | Hub: `/audio`, the token, Wyoming, `conversation/process`, Piper back. Hub side done (mock Wyoming tests). Left: `fz_sim` mic client against a live homeserver + HA. | A command spoken into the laptop switches a light and the answer plays. |
| V1a | Wire contract: hub always emits 16 kHz to the panel (resample Piper if needed); wait for panel `playback_done` ACK before FIN; hub logs transcript/matched per turn. Panel plays 1:1 at capture rate. PCM inbox so TTS chunks are not dropped. | **Board OK (Oct 2026):** `playback_start rate=16000`, `playback pcm N bytes @ 16000 Hz`, full reply, hub `voice playback ack`. Post-ACK `TCP_CLOSED_FIN` is normal hang-up, not mid-phrase cut-off. |
| V1b | STT/Assist diagnosis from hub transcript logs (listen_ms, phrases). Expand Speech-to-Phrase via `deploy/voice/custom_sentences/de/sentences.yaml` when logs show high-peak `stt=empty` (do not swap ASR — freer STT stays V3/Wyoming). | After STP retrain: natural light/area wording matches; „nicht verstanden“ only when truly unmatched. |
| V2 | Panel: codec in/out (BSP ES8311/ES7210), tap to talk → `/audio`, playback. Fixed listen window (no ESP-SR VAD yet). Set `FZ_AUDIO_TOKEN` to match the hub. | Tap the assistant on the board; a spoken house command switches a light and the answer plays. |
| V3 | Freer STT path (Wyoming swap and/or xAI): house commands without exact STP wording; plus Grok mode (entry phrase/tile, chat window, external mark). | Natural German house commands work; short Grok conversation from the panel. |
| S1 | Local UI/alert sounds: `design/sounds/` + `fz_audio` mixer (host) + hub `play_sound` route/MCP tool + ESP32 client handling (feature `audio_out`). Codec out on the board still needs bring-up section 5. | Samples and mixer tests green; a tone plays on the board when the speaker path exists. |
| V4 | `speak` and the announcement sounds. | An agent makes the panel speak. |
| V5 | Wake word: stock WakeNet, then the microWakeWord spike and the character name. | The panel wakes on the name, also while it plays audio. |
| V6 | The character voice into Piper. | Every answer in the character voice. |

V0 and V1 need no board. V6 can run in parallel as soon as the samples exist.

## Risks

| Risk | Answer |
| --- | --- |
| Speech-to-Phrase misses German commands said differently | Its phrases follow Home Assistant's sentence templates; add our own sentences (V1b). Board (Oct 2026): exact `schalte Licht in der Küche aus/ein` works; other wording → `stt=empty` with high `peak`. Product preference: freer house STT (not phrase-locked) — that is a Wyoming/xAI swap (V3), not more V1 phrase training. |
| The small CPU is too slow for something added later (local free speech) | The engines are behind Wyoming; a faster box takes them over without a change in the hub. |
| microWakeWord does not port to the P4 without ESPHome | Stock WakeNet stays; Espressif's training for a custom word. |
| The cloned voice set has artefacts, and Piper learns them | Filter harder; more and cleaner samples; fewer sentences of higher quality. |
| ESP-SR on our pinned ESP-IDF (5.5.5) | Use a current ESP-SR 2.5.x: its changelog fixes P4 crashes on ESP-IDF 5.5.1 and 5.5.2. Checked at V2. |
| xAI changes or retires the STT endpoint | The STT client is one small part of the hub; another external STT replaces it. |

## Open questions

- The GPU for training the voice once: a rented one for a few hours, or a PC with an NVIDIA card?
- The samples for the character voice, and its name (it is also the wake word).
- How long the follow-up window stays open, and whether the panel ends Grok mode by itself after an answer.
- Whether a command that is visibly done gets a spoken answer or only a sound.

## Sources

- ESP-SR for the ESP32-P4: https://docs.espressif.com/projects/esp-sr/en/latest/esp32p4/ and the component changelog https://components.espressif.com/components/espressif/esp-sr
- Speech-to-Phrase: https://github.com/OHF-Voice/speech-to-phrase and https://home-assistant.io/blog/2025/02/13/voice-chapter-9-speech-to-phrase
- xAI STT and TTS APIs (release notes, third-party): https://telnyx.com/release-notes/xai-grok-tts-stt-api and https://openrouter.ai/x-ai/grok-stt-1.0/api
- Grok realtime voice (third-party docs): https://docs.pipecat.ai/server/services/s2s/grok and https://pydantic.dev/docs/ai/realtime/xai/
- Piper and voice cloning licences: https://www.promptquorum.com/fr/power-local-llm/local-tts-voice-cloning-piper-coqui-xtts

The xAI facts come from third-party pages and release notes; they are checked against docs.x.ai at V0.
