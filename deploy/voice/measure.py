#!/usr/bin/env python3
# V0 whistle-test: Wyoming STT → HA conversation/process → Piper TTS.
# Run on the homeserver after `docker compose up -d` (see README.md).
"""Measure Speech-to-Phrase, Home Assistant conversation/process, and Piper."""

from __future__ import annotations

import argparse
import asyncio
import json
import os
import sys
import time
import wave
from dataclasses import dataclass, field
from pathlib import Path
from typing import Optional
from urllib.parse import urlparse

from wyoming.asr import Transcribe, Transcript
from wyoming.audio import AudioChunk, AudioStart, AudioStop, wav_to_chunks
from wyoming.client import AsyncClient
from wyoming.tts import Synthesize

try:
    import websockets
except ImportError as exc:  # pragma: no cover
    raise SystemExit("install requirements.txt (needs websockets)") from exc


BUDGET_STT_MS = 500
BUDGET_HA_MS = 300
BUDGET_TTS_FIRST_MS = 500
BUDGET_TOTAL_SWITCH_MS = 1300


@dataclass
class Timings:
    stt_ms: Optional[float] = None
    ha_ms: Optional[float] = None
    tts_first_ms: Optional[float] = None
    tts_total_ms: Optional[float] = None
    transcript: str = ""
    ha_response: str = ""
    notes: list[str] = field(default_factory=list)


def env(name: str, default: str = "") -> str:
    return os.environ.get(name, default).strip()


def parse_tcp(uri: str) -> tuple[str, int]:
    parsed = urlparse(uri if "://" in uri else f"tcp://{uri}")
    host = parsed.hostname or "127.0.0.1"
    port = parsed.port or (10300 if "asr" in uri else 10200)
    return host, port


async def wyoming_transcribe(asr_uri: str, wav_path: Path, language: str) -> tuple[str, float]:
    host, port = parse_tcp(asr_uri)
    t0 = time.perf_counter()
    async with AsyncClient.from_uri(f"tcp://{host}:{port}") as client:
        await client.write_event(Transcribe(language=language).event())
        with wave.open(str(wav_path), "rb") as wav_file:
            for eventable in wav_to_chunks(wav_file, samples_per_chunk=1024, start_event=True, stop_event=True):
                await client.write_event(eventable.event())
        while True:
            event = await client.read_event()
            if event is None:
                raise RuntimeError("ASR closed without a transcript")
            if Transcript.is_type(event.type):
                text = Transcript.from_event(event).text or ""
                return text.strip(), (time.perf_counter() - t0) * 1000.0


async def wyoming_synthesize(tts_uri: str, text: str, out_wav: Optional[Path]) -> tuple[float, float, int]:
    host, port = parse_tcp(tts_uri)
    t0 = time.perf_counter()
    first_ms: Optional[float] = None
    rate = 22050
    width = 2
    channels = 1
    chunks: list[bytes] = []
    async with AsyncClient.from_uri(f"tcp://{host}:{port}") as client:
        await client.write_event(Synthesize(text=text).event())
        while True:
            event = await client.read_event()
            if event is None:
                break
            if AudioStart.is_type(event.type):
                start = AudioStart.from_event(event)
                rate, width, channels = start.rate, start.width, start.channels
                if first_ms is None:
                    first_ms = (time.perf_counter() - t0) * 1000.0
            elif AudioChunk.is_type(event.type):
                chunk = AudioChunk.from_event(event)
                if first_ms is None:
                    first_ms = (time.perf_counter() - t0) * 1000.0
                chunks.append(chunk.audio)
            elif AudioStop.is_type(event.type):
                break
    total_ms = (time.perf_counter() - t0) * 1000.0
    if out_wav is not None and chunks:
        out_wav.parent.mkdir(parents=True, exist_ok=True)
        with wave.open(str(out_wav), "wb") as wav_file:
            wav_file.setnchannels(channels)
            wav_file.setsampwidth(width)
            wav_file.setframerate(rate)
            wav_file.writeframes(b"".join(chunks))
    return first_ms or total_ms, total_ms, sum(len(c) for c in chunks)


async def ha_conversation(ha_http: str, token: str, text: str, language: str) -> tuple[str, float]:
    """conversation/process over the HA WebSocket (same path the hub will use)."""
    if not token:
        raise SystemExit("HA_TOKEN is required for --ha-only / full measure")
    base = ha_http.rstrip("/")
    if base.startswith("https://"):
        ws_uri = "wss://" + base[len("https://") :] + "/api/websocket"
    elif base.startswith("http://"):
        ws_uri = "ws://" + base[len("http://") :] + "/api/websocket"
    else:
        ws_uri = base
    t0 = time.perf_counter()
    async with websockets.connect(ws_uri, max_size=8 * 1024 * 1024) as ws:
        hello = json.loads(await ws.recv())
        if hello.get("type") != "auth_required":
            raise RuntimeError(f"unexpected HA hello: {hello}")
        await ws.send(json.dumps({"type": "auth", "access_token": token}))
        auth = json.loads(await ws.recv())
        if auth.get("type") != "auth_ok":
            raise RuntimeError(f"HA auth failed: {auth}")
        msg_id = 1
        await ws.send(
            json.dumps(
                {
                    "id": msg_id,
                    "type": "conversation/process",
                    "language": language,
                    "text": text,
                }
            )
        )
        while True:
            raw = json.loads(await ws.recv())
            if raw.get("id") != msg_id:
                continue
            if not raw.get("success", False):
                raise RuntimeError(f"conversation/process failed: {raw}")
            result = raw.get("result") or {}
            response = result.get("response") or {}
            speech = ""
            speech_block = response.get("speech") or {}
            if isinstance(speech_block, dict):
                plain = speech_block.get("plain") or {}
                speech = plain.get("speech") or ""
            if not speech:
                speech = json.dumps(response, ensure_ascii=False)[:200]
            return speech.strip(), (time.perf_counter() - t0) * 1000.0


