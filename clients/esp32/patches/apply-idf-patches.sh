#!/usr/bin/env bash
# Apply the patches this firmware needs to ESP-IDF (docs/esp32-rendering.md, "The display freeze").
# Safe to run again: a patch that is already in is left alone. Needs IDF_PATH (run export.sh first).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
idf="${IDF_PATH:?IDF_PATH is not set: source export.sh of ESP-IDF first}"
git_idf() { git -c safe.directory='*' -C "$idf" "$@"; }

for patch in "$here"/*.patch; do
  name="$(basename "$patch")"
  if git_idf apply --check "$patch" 2>/dev/null; then
    git_idf apply "$patch"
    echo "applied $name to $idf"
  elif git_idf apply --check --reverse "$patch" 2>/dev/null; then
    echo "already applied: $name"
  else
    echo "cannot apply $name to $idf ($(git_idf describe --tags 2>/dev/null || echo unknown version)); it is made for ESP-IDF v5.5.5" >&2
    exit 1
  fi
done
