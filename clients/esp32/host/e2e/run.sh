#!/usr/bin/env bash
# Start the real hub with the repository's templates, run fz_e2e against it, stop the hub.
#
#   clients/esp32/host/e2e/run.sh <path to fz_e2e> [path to the hub binary]
#
# Without a hub binary it builds one with cargo.
set -euo pipefail

root="$(cd "$(dirname "$0")/../../../.." && pwd)"
e2e="${1:?usage: run.sh <fz_e2e> [hub binary]}"
hub="${2:-}"
if [ -z "$hub" ]; then
  (cd "$root/hub" && cargo build -p fernanzeiger-server --locked >&2)
  hub="$root/hub/target/debug/fernanzeiger-hub"
fi

port="${FZ_E2E_PORT:-$((20000 + RANDOM % 20000))}"
token="e2e-token"
log="$(mktemp)"

FERNANZEIGER_BIND="127.0.0.1:$port" \
FERNANZEIGER_API_TOKEN="$token" \
FERNANZEIGER_TEMPLATES="$root/protocol/templates" \
  "$hub" >"$log" 2>&1 &
pid=$!
trap 'kill $pid 2>/dev/null || true; wait $pid 2>/dev/null || true' EXIT

for _ in $(seq 1 50); do
  if (exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null; then break; fi
  sleep 0.1
done

if ! "$e2e" "$port" "$token"; then
  echo "--- hub log ---" >&2
  cat "$log" >&2
  exit 1
fi
