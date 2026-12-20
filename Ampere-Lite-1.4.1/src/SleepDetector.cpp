// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "SleepDetector.hpp"

namespace fl {

bool SleepDetector::update(const Vec3& pos, const Vec3& fwd, bool entityMoved) {
  if (!mCfg.enabled) return false;
  if (!mHave) { mPos = pos; mFwd = fwd; mHave = true; mStill = 0; return false; }
  mLastTrans = (pos - mPos).length();
  mLastRot = std::acos(std::clamp(mFwd.dot(fwd), -1.f, 1.f));
  bool moved = mLastTrans > mCfg.translationThresholdBlocks || mLastRot > mCfg.rotationThresholdRad || entityMoved;
  if (moved) { mStill = 0; mPos = pos; mFwd = fwd; }       // re-anchor only when we actually moved (no drift accumulation)
  else ++mStill;
  return sleeping();
}

}  // namespace fl
