// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// "Distant Generation": provisional LOD for chunks that were never generated, using a self-contained
// Perlin/fBm terrain generator (the Bedrock generator is not reachable without per-version signatures).
#include <atomic>
#include <functional>
#include "Config.hpp"
#include "JobSystem.hpp"
#include "WorldLODCache.hpp"

namespace fl {

class DistantGeneration {
 public:
  using ReadyCallback = std::function<void(int cx, int cz, bool provisional)>;
  DistantGeneration(JobSystem& jobs, WorldLODCache& cache, QualityState& q) : mJobs(jobs), mCache(cache), mQuality(q) {}
  void configure(const DistantGenConfig& cfg) { mCfg = cfg; }
  void setReadyCallback(ReadyCallback cb) { mReady = std::move(cb); }
  bool active() const { return mCfg.enabled && mQuality.distantGenAllowed.load(); }
  // Enqueue (nearest first) every column in (vanillaRadius, vanillaRadius*maxMultiplier] that isn't cached.
  int update(int camCx, int camCz, int vanillaRadius, int maxEnqueue = 24);
  static LODColumn generate(int cx, int cz, int seed);
  static float terrainHeight(float wx, float wz, int seed);   // block Y of the surface
  size_t inFlight() const { return mInFlight.load(); }
  double maxRadius(int vanillaRadius) const { return std::min<double>(mCfg.maxMultiplier, 2.0) * vanillaRadius; }
 private:
  JobSystem& mJobs; WorldLODCache& mCache; QualityState& mQuality; DistantGenConfig mCfg; ReadyCallback mReady;
  std::atomic<size_t> mInFlight{0};
};

}  // namespace fl
