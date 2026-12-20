// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Entity visibility with partial-visibility estimation: frustum + distance + occlusion (HZB pyramid when a CPU
// copy exists, GPU query ring verdict otherwise) and a coverage fraction from a 3x3x3 sample grid.
#include <functional>
#include "Common.hpp"
#include "Config.hpp"
#include "HZBOcclusionCuller.hpp"

namespace fl {

class EntityVisibilityTester {
 public:
  enum class Verdict { Hidden, Partial, Visible };
  struct Result { Verdict verdict = Verdict::Visible; float visibleFraction = 1.f; bool outOfRange = false; };
  struct Context {
    Frustum frustum; Mat4 viewProj; Vec3 camPos;
    const HZBOcclusionCuller::Pyramid* pyramid = nullptr;       // optional CPU depth pyramid
    std::function<int(uint32_t group)> queryVerdict;            // optional: -1 unknown, 0 hidden, 1 visible (GPU query ring)
    std::function<bool(int cx, int cz)> isRealChunkLoaded;      // entities in LOD-only chunks are never drawn
    float distanceScale = 1.f;
  };
  void configure(const EntityConfig& c) { mCfg = c; }
  Result test(const AABB& box, const Context& ctx, uint32_t queryGroup = 0) const;
  // How many of the 27 sample points inside the box are not hidden by the pyramid (0..1).
  static float coverage(const AABB& box, const Mat4& vp, const HZBOcclusionCuller::Pyramid& pyr);
 private:
  EntityConfig mCfg;
};

}  // namespace fl
