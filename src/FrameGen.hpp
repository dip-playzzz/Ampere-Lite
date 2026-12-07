#pragma once
// Frame generation core. Hooks eglSwapBuffers; for every real frame it (when conditions allow) captures the finished image,
// estimates the global camera motion from tiny thumbnails, and after the real frame has been presented it presents one extra
// frame: the same image warped by a fraction of the estimated motion, timestamped for the middle of the frame interval.
// It extrapolates (never holds a real frame back), so it adds no input latency.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include "Config.hpp"
#include "Gl.hpp"
#include "Motion.hpp"
#include "RefreshRate.hpp"

namespace fstab {

class FrameGen {
 public:
  static FrameGen& instance();
  bool install();                                   // hooks eglSwapBuffers (idempotent)
  void shutdown() { mRefresh.stop(); }
  void setActive(bool on) { mActive.store(on, std::memory_order_relaxed); }
  void setConfig(const FrameStabilizerConfig& c);
  EGLBoolean onSwap(EGLDisplay dpy, EGLSurface surf);   // called from the detour on the render thread

  using SwapFn = EGLBoolean (*)(EGLDisplay, EGLSurface);
 private:
  static constexpr int kPbo = 3;
  struct Res {
    GLuint prog = 0, vao = 0, texCur = 0, texMid = 0, texThumb = 0, texMask = 0, fboCur = 0, fboMid = 0, fboThumb = 0;
    GLuint pbo[kPbo] = {0, 0, 0};
    GLint uTex = -1, uMask = -1, uShift = -1, uUseMask = -1;
    int w = 0, h = 0, mw = 0, mh = 0, pboIdx = 0, pboWrites = 0;
    EGLContext ctx = nullptr;
  };
  bool ensureResources(int w, int h);
  void destroyResources();
  bool compileProgram();
  bool makeTexture(GLuint& t, GLenum fmt, int w, int h);
  bool makeFbo(GLuint& f, GLuint tex);
  void capture(int w, int h);
  void drawExtra(int w, int h, float sx, float sy, bool useMask);
  void dropCapture();
  void checkErrors(const char* where);
  void setPresentTime(EGLDisplay d, EGLSurface s, EGLnsecsANDROID t) { if (mPresentTime) mPresentTime(d, s, t); }

  using QuerySurfaceFn = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint, EGLint*);
  using PresentTimeFn = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLnsecsANDROID);
  using GetCtxFn = EGLContext (*)();
  SwapFn mOrig = nullptr; QuerySurfaceFn mQuerySurface = nullptr; PresentTimeFn mPresentTime = nullptr; GetCtxFn mGetCtx = nullptr;
  bool mInstalled = false;
  std::atomic<bool> mActive{true};
  std::mutex mCfgMutex; FrameStabilizerConfig mCfg;

  // render-thread state
  Res mRes; MotionEstimator mEst; RefreshRate mRefresh;
  EGLSurface mMainSurface = nullptr;
  int64_t mLastSwapNs = 0, mBackoffUntilNs = 0, mLastStatNs = 0;
  double mIntervalNs = 0, mBaseIntervalNs = 0, mOverheadMsEma = 0, mMotionMagEma = 0;
  uint64_t mFrame = 0, mWinFrames = 0, mWinGen = 0, mGenTotal = 0;
  int mGenOnFrames = 0, mGenInWindow = 0, mGlErrors = 0;
  bool mGenOn = false, mDead = false;
  bool mHaveDs = false; float mDsx = 0, mDsy = 0;
};

}  // namespace fstab
