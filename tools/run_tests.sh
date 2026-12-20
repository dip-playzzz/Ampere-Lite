#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"; : "${DEPS:?set DEPS}"
mkdir -p build/host
SRC=$(ls src/*.cpp | grep -vE "Main.cpp|GameBridge.cpp|AmpereLiteRenderer.cpp")
# Do not pipe compiler output through grep: that can hide the compiler's exit code
# and accidentally run a stale test binary from a previous build.
g++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I shim -I src -I third_party/gles -I "$DEPS/fmt/include" \
  tests/host_tests.cpp $SRC "$DEPS/fmt/src/format.cc" -x c third_party/lz4.c third_party/lz4hc.c -lpthread -ldl -o build/host/tests
./build/host/tests
