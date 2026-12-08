#pragma once
// Frame generation core. Hooks eglSwapBuffers; for every real frame it (when conditions allow) captures the finished image,
// estimates the global camera motion from tiny thumbnails, and after the real frame has been presented it presents one extra
// frame: the same image moved a fraction of the way along the measured motion, timestamped for the middle of the frame interval.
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
  static constexpr int kPbo = 4;
  struct Res {
    GLuint prog = 0, vao = 0, texCur = 0, texMid = 0, texThumb = 0, texMask = 0, fboCur = 0, fboMid = 0, fboThumb = 0;
    GLuint pbo[kPbo] = {};
    GLsync fence[kPbo] = {};              // signalled when the read-back queued in that slot has finished on the GPU
    uint64_t slotFrame[kPbo] = {};        // frame id of the thumbnail queued in that slot (0 = empty / consumed)
    GLint uTex = -1, uMask = -1, uShift = -1, uUseMask = -1, uSize = -1, uSharp = -1;
    int w = 0, h = 0, mw = 0, mh = 0, pboIdx = 0;
    EGLContext ctx = nullptr;
  };
  struct Readback { bool pushed = false; uint64_t frameId = 0; };

  bool ensureResources(int w, int h);
  void destroyResources();
  bool compileProgram();
  bool makeTexture(GLuint& t, GLenum fmt, int w, int h, GLenum wrap = GL_CLAMP_TO_EDGE);
  bool makeFbo(GLuint& f, GLuint tex);
  Readback capture(int w, int h, bool fenced);
  void drawExtra(int w, int h, float sx, float sy, bool useMask, bool sharp);
  void dropCapture();
  void checkErrors(const char* where);
  bool setPresentTime(EGLDisplay d, EGLSurface s, EGLnsecsANDROID t);
  void logStats(int64_t now, const FrameStabilizerConfig& cfg);

  using QuerySurfaceFn = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint, EGLint*);
  using PresentTimeFn = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLnsecsANDROID);
  using GetCtxFn = EGLContext (*)();
  using GetErrorFn = EGLint (*)();
  SwapFn mOrig = nullptr; QuerySurfaceFn mQuerySurface = nullptr; PresentTimeFn mPresentTime = nullptr; GetCtxFn mGetCtx = nullptr; GetErrorFn mGetError = nullptr;
  bool mInstalled = false;
  std::atomic<bool> mActive{true};
  std::mutex mCfgMutex; FrameStabilizerConfig mCfg;

  // ---- render-thread state
  Res mRes; MotionEstimator mEst; MotionGate mGate; RefreshRate mRefresh;
  EGLSurface mMainSurface = nullptr;
  int64_t mLastSwapNs = 0, mBackoffUntilNs = 0, mLastStatNs = 0;
  double mIntervalNs = 0, mBaseIntervalNs = 0;
  uint64_t mFrame = 0, mLastConsumedFrame = 0, mPrevConsumedFrame = 0, mReuseFrame = 0;
  int mGenOnFrames = 0, mGenInWindow = 0, mGlErrors = 0, mPresentTimeFails = 0, mSwapFails = 0;
  bool mGenOn = false, mDead = false, mHaveDs = false, mReuseOk = false;
  float mDsx = 0, mDsy = 0, mReuseVx = 0, mReuseVy = 0;
  // ---- diagnostics (shown with "Statistics in log")
  double mSwapMsEma = 0, mDrawMsEma = 1.0, mOverheadMsEma = 0, mMotionMagEma = 0, mAgeEma = 0;
  uint64_t mWinFrames = 0, mWinGen = 0, mGenTotal = 0, mAttempts = 0;
  uint64_t mSkipSlowSwap = 0, mSkipLate = 0, mSkipMotion = 0, mSkipStale = 0, mSkipNoData = 0, mMapFails = 0, mPushes = 0, mReused = 0, mSwapFailTotal = 0;
};

}  // namespace fstab
