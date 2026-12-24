#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
# Usage: tools/package.sh <path/to/libamperelite.so> [out-dir]
# Writes out-dir/AmpereLite.mcmod            (LeviMC catalog; the name must match lip.toml and stays the same on every release)
#        out-dir/AmpereLite-<version>.levipack (manual import; identical contents)
# The archive holds manifest.json, icon.png, libamperelite.so and config/ at its ROOT (no wrapping folder).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd); SO=${1:?path to libamperelite.so}; OUT=${2:-$ROOT/dist}
VER=$(python3 -c "import json;print(json.load(open('$ROOT/package/manifest.json'))['version'])")
STAGE=$(mktemp -d); mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
rm -f "$OUT/AmpereLite.mcmod" "$OUT/AmpereLite-$VER.levipack"        # zip would otherwise UPDATE an old archive and keep stale entries
cp -r "$ROOT/package/manifest.json" "$ROOT/package/icon.png" "$ROOT/package/config" "$STAGE/"; cp "$SO" "$STAGE/libamperelite.so"
(cd "$STAGE" && zip -r -X "$OUT/AmpereLite.mcmod" manifest.json icon.png libamperelite.so config)
cp "$OUT/AmpereLite.mcmod" "$OUT/AmpereLite-$VER.levipack"
echo "wrote $OUT/AmpereLite.mcmod and $OUT/AmpereLite-$VER.levipack"
