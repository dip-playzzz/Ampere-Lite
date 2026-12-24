// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "ThermalBatteryMonitor.hpp"
#include "AndroidJni.hpp"
#include <chrono>

namespace fl {

PowerDecision ThermalBatteryMonitor::evaluate(const PowerState& s, const PowerConfig& c) {
  PowerDecision d; if (!s.valid) return d;
  if (c.thermalAware) {
    // 0 NONE, 1 LIGHT, 2 MODERATE, 3 SEVERE, 4 CRITICAL, 5 EMERGENCY, 6 SHUTDOWN
    static const float caps[] = {1.f, 0.85f, 0.6f, 0.4f, 0.25f, 0.2f, 0.2f};
    static const float strictCaps[] = {1.f, 0.7f, 0.5f, 0.33f, 0.22f, 0.2f, 0.2f};   // Mali-class SoCs: back off one step earlier
    const float* table = c.strictThermal ? strictCaps : caps;
    const int level = s.thermalStatus < 0 ? 0 : (s.thermalStatus > 6 ? 6 : s.thermalStatus);
    d.qualityCap = std::min(d.qualityCap, table[level]);
    if (s.thermalStatus >= 1) d.allowDistantGen = false;               // stop generating before the SoC starts throttling
    const int pauseAt = c.strictThermal ? 2 : 3;
    if (s.thermalStatus >= pauseAt) { d.pauseBackgroundJobs = true; d.lodLevelLimit = 1; }
    else if (s.thermalStatus == pauseAt - 1) d.lodLevelLimit = 2;
  }
  if (c.respectPowerSave && s.powerSave) { d.qualityCap = std::min(d.qualityCap, 0.6f); d.allowDistantGen = false; }
  if (c.batteryAware && !s.charging && s.batteryPercent >= 0 && s.batteryPercent <= c.lowBatteryPercent) {
    d.qualityCap = std::min(d.qualityCap, s.batteryPercent <= c.lowBatteryPercent / 2 ? 0.45f : 0.7f); d.allowDistantGen = false;
  }
  return d;
}

PowerState ThermalBatteryMonitor::queryJni(JavaVM* vm) {
  PowerState st; jni::ScopedEnv se(vm); JNIEnv* e = se.env(); if (!e) return st;
  jobject app = jni::currentApplication(e); if (!app) return st;
  if (jobject pm = jni::systemService(e, app, "power")) {
    jclass c = e->GetObjectClass(pm);
    if (jmethodID m = e->GetMethodID(c, "isPowerSaveMode", "()Z"); !jni::clearException(e) && m) { st.powerSave = e->CallBooleanMethod(pm, m) == JNI_TRUE; jni::clearException(e); }
    if (jmethodID m = e->GetMethodID(c, "getCurrentThermalStatus", "()I"); !jni::clearException(e) && m) { st.thermalStatus = e->CallIntMethod(pm, m); jni::clearException(e); }  // API 29+
    e->DeleteLocalRef(c); e->DeleteLocalRef(pm); st.valid = true;
  }
  if (jobject bm = jni::systemService(e, app, "batterymanager")) {
    jclass c = e->GetObjectClass(bm);
    if (jmethodID m = e->GetMethodID(c, "getIntProperty", "(I)I"); !jni::clearException(e) && m) { st.batteryPercent = e->CallIntMethod(bm, m, 4 /*BATTERY_PROPERTY_CAPACITY*/); jni::clearException(e); }
    if (jmethodID m = e->GetMethodID(c, "isCharging", "()Z"); !jni::clearException(e) && m) { st.charging = e->CallBooleanMethod(bm, m) == JNI_TRUE; jni::clearException(e); }
    e->DeleteLocalRef(c); e->DeleteLocalRef(bm); st.valid = true;
  }
  e->DeleteLocalRef(app); return st;
}

void ThermalBatteryMonitor::pollOnce() {
  PowerState s = mProvider ? mProvider() : queryJni(mVm);
  PowerDecision d = evaluate(s, mCfg);
  bool changed = d.qualityCap != mDecision.qualityCap || d.allowDistantGen != mDecision.allowDistantGen || d.pauseBackgroundJobs != mDecision.pauseBackgroundJobs || d.lodLevelLimit != mDecision.lodLevelLimit;
  mState = s; mDecision = d;
  if (changed && onChange) onChange(d);
}

void ThermalBatteryMonitor::start(JavaVM* vm, Provider p) {
  stop(); mVm = vm; mProvider = std::move(p); mRun = true;
  mThread = std::thread([this] {
    while (mRun) {
      pollOnce();
      for (int i = 0; i < 20 && mRun; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  });
}
void ThermalBatteryMonitor::stop() { mRun = false; if (mThread.joinable()) mThread.join(); }

}  // namespace fl
