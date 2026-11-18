# Fernanzeiger Voice – Gesamtplan

Präzisiert und überstimmt schrittweise `docs/voice-concept.md` für den freien
Hausbefehl-Pfad. Das Konzept bleibt Hintergrund (Charakterstimme, V0-Zahlen);
das Wake-Word ist Schritt 10. Wo dieser Plan widerspricht, gilt **dieser Plan**.

## Vorgehen für Cursor

- Lies zuerst `docs/voice-concept.md`. Arbeite gegen diesen Plan (`docs/voice-plan.md`).
- Melde Widersprüche zu Code oder Konzept, **bevor** du etwas änderst.
- Jeder Schritt = eigener Branch + kleiner PR. **Nicht mergen ohne Tills OK.**
- Branch-Namen: `cursor/<kurzname>-3664`.

## Ziel

- Freie deutsche Sprache für Hausbefehle, **lokal** auf dem Zotac N5100 (nur CPU, keine GPU).
- ChatBrain nur, wenn das konfigurierte Stichwort greift oder Needle per `ask_chat`
  weiterleitet (Tills Default-Stichwort: „Frag Grok“; Default-Provider: xAI/Grok).
- Datenschutz: **STT immer lokal (Whistle)**, auch bei ChatBrain-Turns. In die Cloud
  geht nur erkannter **Text**, nie Audio.
- **Kein Python auf dem Zotac**, wenn vermeidbar.

## Architektur

```
Panel (Mic, Lautsprecher, VAD/Wake-Word)
  --16 kHz mono PCM s16le-->
Hub (Zotac): VAD → STT → Routing → HouseBrain (HA) | ChatBrain → TTS
  --16 kHz mono PCM s16le-->
Panel

HA (Pi, 192.168.178.200): nur Text / saubere Befehle, kein Audio.
```

Wake-Word (Schritt 10) entscheidet auf dem Panel. Erst danach — oder nach einem
Tap — geht Audio an den Hub. Kein Dauerstream.

Ports im Hub (austauschbar):

| Port | Rolle |
| --- | --- |
| `SttEngine` | freies lokales STT (+ optional STP-Fallback); VAD davor |
| `TtsEngine` | Piper (Wyoming) u. a. |
| `Router` | Needle / Confidence-Gate (+ kritische Rückfrage) |
| `HouseBrain` | HA `conversation/process` (+ später Tool-Pfade) |
| `ChatBrain` | anbieterneutrales Outside-LLM (OpenAI-kompatibel) |
| `Session` | Hörzustand, Ruhezeiten, Chat-Folgefragen; später Barge-in — pro Frame |

### Verstehen in drei Stufen

1. **Text an HA** `conversation/process` (`language="de"`). Versteht HA den Satz → fertig.
2. **Sonst Needle 3** (Cactus, 8–29 MB, Build `linux-x86_64`) als **Router only**:
   liefert Tool-Aufruf-Vorschlag + Confidence (Tools z. B. `light_set`, `cover_set`,
   `climate_set`, `scene_activate`, `ask_chat`). Geräte/Räume live aus HA als Tool-Schema;
   Schema und Whistle-Keywords **automatisch aktualisieren**, wenn Geräte/Räume in HA
   dazukommen.
   **Needle ruft HA nie direkt auf.** Ausführen: Hub `Router` → `HouseBrain` → HA
   (bzw. `ChatBrain` bei `ask_chat`).
3. **Confidence-Gate:** hoch = ausführen; mittel = nachfragen („Meinst du das Küchenlicht?“);
   leer = „Das kann ich nicht“.
   **Sicherheitsregel:** kritische Aktionen (Schlösser, Garage, Alarm, Autos) brauchen
   **immer** eine Rückfrage, unabhängig von der Confidence.

### Routing (Hybrid C, fest)

- **Nur** das konfigurierte Stichwort (Default „Frag Grok“) geht **direkt** an ChatBrain.
- Alles andere: zuerst HA; bei Miss Needle.
- Needle darf per Tool `ask_chat` an ChatBrain weiterleiten.
- Kein stiller Cloud-Fallback ohne Stichwort oder `ask_chat`.

