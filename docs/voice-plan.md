# Fernanzeiger Voice – Gesamtplan

Präzisiert und überstimmt schrittweise `docs/voice-concept.md` für den freien
Hausbefehl-Pfad. Das Konzept bleibt Hintergrund (Charakterstimme, Wake-Word,
V0-Zahlen); wo dieser Plan widerspricht, gilt **dieser Plan**.

## Vorgehen für Cursor

- Lies zuerst `docs/voice-concept.md`. Arbeite gegen diesen Plan (`docs/voice-plan.md`).
- Melde Widersprüche zu Code oder Konzept, **bevor** du etwas änderst.
- Jeder Schritt = eigener Branch + kleiner PR. **Nicht mergen ohne Tills OK.**
- Branch-Namen: `cursor/<kurzname>-3664`.

## Ziel

- Freie deutsche Sprache für Hausbefehle, **lokal** auf dem Zotac N5100 (nur CPU, keine GPU).
- Grok nur, wenn der Router es entscheidet oder auf „Frag Grok“.
- Datenschutz: **STT immer lokal (Whistle)**, auch bei Grok-Turns. In die Cloud geht nur erkannter **Text**, nie Audio.

## Architektur

```
Panel (Mic, Lautsprecher, VAD/Wake-Word)
  --16 kHz mono PCM s16le-->
Hub (Zotac): STT → HA-Versuch → Router → HouseBrain (HA) | ChatBrain (Grok) → TTS
  --16 kHz mono PCM s16le-->
Panel

HA (Pi, 192.168.178.200): nur Text / saubere Befehle, kein Audio.
```

Ports im Hub (austauschbar):

| Port | Rolle |
| --- | --- |
| `SttEngine` | freies lokales STT (+ optional STP-Fallback) |
| `TtsEngine` | Piper (Wyoming) u. a. |
| `Router` | Needle / Confidence-Gate |
| `HouseBrain` | HA `conversation/process` (+ später Tool-Pfade) |
| `ChatBrain` | Grok / Outside-LLM |
| `Session` | Grok-Folgefragen pro Frame |

### Verstehen in drei Stufen

1. **Text an HA** `conversation/process` (`language="de"`). Versteht HA den Satz → fertig.
2. **Sonst Needle 3** (Cactus, 8–29 MB, Build `linux-x86_64`) als **Router only**:
   liefert Tool-Aufruf-Vorschlag + Confidence (Tools z. B. `light_set`, `cover_set`,
   `climate_set`, `scene_activate`, `ask_grok`). Geräte/Räume live aus HA als Tool-Schema.
   **Needle ruft HA nie direkt auf.** Ausführen: Hub `Router` → `HouseBrain` → HA
   (bzw. `ChatBrain` bei `ask_grok`).
3. **Confidence-Gate:** hoch = ausführen; mittel = nachfragen („Meinst du das Küchenlicht?“);
   leer = „Das kann ich nicht“.

Hybrid **C**: klar-extern / „Frag Grok“ → ChatBrain; sonst HA zuerst; nach Miss Needle.

## Audio-Regel

- Panel ↔ Hub immer **16 kHz mono, 16 Bit**, beide Richtungen.
- Hub resampelt TTS-Ausgabe (Piper 22,05 kHz, andere oft 24 kHz) **einmal** auf 16 kHz.
- **Stateful** Streaming-Resampler (`rubato` oder `soxr`), Zustand über Chunk-Grenzen halten.
  Kein Sample-Droppen, keine lineare Interpolation (sonst Knacksen).
- `/audio` bleibt offen bis Panel-`playback_done`-ACK (bereits V1a board-proven).

## Engines V1

| Rolle | Wahl |
| --- | --- |
| STT | **Whistle** = STT von Cactus Compute (`pip install cactus-needle`), `language="de"`, keywords = Raum-/Gerätenamen aus HA. **Nicht** OpenAI Whisper / Speaches. Fallback: Speech-to-Phrase (Wyoming). |
| TTS | Piper (Wyoming). |
| Duplex | V1 half-duplex. |

## Voraussetzungen in HA (Till / IT — nicht Teil der PRs)

- Aufräumen: Areas, saubere deutsche Namen, Aliase, Sonoff-Switches als Licht,
  nur relevante Entitäten für Assist freigeben.
- Eigener Long-Lived-Token für den Hub.

## Schritte

