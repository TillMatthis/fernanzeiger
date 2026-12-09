# Cactus weights (Whistle + Needle)

Fernanzeiger does **not** download weights at runtime. The hub opens local
`.cact` files with `Weights::from_file` (`WhistleStt::open` /
`NeedleRouter::open`). Paths come from env:

| Env | File |
| --- | --- |
| `FERNANZEIGER_WHISTLE_WEIGHTS` | `whistle.cact` (STT) |
| `FERNANZEIGER_NEEDLE_WEIGHTS` | `needle3.cact` (router) |

Use the **container** paths when running under Compose (same path on the host
when the volume mount mirrors it). The hub image runs as `nobody`, so the files
must be world-readable (`chmod a+r`).

Pins match **cactus-rs / cactus-sys 0.2.1** (see `hub/Cargo.lock`). Re-check the
crate docs if you bump that dependency.

| File | Hugging Face repo | Pinned revision | Size (approx.) | SHA-256 |
| --- | --- | --- | --- | --- |
| `whistle.cact` | [Cactus-Compute/whistle](https://huggingface.co/Cactus-Compute/whistle) | `b358ddadd89b7a713b5aa131f23032d3cca1b251` | 16.9 MB | `b6e02f048568ac5d01a2042556c658061e699acbc0aa2a1439f52f3d461dffeb` |
| `needle3.cact` | [Cactus-Compute/needle3](https://huggingface.co/Cactus-Compute/needle3) | `c7c415a3d1b3d929014bc6e866d51ebb971f7089` | 35 MB | `c9d915eca282ed42d1a09b143b592adb4cc6744ffe2d294adf5cfc5548170c38` |

## Fetch (recommended)

From the repository root on a Linux host:

```bash
sudo ./scripts/fetch-cactus-weights.sh /var/lib/fernanzeiger/cactus
```

The script downloads both files, verifies the SHA-256 sums above, and sets
`a+r`. Override the destination with the first argument if you prefer another
directory (then point Compose and `.env` at the same path).

## Manual download

```bash
sudo mkdir -p /var/lib/fernanzeiger/cactus
cd /var/lib/fernanzeiger/cactus

sudo curl -fL --retry 3 -o whistle.cact \
  'https://huggingface.co/Cactus-Compute/whistle/resolve/b358ddadd89b7a713b5aa131f23032d3cca1b251/whistle.cact'

sudo curl -fL --retry 3 -o needle3.cact \
  'https://huggingface.co/Cactus-Compute/needle3/resolve/c7c415a3d1b3d929014bc6e866d51ebb971f7089/needle3.cact'

echo 'b6e02f048568ac5d01a2042556c658061e699acbc0aa2a1439f52f3d461dffeb  whistle.cact' | sudo sha256sum -c -
echo 'c9d915eca282ed42d1a09b143b592adb4cc6744ffe2d294adf5cfc5548170c38  needle3.cact' | sudo sha256sum -c -

sudo chmod a+r whistle.cact needle3.cact
```

## Compose and `.env`

`deploy/compose.yaml` mounts `/var/lib/fernanzeiger/cactus` read-only into the
hub container. In `deploy/.env` set:

```bash
FERNANZEIGER_WHISTLE_WEIGHTS=/var/lib/fernanzeiger/cactus/whistle.cact
FERNANZEIGER_NEEDLE_WEIGHTS=/var/lib/fernanzeiger/cactus/needle3.cact
```

With Whistle configured, Wyoming ASR (`FERNANZEIGER_WYOMING_ASR`) is only a
fallback. Piper TTS (`FERNANZEIGER_WYOMING_TTS`) is still required for spoken
replies — see [getting-started.md](getting-started.md).

After `docker compose -f deploy/compose.yaml up --build -d`, expect hub logs
along the lines of `voice STT: Whistle FFI (…/whistle.cact)` and
`voice Router: Needle FFI (…/needle3.cact)`, and `GET /health` with voice enabled.

## Notes

- Do not confuse hub env (`FERNANZEIGER_*_WEIGHTS`) with cactus-rs cache vars
  (`CACTUS_WHISTLE_WEIGHTS` / `CACTUS_NEEDLE_WEIGHTS`). Fernanzeiger uses the
  former.
- Architecture detail for the voice stack: `docs/voice-plan.md` (reference, not
  required for install).
