// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Two-phase rendering: depth-only pass over the opaque geometry first, then colour with GL_EQUAL so every
// pixel is shaded exactly once (maximises Early-Z / HSR hit rate on TBDR GPUs, overdraw -> ~0).
#include <functional>
#include "Config.hpp"
#include "GL.hpp"

namespace fl {

class DepthPrepassRenderer {
 public:
  enum class Pass { Depth, ColorEqual, ColorSingle };
  using DrawFn = std::function<void(Pass)>;
  void configure(const PrepassConfig& c) { mCfg = c; }
  // Leaves GL state (colour/depth masks and depth func) as the caller had it when done.
  void run(const DrawFn& draw, bool reverseZ);
  bool enabled() const { return mCfg.depthPrepass; }
  uint64_t prepassCount() const { return mCount; }
 private:
  PrepassConfig mCfg; uint64_t mCount = 0;
};

}  // namespace fl
