// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Sleep detection: when the camera (and every visible entity) is still for N frames, culling is skipped
// entirely and last frame's visible list is reused.
#include "Common.hpp"
#include "Config.hpp"

namespace fl {

class SleepDetector {
 public:
  void configure(const SleepConfig& c) { mCfg = c; if (!c.enabled) reset(); }
  // forward: unit view direction. Returns true if the frame may reuse the previous culling result.
  bool update(const Vec3& pos, const Vec3& forward, bool anyEntityMoved);
  void reset() { mStill = 0; mHave = false; }
  bool sleeping() const { return mCfg.enabled && mStill >= mCfg.framesToSleep; }
  int stillFrames() const { return mStill; }
  float lastRotation() const { return mLastRot; }
  float lastTranslation() const { return mLastTrans; }
 private:
  SleepConfig mCfg; Vec3 mPos, mFwd; bool mHave = false; int mStill = 0; float mLastRot = 0, mLastTrans = 0;
};

}  // namespace fl
