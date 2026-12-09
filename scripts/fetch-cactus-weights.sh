#!/usr/bin/env bash
# Download and verify Whistle + Needle .cact pins for cactus-rs 0.2.1.
# See docs/cactus-weights.md.
set -euo pipefail

DEST="${1:-/var/lib/fernanzeiger/cactus}"

WHISTLE_REV="b358ddadd89b7a713b5aa131f23032d3cca1b251"
NEEDLE_REV="c7c415a3d1b3d929014bc6e866d51ebb971f7089"
WHISTLE_SHA="b6e02f048568ac5d01a2042556c658061e699acbc0aa2a1439f52f3d461dffeb"
NEEDLE_SHA="c9d915eca282ed42d1a09b143b592adb4cc6744ffe2d294adf5cfc5548170c38"

WHISTLE_URL="https://huggingface.co/Cactus-Compute/whistle/resolve/${WHISTLE_REV}/whistle.cact"
NEEDLE_URL="https://huggingface.co/Cactus-Compute/needle3/resolve/${NEEDLE_REV}/needle3.cact"

mkdir -p "${DEST}"
cd "${DEST}"

echo "Fetching whistle.cact → ${DEST}/whistle.cact"
curl -fL --retry 3 -o whistle.cact "${WHISTLE_URL}"

echo "Fetching needle3.cact → ${DEST}/needle3.cact"
curl -fL --retry 3 -o needle3.cact "${NEEDLE_URL}"

echo "${WHISTLE_SHA}  whistle.cact" | sha256sum -c -
echo "${NEEDLE_SHA}  needle3.cact" | sha256sum -c -

chmod a+r whistle.cact needle3.cact
ls -lh whistle.cact needle3.cact
echo "OK. Set FERNANZEIGER_WHISTLE_WEIGHTS and FERNANZEIGER_NEEDLE_WEIGHTS to these paths (see docs/cactus-weights.md)."
