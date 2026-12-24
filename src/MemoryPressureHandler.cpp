// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "MemoryPressureHandler.hpp"
#include "AndroidJni.hpp"
#include <chrono>

namespace fl {

void MemoryPressureHandler::configure(const MemoryPressureConfig& c, int baseMB) {
  mCfg = c; mBaseMB = baseMB;
  if (!c.enabled && mPressured) apply(false);          // user turned the feature off: restore everything
}

void MemoryPressureHandler::apply(bool pressured) {
  if (mPressured.exchange(pressured) == pressured) return;
  if (pressured) { mQ.vramPoolMB = std::max(64, mBaseMB / 2); mQ.aggressiveEviction = 1; mQ.distantGenAllowed = false; }
  else { mQ.vramPoolMB = mBaseMB; mQ.aggressiveEviction = 0; mQ.distantGenAllowed = true; }
  FL_LOGI("memory pressure {}: VRAM pool {} MB", pressured ? "ON" : "OFF", mQ.vramPoolMB.load());
  if (onChange) onChange(pressured);
}

void MemoryPressureHandler::onTrimMemory(int level) {
  mLevel = level;
  if (!mCfg.enabled) return;
  // Levels >= 20 (UI hidden, background...) describe app visibility, not pressure on a foreground game; only
  // the RUNNING_* levels (5..15) and BACKGROUND+ (>=40) trigger.
  bool trigger = (level >= TRIM_RUNNING_LOW && level < TRIM_UI_HIDDEN) || level >= 40;
  if (trigger) { mCalmTicks = 0; apply(true); }
}

int MemoryPressureHandler::queryTrimLevel(JavaVM* vm) {
  jni::ScopedEnv se(vm); JNIEnv* e = se.env(); if (!e) return 0;
  jobject app = jni::currentApplication(e); if (!app) return 0;
  int level = 0;
  jclass ri = e->FindClass("android/app/ActivityManager$RunningAppProcessInfo");
  if (!jni::clearException(e) && ri) {
    jmethodID ctor = e->GetMethodID(ri, "<init>", "()V"); jobject info = ctor ? e->NewObject(ri, ctor) : nullptr;
    jfieldID f = e->GetFieldID(ri, "lastTrimLevel", "I");
    if (jni::clearException(e)) f = nullptr;
    if (info && f) {
      if (jobject am = jni::systemService(e, app, "activity")) {
        jclass ac = e->GetObjectClass(am);
        jmethodID m = e->GetMethodID(ac, "getMyMemoryState", "(Landroid/app/ActivityManager$RunningAppProcessInfo;)V");
        if (!jni::clearException(e) && m) { e->CallVoidMethod(am, m, info); if (!jni::clearException(e)) level = e->GetIntField(info, f); }
        e->DeleteLocalRef(ac); e->DeleteLocalRef(am);
      }
    }
    if (info) e->DeleteLocalRef(info); e->DeleteLocalRef(ri);
  }
  e->DeleteLocalRef(app); return level;
}

void MemoryPressureHandler::start(JavaVM* vm, LevelProvider p) {
  stop(); mVm = vm; mProvider = std::move(p); mRun = true;
  mThread = std::thread([this] {
    while (mRun) {
      if (mCfg.enabled) {
        int lv = mProvider ? mProvider() : queryTrimLevel(mVm);
        if (lv != mLevel.load()) { onTrimMemory(lv); mStable = 0; } else ++mStable;
        // lastTrimLevel is sticky (Android only rewrites it on the next callback), so "calm" means either a
        // low level or an unchanged level for ~60 s.
        bool calm = lv < TRIM_RUNNING_LOW || mStable > 60;
        if (mPressured && calm && ++mCalmTicks > 15) apply(false);
        else if (!calm) mCalmTicks = 0;
      }
      for (int i = 0; i < 10 && mRun; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  });
}
void MemoryPressureHandler::stop() { mRun = false; if (mThread.joinable()) mThread.join(); }

}  // namespace fl
