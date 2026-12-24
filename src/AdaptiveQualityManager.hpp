// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Watches frame time in a sliding window and steers LOD distance, entity distance, dynamic resolution and
// speculative-cache distance. External limiters (thermal, battery, memory) apply a multiplicative cap.
#include <deque>
#include "Common.hpp"
#include "Config.hpp"

namespace fl {

class AdaptiveQualityManager {
 public:
  explicit AdaptiveQualityManager(QualityState& q) : mQ(q) {}
  void configure(const AdaptiveConfig& c) { mCfg = c; if (!c.enabled) { mLevel = 1.f; apply(); } }
  void pushFrame(double frameMs);
  // cap in (0,1]: applied on top of the adaptive level (thermal/battery/memory limiters).
  void setExternalCap(float cap) { mCap = std::clamp(cap, 0.1f, 1.f); apply(); }
  // cap in (0,1] from the mod's own work-budget governor; multiplies with the external cap
  void setSelfCap(float cap) { mSelfCap = std::clamp(cap, 0.1f, 1.f); apply(); }
  float level() const { return mLevel; }
  double averageMs() const;
  double p95Ms() const;
 private:
  void apply();
  QualityState& mQ; AdaptiveConfig mCfg; std::deque<double> mWin; float mLevel = 1.f, mCap = 1.f, mSelfCap = 1.f; int mCooldown = 0, mGoodStreak = 0;
};

}  // namespace fl
