// SPDX-License-Identifier: GPL-3.0-only
// Minimal JNI declarations for the HOST TESTS only (the Android build uses the NDK's own <jni.h>). Written for this project.
// Every call is a harmless no-op: the host has no JVM, so code under test sees "no JNI available".
#pragma once
#include <cstdint>

typedef int32_t jint; typedef int64_t jlong; typedef uint8_t jboolean; typedef int8_t jbyte; typedef uint16_t jchar;
typedef int16_t jshort; typedef float jfloat; typedef double jdouble; typedef jint jsize;
class _jobject {};
typedef _jobject* jobject; typedef jobject jclass; typedef jobject jstring; typedef jobject jthrowable; typedef jobject jarray; typedef jobject jobjectArray;
struct _jmethodID; typedef _jmethodID* jmethodID;
struct _jfieldID; typedef _jfieldID* jfieldID;
union jvalue { jboolean z; jint i; jlong j; jfloat f; jdouble d; jobject l; };

#define JNI_FALSE 0
#define JNI_TRUE 1
#define JNI_OK 0
#define JNI_ERR (-1)
#define JNI_EDETACHED (-2)
#define JNI_VERSION_1_6 0x00010006

struct JNIEnv_ {
  jclass FindClass(const char*) { return nullptr; }
  jclass GetObjectClass(jobject) { return nullptr; }
  jmethodID GetMethodID(jclass, const char*, const char*) { return nullptr; }
  jmethodID GetStaticMethodID(jclass, const char*, const char*) { return nullptr; }
  jfieldID GetFieldID(jclass, const char*, const char*) { return nullptr; }
  jint GetIntField(jobject, jfieldID) { return 0; }
  jstring NewStringUTF(const char*) { return nullptr; }
  jobject NewObject(jclass, jmethodID, ...) { return nullptr; }
  jint CallIntMethod(jobject, jmethodID, ...) { return 0; }
  jboolean CallBooleanMethod(jobject, jmethodID, ...) { return JNI_FALSE; }
  void CallVoidMethod(jobject, jmethodID, ...) {}
  jobject CallObjectMethod(jobject, jmethodID, ...) { return nullptr; }
  jobject CallStaticObjectMethod(jclass, jmethodID, ...) { return nullptr; }
  void DeleteLocalRef(jobject) {}
  jboolean ExceptionCheck() { return JNI_FALSE; }
  jthrowable ExceptionOccurred() { return nullptr; }
  void ExceptionClear() {}
};
typedef JNIEnv_ JNIEnv;

struct JavaVM_ {
  jint GetEnv(void** env, jint) { if (env) *env = nullptr; return JNI_EDETACHED; }
  jint AttachCurrentThread(JNIEnv** env, void*) { if (env) *env = nullptr; return JNI_ERR; }
  jint DetachCurrentThread() { return JNI_OK; }
};
typedef JavaVM_ JavaVM;