def print_report(t: Timings) -> None:
    print()
    print("=== V0 measure ===")
    if t.transcript:
        print(f"transcript: {t.transcript!r}")
    if t.ha_response:
        print(f"ha reply:   {t.ha_response!r}")
    rows = [
        ("STT (Speech-to-Phrase)", t.stt_ms, BUDGET_STT_MS),
        ("HA conversation/process", t.ha_ms, BUDGET_HA_MS),
        ("Piper first audio", t.tts_first_ms, BUDGET_TTS_FIRST_MS),
        ("Piper total", t.tts_total_ms, None),
    ]
    switch = None
    if t.stt_ms is not None and t.ha_ms is not None:
        switch = t.stt_ms + t.ha_ms
        rows.append(("STT+HA (to switch)", switch, BUDGET_TOTAL_SWITCH_MS))
    for label, value, budget in rows:
        if value is None:
            continue
        mark = ""
        if budget is not None:
            mark = " OK" if value <= budget else f" OVER (budget {budget:.0f} ms)"
        print(f"{label:28} {value:8.1f} ms{mark}")
    for note in t.notes:
        print(f"note: {note}")
    print()


async def main_async(args: argparse.Namespace) -> int:
    asr_uri = args.asr or env("WYOMING_ASR", "tcp://127.0.0.1:10300")
    tts_uri = args.tts or env("WYOMING_TTS", "tcp://127.0.0.1:10200")
    ha_http = args.ha or env("HA_HTTP") or env("HA_WS_URI", "").replace("ws://", "http://").replace(
        "wss://", "https://"
    ).replace("/api/websocket", "")
    token = args.token or env("HA_TOKEN")
    language = args.language
    timings = Timings()

    if args.tts_only:
        out = Path(args.out) if args.out else Path("out") / "tts_only.wav"
        first, total, nbytes = await wyoming_synthesize(tts_uri, args.tts_only, out)
        timings.tts_first_ms, timings.tts_total_ms = first, total
        timings.notes.append(f"wrote {out} ({nbytes} bytes)")
        print_report(timings)
        return 0

    if args.ha_only:
        reply, ha_ms = await ha_conversation(ha_http, token, args.ha_only, language)
        timings.ha_response, timings.ha_ms = reply, ha_ms
        if args.speak_reply:
            out = Path(args.out) if args.out else Path("out") / "ha_reply.wav"
            first, total, nbytes = await wyoming_synthesize(tts_uri, reply or args.ha_only, out)
            timings.tts_first_ms, timings.tts_total_ms = first, total
            timings.notes.append(f"wrote {out} ({nbytes} bytes)")
        print_report(timings)
        return 0

    if not args.wav:
        raise SystemExit("pass --wav PATH, or --tts-only / --ha-only")
    wav_path = Path(args.wav)
    if not wav_path.is_file():
        raise SystemExit(f"missing wav: {wav_path}")

    text, stt_ms = await wyoming_transcribe(asr_uri, wav_path, language)
    timings.transcript, timings.stt_ms = text, stt_ms
    if not text:
        timings.notes.append("empty transcript — phrase miss or wrong language/model")
        print_report(timings)
        return 2

    if not args.skip_ha:
        reply, ha_ms = await ha_conversation(ha_http, token, text, language)
        timings.ha_response, timings.ha_ms = reply, ha_ms

    speak = timings.ha_response or text
    if not args.skip_tts:
        out = Path(args.out) if args.out else Path("out") / f"{wav_path.stem}_reply.wav"
        first, total, nbytes = await wyoming_synthesize(tts_uri, speak, out)
        timings.tts_first_ms, timings.tts_total_ms = first, total
        timings.notes.append(f"wrote {out} ({nbytes} bytes)")

    print_report(timings)
    ok = True
    if timings.stt_ms is not None and timings.stt_ms > BUDGET_STT_MS:
        ok = False
    if timings.ha_ms is not None and timings.ha_ms > BUDGET_HA_MS:
        ok = False
    if timings.stt_ms is not None and timings.ha_ms is not None:
        if timings.stt_ms + timings.ha_ms > BUDGET_TOTAL_SWITCH_MS:
            ok = False
    return 0 if ok else 1


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--wav", help="16 kHz mono WAV of a German house command")
    p.add_argument("--tts-only", metavar="TEXT", help="only Piper: synthesize TEXT")
    p.add_argument("--ha-only", metavar="TEXT", help="only HA conversation/process")
    p.add_argument("--speak-reply", action="store_true", help="with --ha-only, also Piper the reply")
    p.add_argument("--skip-ha", action="store_true")
    p.add_argument("--skip-tts", action="store_true")
    p.add_argument("--asr", help="Wyoming ASR URI (default WYOMING_ASR or tcp://127.0.0.1:10300)")
    p.add_argument("--tts", help="Wyoming TTS URI (default WYOMING_TTS or tcp://127.0.0.1:10200)")
    p.add_argument("--ha", help="HA HTTP base (default from HA_HTTP / HA_WS_URI)")
    p.add_argument("--token", help="HA long-lived token (default HA_TOKEN)")
    p.add_argument("--language", default="de")
    p.add_argument("--out", help="output WAV path for Piper")
    return p


def main() -> None:
    args = build_parser().parse_args()
    try:
        code = asyncio.run(main_async(args))
    except KeyboardInterrupt:
        code = 130
    sys.exit(code)


if __name__ == "__main__":
    main()
