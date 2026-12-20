// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Thermal & battery awareness through JNI (PowerManager.isPowerSaveMode, getCurrentThermalStatus (API 29+),
// BatteryManager capacity). Acts at THERMAL_STATUS_LIGHT, i.e. before the OS throttles and stutters.
#include <atomic>
#include <functional>
#include <jni.h>
#include <thread>
#include "Common.hpp"
#include "Config.hpp"

namespace fl {

struct PowerState { bool powerSave = false; int thermalStatus = 0; int batteryPercent = 100; bool charging = false; bool valid = false; };
struct PowerDecision { float qualityCap = 1.f; bool allowDistantGen = true; bool pauseBackgroundJobs = false; int lodLevelLimit = 3; };

class ThermalBatteryMonitor {
 public:
  using Provider = std::function<PowerState()>;
  explicit ThermalBatteryMonitor(QualityState& q) : mQ(q) {}
  ~ThermalBatteryMonitor() { stop(); }
  void configure(const PowerConfig& c) { mCfg = c; }
  // Starts the polling thread (every 2 s). A null JavaVM + provider is allowed for tests.
  void start(JavaVM* vm, Provider provider = nullptr);
  void stop();
  PowerState state() const { return mState; }
  PowerDecision decision() const { return mDecision; }
  static PowerDecision evaluate(const PowerState& s, const PowerConfig& c);
  static PowerState queryJni(JavaVM* vm);
  void pollOnce();    // synchronous (used by tests and by start())
  std::function<void(const PowerDecision&)> onChange;

 private:
  QualityState& mQ; PowerConfig mCfg; JavaVM* mVm = nullptr; Provider mProvider;
  std::atomic<bool> mRun{false}; std::thread mThread; PowerState mState; PowerDecision mDecision;
};

}  // namespace fl
