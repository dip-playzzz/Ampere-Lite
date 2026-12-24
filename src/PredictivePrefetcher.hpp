// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Velocity-based prefetch: extrapolates the camera (elytra, horse, boat) and lists the LOD chunks it will
// need before they enter the frustum, so the horizon never pops in at speed.
#include <functional>
#include <vector>
#include "Common.hpp"
#include "Config.hpp"

namespace fl {

class PredictivePrefetcher {
 public:
  void configure(const PrefetchConfig& c) { mCfg = c; }
  // dt in seconds. Returns smoothed velocity (blocks/s).
  Vec3 observe(const Vec3& pos, double dt);
  // Chunks (nearest-first, at most maxChunksPerFrame) within the cone ahead of the camera, between the
  // vanilla radius and the LOD radius, not already in `have`.
  std::vector<uint64_t> predict(const Vec3& pos, int vanillaR, int lodR, const std::function<bool(int, int)>& have) const;
  Vec3 velocity() const { return mVel; }
  Vec3 predictedPosition(const Vec3& pos) const { return pos + mVel * mCfg.lookAheadSeconds; }
  float speed() const { return mVel.length(); }
 private:
  PrefetchConfig mCfg; Vec3 mVel; Vec3 mLast; bool mHave = false;
};

}  // namespace fl
