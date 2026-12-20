// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Tiny JNI helpers shared by the power and memory monitors (no Java classes of our own are required:
// everything goes through public framework APIs found by reflection-free JNI lookups).
#include <jni.h>
#include <string>

namespace fl::jni {

// The NDK's jni.h takes JNIEnv** here, other jni.h variants take void**: accept whichever the toolchain declares.
template <class VM>
inline jint attachThread(VM* vm, JNIEnv** env) {
  if constexpr (requires { vm->AttachCurrentThread(env, nullptr); }) return vm->AttachCurrentThread(env, nullptr);
  else return vm->AttachCurrentThread(reinterpret_cast<void**>(env), nullptr);
}

class ScopedEnv {
 public:
  explicit ScopedEnv(JavaVM* vm) : mVm(vm) {
    if (!vm) return;
    jint r = vm->GetEnv(reinterpret_cast<void**>(&mEnv), JNI_VERSION_1_6);
    if (r == JNI_EDETACHED) { if (attachThread(vm, &mEnv) == JNI_OK) mAttached = true; else mEnv = nullptr; }
  }
  ~ScopedEnv() { if (mAttached && mVm) mVm->DetachCurrentThread(); }
  ScopedEnv(const ScopedEnv&) = delete; ScopedEnv& operator=(const ScopedEnv&) = delete;
  JNIEnv* env() const { return mEnv; }
  explicit operator bool() const { return mEnv != nullptr; }
 private:
  JavaVM* mVm; JNIEnv* mEnv = nullptr; bool mAttached = false;
};

inline bool clearException(JNIEnv* e) { if (e->ExceptionCheck()) { e->ExceptionClear(); return true; } return false; }

// android.app.ActivityThread.currentApplication() -> Context (local ref, caller deletes)
inline jobject currentApplication(JNIEnv* e) {
  jclass at = e->FindClass("android/app/ActivityThread"); if (clearException(e) || !at) return nullptr;
  jmethodID m = e->GetStaticMethodID(at, "currentApplication", "()Landroid/app/Application;");
  if (clearException(e) || !m) { e->DeleteLocalRef(at); return nullptr; }
  jobject app = e->CallStaticObjectMethod(at, m); clearException(e); e->DeleteLocalRef(at); return app;
}

inline jobject systemService(JNIEnv* e, jobject ctx, const char* name) {
  jclass cc = e->GetObjectClass(ctx);
  jmethodID m = e->GetMethodID(cc, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
  e->DeleteLocalRef(cc); if (clearException(e) || !m) return nullptr;
  jstring s = e->NewStringUTF(name); jobject o = e->CallObjectMethod(ctx, m, s); clearException(e); e->DeleteLocalRef(s); return o;
}

}  // namespace fl::jni