| # | Was | Done when |
| --- | --- | --- |
| **1** | Audio-Pfad im Hub: 16-kHz-Policy + **stateful gefilterter** Resampler (`rubato`/`soxr`, Zustand über Chunk-Grenzen). Entscheidung steht (Streaming braucht Filter+State; keine lineare Interpolation). Unit-Tests sind Umsetzungshilfe, kein Entscheidungs-Gate. | Resampler stateful; Wire bleibt 16 kHz; Regressionstests optional/mit dabei |
| **2** | `SttEngine`-Port + Whistle-Adapter | Hub kann freies DE-STT (lokal) |
| **3** | `HouseBrain`-Adapter: `conversation/process`, Fehler (`no_intent_match`, `no_valid_targets`) sauber auswerten | HA-Miss vs. Erfolg unterscheidbar |
| **4** | `TtsEngine`-Port + Piper-Adapter (Wyoming) | V1 mit festen Befehlen Ende-zu-Ende (wie heute, über Ports) |
| **5** | `Router`-Port + Needle-Adapter + Confidence-Gate | freie Sprache + Grok nur nach Router/„Frag Grok“ |
| **6** | Testset: 30–50 deutsche Sätze (Befehle, freie Formulierungen, Grok-Fragen). Messen: Trefferquote Router und Zeit Sprachende → Aktion. Ziel **&lt; ~1,3 s**. Möglichst früh Standalone, notfalls auf dem Mac. | Zahlen dokumentiert |

### Später / optional

| # | Was |
| --- | --- |
| **7** | Fine-Tuning Needle (nur wenn Schritt 6 auf Deutsch nicht gut genug): hunderte–tausend DE-Beispiele mit Tool-Aufruf (HA-Räume/Geräte + echte Sätze von Till). LoRA mit `cactus-needle` auf dem M2 Max MacBook Pro (32 GB). Ergebnis: `.cact`-Datei, unverändert auf dem Zotac. Gegen dasselbe Testset messen. |
| **8** | TTS-Bake-off: Piper vs Pocket TTS (Kyutai) vs Kokoro German. Zeit bis erstes Audio + Klang. |
| **9** | Barge-in / Full-Duplex: AEC am Panel (ES7210 Ch3 Referenz), Hub stoppt Playback, streamende TTS. |

## Hardware

- **Zotac N5100, 8 GB, keine GPU** — Ziel-Host für Hub + Whistle/Needle/Piper. Messen in Schritt 6.
- **Mac (M2 Max, 32 GB)** — Fine-Tuning Needle (Schritt 7); optional frühe Standalone-Tests (Schritt 6).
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
Schritte 1–6 (dann optional 7–9).

```
Erledigt (Konzept + Board)
  V0     Engines/Messung auf Zotac (STP+Piper)
  V1/V2  /audio Hub+Panel Tap-to-Talk
  V1a    16 kHz Wire + ACK + Panel-PCM-Inbox  ← PR #69 auf main

Nächste Bau-Phasen (dieser Plan)
  1  Hub: stateful gefilterter Resampler (16 kHz Policy)
  2  SttEngine + Whistle (Cactus), STP Fallback
  3  HouseBrain: conversation/process + klare Miss-Fehler
  4  TtsEngine + Piper (Ports) — feste Befehle E2E über Ports
  5  Router + Needle (nur Routing) + Confidence-Gate  ← freie Sprache
  6  DE-Testset + Latenz (&lt; ~1,3 s) messen

Später / optional
  7  Needle Fine-Tune (nur wenn 6 zu schwach)
  8  TTS-Bake-off (Piper / Pocket / Kokoro)
  9  Barge-in / Full-Duplex (AEC Panel)

Konzept-Rest (Hintergrund, nicht ersetzt)
  V4 speak/Announce · V5 Wake-Word · V6 Charakterstimme Piper
  (Grok-Chat = ChatBrain nach Schritt 5; kein Cloud-STT)
```

| Alte Phase | Status im gemeinsamen Plan |
| --- | --- |
| V0 | erledigt (Zahlen in `voice-concept.md`) |
| V1 / V2 Panel-Pfad | erledigt (Board) |
| V1a Wire/ACK/Inbox | erledigt (#69) |
| V1b STP-Phrasen erweitern | **nicht** der Hauptweg mehr; STP nur Fallback |
| V3 freieres STT / Grok | **aufgelöst** in Schritte 2+5 (+ ChatBrain); STT lokal |
| S1 / V4 / V5 / V6 | bleiben Konzept-Hintergrund; nach 1–6 bzw. parallel wo sinnvoll |

## Bezug zum alten Konzept (Detail)

| Thema | `voice-concept.md` | Dieser Plan |
| --- | --- | --- |
| Haus-STT | Speech-to-Phrase (Phrasen) | Whistle (Cactus) frei lokal; STP nur Fallback |
| Grok | bewusster Einstieg; xAI-STT für Grok-Audio | Router/`ask_grok`; STT lokal; Cloud nur Text |
| Needle | — | nur Routing + Confidence; Hub führt aus |
| Wire 16 kHz + ACK | V1a (board OK) | bleibt; Resampler stateful+gefiltert |
| Engines | Wyoming-first | Ports; Whistle/Needle via Cactus |
