// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// OPTIONAL (config.memoryPressure.enabled, default on). Reacts to Android's trim-memory levels:
// at TRIM_MEMORY_RUNNING_LOW (10) or above it halves the VRAM pool (512 -> 256 MB), evicts more
// aggressively and turns Distant Generation off. The level is obtained from
// ActivityManager.getMyMemoryState().lastTrimLevel (the value Android updates whenever it dispatches
// onTrimMemory), and onTrimMemory(int) can also be driven directly by a Java bridge.
#include <atomic>
#include <functional>
#include <jni.h>
#include <thread>
#include "Common.hpp"
#include "Config.hpp"

namespace fl {

class MemoryPressureHandler {
 public:
  static constexpr int TRIM_RUNNING_MODERATE = 5, TRIM_RUNNING_LOW = 10, TRIM_RUNNING_CRITICAL = 15, TRIM_UI_HIDDEN = 20;
  using LevelProvider = std::function<int()>;
  explicit MemoryPressureHandler(QualityState& q) : mQ(q) {}
  ~MemoryPressureHandler() { stop(); }
  void configure(const MemoryPressureConfig& c, int baseVramMB);
  void start(JavaVM* vm, LevelProvider provider = nullptr);
  void stop();
  void onTrimMemory(int level);          // callable from any thread
  bool active() const { return mPressured; }
  int lastLevel() const { return mLevel; }
  static int queryTrimLevel(JavaVM* vm);
  std::function<void(bool pressured)> onChange;
 private:
  void apply(bool pressured);
  QualityState& mQ; MemoryPressureConfig mCfg; int mBaseMB = 512; std::atomic<bool> mPressured{false}, mRun{false};
  std::atomic<int> mLevel{0}; JavaVM* mVm = nullptr; LevelProvider mProvider; std::thread mThread; std::atomic<int> mCalmTicks{0}; int mStable = 0;
};

}  // namespace fl
