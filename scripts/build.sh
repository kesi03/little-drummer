#!/bin/sh
# Build and validate little-drummer locally, then put the licences and cheat sheet in the zip.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
export PATH="$ROOT/scripts/shims:$PATH"
if [ -z "${HOME:-}" ]; then HOME="${USERPROFILE:-$ROOT}"; export HOME; fi

# little-drummer's repository root is the SDK, so there is nothing to fetch.

sh tools/build.sh firmware/little-drummer
python3 scripts/package.py
node tools/vibe-check.mjs build/little-drummer.wasm \
  --manifest firmware/little-drummer/firmware.json --seconds 5