### ChatBrain (anbieterneutral)

Grok ist nur Tills Default, nicht die Architektur.

- Beliebige **OpenAI-kompatible** API (xAI/Grok, Gateways wie OpenRouter oder LiteLLM,
  lokale Server wie Ollama oder LM Studio).
- Config: Base-URL, Modell, API-Key (aus Env/Secret), Systemprompt, Timeout,
  Stichwort (Default „Frag Grok“).

## Audio-Regel

- Panel ↔ Hub immer **16 kHz mono, 16 Bit**, beide Richtungen.
- Hub resampelt TTS-Ausgabe (Piper 22,05 kHz, andere oft 24 kHz) **einmal** auf 16 kHz.
- **Stateful** Streaming-Resampler (`rubato` oder `soxr`), Zustand über Chunk-Grenzen halten.
  Kein Sample-Droppen, keine lineare Interpolation (sonst Knacksen).
- `/audio` bleibt offen bis Panel-`playback_done`-ACK (bereits V1a board-proven).

## Engines V1

| Rolle | Wahl |
| --- | --- |
| STT | **Whistle** (Cactus): `language="de"`, keywords = Raum-/Gerätenamen aus HA (auto-refresh). **VAD davor** (sonst erfindet Whistle Text bei Geräuschen). Max. **30 s** Audio pro Durchgang. **Nicht** OpenAI Whisper / Speaches. Fallback: Speech-to-Phrase (Wyoming). |
| Router | **Needle 3** (Cactus), nur Routing + Confidence; Hub führt aus. |
| Integration | **Bevorzugt FFI** im Rust-Hub: Cactus C-Bibliothek (`libneedle.a` + `needle.h`, `linux-x86_64`). Dieselbe Engine lädt `whistle.cact` und `needle3.cact`. **Vor Schritt 2 prüfen**, dass FFI für Whistle **und** Needle verfügbar ist. Falls nicht: kleiner lokaler Dienst daneben (Whistle bevorzugt mit Wyoming-Schnittstelle). Kein Python auf dem Zotac, wenn vermeidbar. Hinweis: Cactus-API ist process-global / nicht thread-safe → Hub braucht Mutex oder dedizierten Worker. |
| TTS | Piper (Wyoming). |
| Duplex | V1 half-duplex; Barge-in später (Schritt 9 / Session). |

## Voraussetzungen in HA (Till / IT — nicht Teil der PRs)

- Aufräumen: Areas, saubere deutsche Namen, Aliase, Sonoff-Switches als Licht,
  nur relevante Entitäten für Assist freigeben.
- Eigener Long-Lived-Token für den Hub.

## Schritte

| # | Was | Done when |
| --- | --- | --- |
| **1** | Audio-Pfad im Hub: 16-kHz-Policy + **stateful gefilterter** Resampler (`rubato`/`soxr`, Zustand über Chunk-Grenzen). Entscheidung steht (Streaming braucht Filter+State; keine lineare Interpolation). | Resampler stateful; Wire bleibt 16 kHz; **Regressionstest Pflicht:** dasselbe Signal einmal am Stück und einmal in kleinen Chunks resampeln — Ergebnisse müssen praktisch gleich sein |
| **2** | Gate: FFI Whistle+Needle vorhanden? Dann `SttEngine`-Port + Whistle-Adapter (FFI). Sonst kleiner lokaler Dienst (Whistle → Wyoming bevorzugt). VAD vor STT; max. 30 s/Durchgang; Keywords aus HA (auto-refresh). | Hub kann freies DE-STT (lokal), ohne Python auf dem Zotac wenn FFI geht |
| **3** | `HouseBrain`-Adapter: `conversation/process`, Fehler (`no_intent_match`, `no_valid_targets`) sauber auswerten | HA-Miss vs. Erfolg unterscheidbar |
| **4** | `TtsEngine`-Port + Piper-Adapter (Wyoming) | V1 mit festen Befehlen Ende-zu-Ende (wie heute, über Ports) |
| **5** | `Router`-Port + Needle-Adapter + Confidence-Gate + kritische Rückfrage; `ChatBrain` (OpenAI-kompatibel, Config); Stichwort-Routing; Tool-Schema aus HA (auto-refresh); `Session` (Hörzustand, Ruhezeiten, Folgefragen) | freie Sprache; Chat nur nach Stichwort/`ask_chat`; kritische Aktionen immer mit Rückfrage |
| **6** | Messung **nach Schritt 5 im echten Betrieb** (Zotac + Panel/HA). Testset: 30–50 deutsche Sätze (Befehle, freie Formulierungen, Chat-Fragen). Trefferquote Router und Zeit Sprachende → Aktion. Ziel **&lt; ~1,3 s**. **Kein vorgezogener Deutsch-Test.** | Zahlen dokumentiert |

