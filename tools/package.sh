#!/bin/bash
# Usage: tools/package.sh <path/to/libamperelite.so> [out-dir]   -> out-dir/AmpereLite-<version>.levipack
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd); SO=${1:?path to libamperelite.so}; OUT=${2:-$ROOT/dist}
VER=$(python3 -c "import json;print(json.load(open('$ROOT/package/manifest.json'))['version'])")
STAGE=$(mktemp -d); mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
cp -r "$ROOT/package/manifest.json" "$ROOT/package/icon.png" "$ROOT/package/config" "$STAGE/"; cp "$SO" "$STAGE/libamperelite.so"
(cd "$STAGE" && zip -r -X "$OUT/AmpereLite-$VER.levipack" manifest.json icon.png libamperelite.so config)
echo "wrote $OUT/AmpereLite-$VER.levipack"
