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
- Datenschutz: **nie Cloud-STT** für Hausbefehle. Audio fürs Haus bleibt im LAN.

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
2. **Sonst Needle 3** (Cactus, 8–29 MB, Build `linux-x86_64`) als Router.
   Tools z. B. `light_set`, `cover_set`, `climate_set`, `scene_activate`, `ask_grok`.
   Geräte und Räume kommen **live aus HA** als Tool-Angaben, nicht fest eintrainiert.
3. **Confidence-Gate:** hoch = ausführen; mittel = nachfragen („Meinst du das Küchenlicht?“);
   leer = „Das kann ich nicht“.

Das entspricht dem besprochenen Hybrid **C** (klar-extern / „Frag Grok“ → ChatBrain;
sonst HA zuerst; nach Miss Router/Needle), nicht dem alten „nur Phrasen-STP + nur
explizites Frag Grok“.

## Audio-Regel

- Panel ↔ Hub immer **16 kHz mono, 16 Bit**, beide Richtungen.
- Hub resampelt TTS-Ausgabe (Piper 22,05 kHz, andere oft 24 kHz) **einmal** auf 16 kHz.
- **Stateful** Streaming-Resampler (`rubato` oder `soxr`), Zustand über Chunk-Grenzen halten.
  Kein Sample-Droppen, keine lineare Interpolation (sonst Knacksen).
- `/audio` bleibt offen bis Panel-`playback_done`-ACK (bereits V1a board-proven).

## Engines V1

| Rolle | Wahl |
| --- | --- |
| STT | **Whistle** (`pip cactus-needle`, `language="de"`, keywords = Raum- und Gerätenamen aus HA). Fallback: Speech-to-Phrase (Wyoming). |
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

- **Zotac N5100, 8 GB, keine GPU** — Ziel-Host für Hub + lokale Engines (Whistle/Needle/Piper). Voraussichtlich ausreichend für V1; messen in Schritt 6.
- Mac (M2 Max) — Fine-Tuning Needle (Schritt 7), optional frühe Standalone-Tests (Schritt 6).
- Mac mini / stärkere Box — **nur falls** Schritt 6 zeigt, dass der N5100 für lokales freies STT/Router nicht reicht (Plan-Text war abgeschnitten; hier so festgehalten, bis Till anders entscheidet).

## Bezug zum alten Konzept

| Thema | `voice-concept.md` | Dieser Plan |
| --- | --- | --- |
| Haus-STT | Speech-to-Phrase (Phrasen) | Whistle frei lokal; STP nur Fallback |
| Grok | nur bewusster Einstieg; xAI-STT für Grok-Utterances | Router darf Grok wählen; **kein** Cloud-STT für Haus |
| Wire 16 kHz + ACK | V1a (board OK) | bleibt; Resampler wird stateful |
| Engines | Wyoming-first | Ports; Whistle/Needle nicht Wyoming-native |

## Offene Klärungen (vor/bei den Schritten)

1. Schreibweise **Whistle** vs. Whisper — Plan meint Cactus-Needle-STT (`pip cactus-needle`)? Bitte bestätigen.
2. Needle 3 als **Router mit Tools** vs. nur Klassifikator — Tool-Ausführung geht über Hub→HA, nicht Needle direkt an Geräte?
3. Hardware-Satz „Mac mini erst für lokale…“ war in der Vorlage abgeschnitten — Ergänzung oben prüfen.
