#!/usr/bin/env bash
# Local gate for Voice V1a (16 kHz wire + ACK + panel host tests).
# Does not replace on-device proof — run after code changes when GitHub Actions is unavailable.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# Catch the 347de5b rename footgun before anyone flashes a broken tip.
if grep -R --include='*.cpp' -n 'write_mono_pcm' "$ROOT/clients/esp32" >/dev/null 2>&1; then
  echo "error: write_mono_pcm still referenced — tip must include c52b397+ (play_mono_buffer)" >&2
  exit 1
fi
cd "$ROOT/hub"
cargo test -p fernanzeiger-voice
cargo test -p fernanzeiger-server --lib
cargo test -p fernanzeiger-server --test audio_ws
cd "$ROOT"
cmake -S clients/esp32/host -B build/esp32-host -DFZ_SANITIZE=ON
cmake --build build/esp32-host --parallel
ctest --test-dir build/esp32-host --output-on-failure
echo "voice V1a local smoke OK — still flash panel + rebuild hub for board proof"
