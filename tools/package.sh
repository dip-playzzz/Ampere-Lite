#!/bin/bash
# Usage: tools/package.sh <path/to/libframestabilizer.so> [out-dir]   -> out-dir/FrameStabilizer-<version>.levipack
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd); SO=${1:?path to libframestabilizer.so}; OUT=${2:-$ROOT/dist}
VER=$(python3 -c "import json;print(json.load(open('$ROOT/package/manifest.json'))['version'])")
STAGE=$(mktemp -d); mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
cp -r "$ROOT/package/manifest.json" "$ROOT/package/icon.png" "$ROOT/package/config" "$STAGE/"; cp "$SO" "$STAGE/libframestabilizer.so"
(cd "$STAGE" && zip -r -X "$OUT/FrameStabilizer-$VER.levipack" manifest.json icon.png libframestabilizer.so config)
echo "wrote $OUT/FrameStabilizer-$VER.levipack"