### Später / optional

| # | Was |
| --- | --- |
| **7** | Fine-Tuning Needle (nur wenn Schritt 6 auf Deutsch nicht gut genug): hunderte–tausend DE-Beispiele mit Tool-Aufruf (HA-Räume/Geräte + echte Sätze von Till). LoRA mit `cactus-needle` auf dem M2 Max MacBook Pro (32 GB). Ergebnis: `.cact`-Datei, unverändert auf dem Zotac. Gegen dasselbe Testset messen. |
| **8** | TTS-Bake-off: Piper vs Pocket TTS (Kyutai) vs Kokoro German. Zeit bis erstes Audio + Klang. |
| **9** | Barge-in / Full-Duplex: AEC am Panel (ES7210 Ch3 Referenz), Hub stoppt Playback, streamende TTS — hängt an `Session`. |

### Wake-Word (Panel)

Eigener kleiner Schritt, **nachdem** der Audio-Eingang (Mic-Capture) auf dem P4
steht. Nur der ESP32-P4-Client (Waveshare ESP32-P4 7B). Für den Android-Frame
nicht relevant (eingebautes Mic unbrauchbar). Unabhängig von Whistle/Needle auf
dem Hub; sitzt vor dem STT.

| # | Was |
| --- | --- |
| **10** | Freihändige Aktivierung: das Wake-Word wird **auf dem Gerät** erkannt, Audio geht erst danach an den Hub, kein Dauerstream. Kandidat: [microWakeWord](https://github.com/kahrendt/microWakeWord) (TensorFlow-Trainingsframework mit synthetischen Samples; Inferenz per TFLite Micro auf dem Mikrocontroller; eingesetzt bei ESPHome / Home Assistant). Alternative: Espressif ESP-SR WakeNet (weniger flexibel für eigene Wörter). Eigenes Wort, z. B. „Frag Grok“, passend zum konfigurierbaren ChatBrain-Stichwort. Training einmal offline auf dem Mac (M2 Max); kein Python auf dem Zotac, nur das trainierte Modell aufs Gerät. Offen: welches Mic die P4-Platine nutzt, die Fehlauslöserate, und ob Wake-Word und ChatBrain-Stichwort dasselbe sein sollen. |

## Hardware

- **Zotac N5100, 8 GB, keine GPU** — Ziel-Host für Hub + Whistle/Needle/Piper. Messen in Schritt 6 (echter Betrieb nach Schritt 5).
- **Mac (M2 Max, 32 GB)** — Fine-Tuning Needle (Schritt 7) und einmaliges Wake-Word-Training (Schritt 10). Nicht für vorgezogenen DE-Test.
- **Mac mini** (oder vergleichbare stärkere Box), wenn:
  1. Schritt 6 zeigt: N5100 schafft die Latenz (&lt; ~1,3 s) nicht, **oder**
  2. später lokaler Chat (größeres LLM / LFM3-Audio) auf eigener Maschine laufen soll.

## Abhängigkeit PR #69

- [PR #69](https://github.com/TillMatthis/fernanzeiger/pull/69) **gemerged** in `main` (2026-10-31): Panel `/audio` PCM-Inbox + kontinuierliches Play. Board-proven.
- Schritt 1 (Hub stateful Resampler) baut auf aktuellem `main` auf.
- Ältere #69-Docs („freies STT = V3“) werden durch diesen Plan überstimmt.

## Mehrphasen-Gesamtplan (gemeinsam)

Das ist der **eine** Bau-Fahrplan. Alte Konzept-Phasen (V0–V6) und dieser Stufenplan
sind zusammengeführt: Erledigtes bleibt erledigt; der freie lokale Pfad läuft über
Schritte 1–6 (dann optional 7–9). Das Wake-Word ist Schritt 10, sobald der
Audio-Eingang auf dem P4 steht.

```
Erledigt (Konzept + Board)
  V0     Engines/Messung auf Zotac (STP+Piper)
  V1/V2  /audio Hub+Panel Tap-to-Talk
  V1a    16 kHz Wire + ACK + Panel-PCM-Inbox  ← PR #69 auf main

Danach am Panel (unabhängig von 1–9, vor dem STT)
  10 Wake-Word on-device (microWakeWord); Stream zum Hub erst nach Erkennung

Nächste Bau-Phasen (dieser Plan)
  1  Hub: stateful Resampler + Chunk↔Ganz-Regression (Pflicht)
  2  SttEngine + Whistle (FFI bevorzugt; VAD; 30 s; HA-Keywords)
  3  HouseBrain: conversation/process + klare Miss-Fehler
  4  TtsEngine + Piper (Ports) — feste Befehle E2E über Ports
  5  Router + Needle + Gate + kritische Rückfrage + ChatBrain + Session
  6  DE-Testset + Latenz (&lt; ~1,3 s) im echten Betrieb nach 5

Später / optional
  7  Needle Fine-Tune (nur wenn 6 zu schwach)
  8  TTS-Bake-off (Piper / Pocket / Kokoro)
  9  Barge-in / Full-Duplex (AEC Panel; Session)

Konzept-Rest (Hintergrund, nicht ersetzt)
  V4 speak/Announce · V6 Charakterstimme Piper
  (V5 Wake-Word → Schritt 10; ChatBrain nach Schritt 5; kein Cloud-STT)
```

| Alte Phase | Status im gemeinsamen Plan |
| --- | --- |
| V0 | erledigt (Zahlen in `voice-concept.md`) |
| V1 / V2 Panel-Pfad | erledigt (Board) |
| V1a Wire/ACK/Inbox | erledigt (#69) |
| V1b STP-Phrasen erweitern | **nicht** der Hauptweg mehr; STP nur Fallback |
| V3 freieres STT / Grok | **aufgelöst** in Schritte 2+5 (+ ChatBrain); STT lokal |
| V5 Wake-Word | Schritt 10 (on-device, nach Mic-Capture) |
| S1 / V4 / V6 | bleiben Konzept-Hintergrund; nach 1–6 bzw. parallel wo sinnvoll |

## Bezug zum alten Konzept (Detail)

| Thema | `voice-concept.md` | Dieser Plan |
| --- | --- | --- |
| Haus-STT | Speech-to-Phrase (Phrasen) | Whistle (Cactus) frei lokal; STP nur Fallback; VAD; max. 30 s |
| Outside-LLM | bewusster Einstieg „Frag Grok“; xAI-STT für Grok-Audio | ChatBrain anbieterneutral; Stichwort konfigurierbar; STT lokal; Cloud nur Text |
| Wake-Word | V5: erst Stock-WakeNet, dann der Charaktername; „Hey Grok“ kann „Frag Grok“ ersetzen | Schritt 10: on-device auf dem P4, z. B. „Frag Grok“; microWakeWord, WakeNet nur Alternative; Stream erst nach Erkennung |
| Needle | — | nur Routing + Confidence; Hub führt aus; `ask_chat`; kritische Rückfrage |
| Wire 16 kHz + ACK | V1a (board OK) | bleibt; Resampler stateful+gefiltert; Chunk-Regression Pflicht |
| Engines | Wyoming-first | Ports; Whistle/Needle bevorzugt via Cactus-FFI (`libneedle.a`) |
| Session | Grok-Folgefenster | Hörzustand, Ruhezeiten, Folgefragen; später Barge-in |
