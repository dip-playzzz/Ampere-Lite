// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "DepthPrepassRenderer.hpp"

namespace fl {

void DepthPrepassRenderer::run(const DrawFn& draw, bool reverseZ) {
  auto& g = gl::api();
  if (!mCfg.depthPrepass) { draw(Pass::ColorSingle); return; }
  g.glEnable(GL_DEPTH_TEST);
  // Phase 1: depth only (colour writes off -> the fragment stage is nearly free)
  g.glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE); g.glDepthMask(GL_TRUE); g.glDepthFunc(reverseZ ? GL_GREATER : GL_LESS);
  draw(Pass::Depth);
  // Phase 2: colour only where depth == prepass depth; no depth writes
  g.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); g.glDepthMask(GL_FALSE); g.glDepthFunc(GL_EQUAL);
  draw(Pass::ColorEqual);
  g.glDepthMask(GL_TRUE); g.glDepthFunc(reverseZ ? GL_GEQUAL : GL_LEQUAL);
  ++mCount;
}

}  // namespace fl
