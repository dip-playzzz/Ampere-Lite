// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "AdaptiveQualityManager.hpp"
#include <vector>

namespace fl {

double AdaptiveQualityManager::averageMs() const {
  if (mWin.empty()) return 0; double s = 0; for (double v : mWin) s += v; return s / double(mWin.size());
}
double AdaptiveQualityManager::p95Ms() const {
  if (mWin.empty()) return 0; std::vector<double> v(mWin.begin(), mWin.end()); std::sort(v.begin(), v.end());
  return v[size_t(double(v.size() - 1) * 0.95)];
}

void AdaptiveQualityManager::pushFrame(double ms) {
  if (!mCfg.enabled) return;
  if (ms > 250.0) return;                                   // ignore loading hitches / app pauses
  mWin.push_back(ms); while (int(mWin.size()) > std::max(10, mCfg.windowFrames)) mWin.pop_front();
  if (int(mWin.size()) < std::max(10, mCfg.windowFrames) / 2) return;
  if (mCooldown > 0) { --mCooldown; return; }
  const double avg = averageMs(), p95 = p95Ms(), target = double(mCfg.targetFrameMs);
  if (avg > target * 1.06 || p95 > target * 1.6) {          // over budget: degrade quickly (proportional to the miss)
    float step = float(std::clamp((avg / target - 1.0) * 0.5, 0.03, 0.2));
    mLevel = std::max(0.f, mLevel - step); mCooldown = 20; mGoodStreak = 0; apply();
  } else if (avg < target * 0.82 && p95 < target * 1.1) {   // comfortably under: recover slowly (avoids oscillation)
    if (++mGoodStreak >= 45) { mLevel = std::min(1.f, mLevel + 0.04f); mGoodStreak = 0; mCooldown = 30; apply(); }
  } else mGoodStreak = 0;
}

void AdaptiveQualityManager::apply() {
  // Order of sacrifice: resolution and LOD distance first, entities and speculative distance later.
  auto lerp = [&](float mn, float lv) { return mn + (1.f - mn) * lv; };
  // mSelfCap (the mod's own work budget) only shrinks the mod's LOD / entity / cache work; it never lowers the game's render resolution.
  float lv = mLevel; const float cap = mCap * mSelfCap;
  mQ.lodDistanceScale = std::max(0.1f, lerp(mCfg.minLodScale, lv) * cap);
  mQ.entityDistanceScale = std::max(0.1f, lerp(mCfg.minEntityScale, std::sqrt(lv)) * std::sqrt(cap));
  mQ.resolutionScale = mCfg.dynamicResolution ? std::clamp(lerp(mCfg.minResolutionScale, lv * lv) * std::sqrt(mCap), mCfg.minResolutionScale * 0.8f, 1.f) : 1.f;
  mQ.speculativeDistanceScale = std::max(0.25f, lerp(0.5f, lv) * cap);
}

}  // namespace fl
