// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Keeps the mod's own cost bounded. The renderer measures how many CPU milliseconds it spends per frame in its scene-end pass; if that
// stays above the budget the governor lowers a quality cap (which shrinks LOD distance and entity work through AdaptiveQualityManager),
// and raises it again slowly once the work is comfortably below budget. Pure logic: unit-tested on the host.
#include <algorithm>

namespace fl {

class WorkGovernor {
 public:
  static constexpr int kOverFrames = 90;     // ~1.5 s at 60 fps above 110% of the budget before stepping down
  static constexpr int kUnderFrames = 300;   // ~5 s below 60% of the budget before stepping up
  static constexpr float kMinCap = 0.3f;
  // emaMs: smoothed mod CPU time per active frame. budgetMs <= 0 disables the governor (cap returns to 1).
  float update(double emaMs, double budgetMs) {
    if (budgetMs <= 0.0) { reset(); return mCap; }
    if (emaMs > budgetMs * 1.1) { mUnder = 0; if (++mOver >= kOverFrames) { mCap = std::max(kMinCap, mCap - 0.1f); mOver = 0; } }
    else if (emaMs < budgetMs * 0.6) { mOver = 0; if (++mUnder >= kUnderFrames) { mCap = std::min(1.f, mCap + 0.05f); mUnder = 0; } }
    else { mOver = 0; mUnder = 0; }
    return mCap;
  }
  float cap() const { return mCap; }
  void reset() { mCap = 1.f; mOver = mUnder = 0; }
 private:
  float mCap = 1.f; int mOver = 0, mUnder = 0;
};

}  // namespace fl
