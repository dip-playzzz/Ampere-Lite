#include "FrameGen.hpp"
#include <dlfcn.h>
#include <time.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <vector>
#include <pl/memory/Hook.hpp>

namespace fstab {

namespace {
int64_t nowNs() { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec; }
constexpr EGLnsecsANDROID kAutoTime = INT64_MIN;     // "no desired presentation time": show as soon as possible
EGLBoolean hkSwap(EGLDisplay d, EGLSurface s) { return FrameGen::instance().onSwap(d, s); }

const char* kVert = R"(#version 300 es
out vec2 vUv;
void main() {
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
  vUv = p;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
})";
const char* kFrag = R"(#version 300 es
precision highp float;
precision highp sampler2D;
in vec2 vUv;
out vec4 oColor;
uniform sampler2D uTex;
uniform sampler2D uMask;
uniform vec2 uShift;
uniform float uUseMask;
void main() {
  float m = uUseMask > 0.5 ? texture(uMask, vUv).r : 0.0;      // 1 = static overlay (HUD): do not move
  vec2 uv = vUv - uShift * (1.0 - m);
  oColor = vec4(texture(uTex, uv).rgb, 1.0);
})";
}  // namespace

FrameGen& FrameGen::instance() { static FrameGen g; return g; }

void FrameGen::setConfig(const FrameStabilizerConfig& c) { std::lock_guard<std::mutex> l(mCfgMutex); mCfg = c; }

bool FrameGen::install() {
  if (mInstalled) return true;
  void* target = dlsym(RTLD_DEFAULT, "eglSwapBuffers");
  if (!target) { FSTAB_LOGE("eglSwapBuffers not found, frame generation unavailable"); return false; }
  mQuerySurface = reinterpret_cast<QuerySurfaceFn>(dlsym(RTLD_DEFAULT, "eglQuerySurface"));
  mGetCtx = reinterpret_cast<GetCtxFn>(dlsym(RTLD_DEFAULT, "eglGetCurrentContext"));
  using GetProcFn = void* (*)(const char*);
  if (auto gp = reinterpret_cast<GetProcFn>(dlsym(RTLD_DEFAULT, "eglGetProcAddress")))
    mPresentTime = reinterpret_cast<PresentTimeFn>(gp("eglPresentationTimeANDROID"));
  int r = pl::memory::hook(target, reinterpret_cast<void*>(&hkSwap), reinterpret_cast<void**>(&mOrig));
  if (r != 0 || !mOrig) { FSTAB_LOGE("hooking eglSwapBuffers failed ({})", r); return false; }
  mInstalled = true;
  mRefresh.start();                                  // measures the real display refresh rate from vsync callbacks
  FSTAB_LOGI("eglSwapBuffers hooked; eglQuerySurface={} eglGetCurrentContext={} eglPresentationTimeANDROID={}",
          mQuerySurface != nullptr, mGetCtx != nullptr, mPresentTime != nullptr);
  if (!mPresentTime) FSTAB_LOGW("eglPresentationTimeANDROID is missing: extra frames cannot be timed, generation stays off");
  return true;
}

// ---------------------------------------------------------------- GL resources
bool FrameGen::compileProgram() {
  auto& g = gl::api(); auto& r = mRes;
  auto stage = [&](GLenum type, const char* src) -> GLuint {
    GLuint s = g.glCreateShader(type); g.glShaderSource(s, 1, &src, nullptr); g.glCompileShader(s);
    GLint ok = 0; g.glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[512] = {}; g.glGetShaderInfoLog(s, sizeof(log), nullptr, log); FSTAB_LOGE("shader compile failed: {}", log); g.glDeleteShader(s); return 0; }
    return s;
  };
  GLuint v = stage(GL_VERTEX_SHADER, kVert), f = stage(GL_FRAGMENT_SHADER, kFrag);
  if (!v || !f) { if (v) g.glDeleteShader(v); if (f) g.glDeleteShader(f); return false; }
  r.prog = g.glCreateProgram(); g.glAttachShader(r.prog, v); g.glAttachShader(r.prog, f); g.glLinkProgram(r.prog);
  g.glDeleteShader(v); g.glDeleteShader(f);
  GLint ok = 0; g.glGetProgramiv(r.prog, GL_LINK_STATUS, &ok);
  if (!ok) { char log[512] = {}; g.glGetProgramInfoLog(r.prog, sizeof(log), nullptr, log); FSTAB_LOGE("program link failed: {}", log); g.glDeleteProgram(r.prog); r.prog = 0; return false; }
  r.uTex = g.glGetUniformLocation(r.prog, "uTex"); r.uMask = g.glGetUniformLocation(r.prog, "uMask");
  r.uShift = g.glGetUniformLocation(r.prog, "uShift"); r.uUseMask = g.glGetUniformLocation(r.prog, "uUseMask");
  return true;
}

bool FrameGen::makeTexture(GLuint& t, GLenum fmt, int w, int h) {
  auto& g = gl::api();
  g.glGenTextures(1, &t); g.glActiveTexture(GL_TEXTURE0); g.glBindSampler(0, 0); g.glBindTexture(GL_TEXTURE_2D, t);
  g.glTexStorage2D(GL_TEXTURE_2D, 1, fmt, w, h);
  g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return g.glGetError() == GL_NO_ERROR;
}

bool FrameGen::makeFbo(GLuint& f, GLuint tex) {
  auto& g = gl::api();
  g.glGenFramebuffers(1, &f); g.glBindFramebuffer(GL_FRAMEBUFFER, f);
  g.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  return g.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void FrameGen::destroyResources() {
  auto& g = gl::api(); auto& r = mRes;
  if (r.prog) g.glDeleteProgram(r.prog);
  if (r.vao) g.glDeleteVertexArrays(1, &r.vao);
  GLuint tex[4] = {r.texCur, r.texMid, r.texThumb, r.texMask}; g.glDeleteTextures(4, tex);
  GLuint fbo[3] = {r.fboCur, r.fboMid, r.fboThumb}; g.glDeleteFramebuffers(3, fbo);
  g.glDeleteBuffers(kPbo, r.pbo);
  r = Res{};
  mEst.reset(); mHaveDs = false;
}

bool FrameGen::ensureResources(int w, int h) {
  auto& g = gl::api(); auto& r = mRes;
  EGLContext ctx = mGetCtx ? mGetCtx() : nullptr;
  if (r.prog && r.ctx != ctx) { FSTAB_LOGW("GL context changed: recreating resources"); r = Res{}; mEst.reset(); mHaveDs = false; }   // old names died with the old context
  if (r.prog && r.w == w && r.h == h) return true;
  if (r.prog) destroyResources();
  for (int i = 0; i < 8 && g.glGetError() != GL_NO_ERROR; ++i) {}   // drain errors left by the game, so ours are ours
  r.ctx = ctx; r.w = w; r.h = h; r.mw = std::max(w / 4, kTW); r.mh = std::max(h / 4, kTH);
  bool ok = compileProgram();
  if (ok) g.glGenVertexArrays(1, &r.vao);
  ok = ok && makeTexture(r.texCur, GL_RGBA8, w, h) && makeFbo(r.fboCur, r.texCur);
  ok = ok && makeTexture(r.texMid, GL_RGBA8, r.mw, r.mh) && makeFbo(r.fboMid, r.texMid);
  ok = ok && makeTexture(r.texThumb, GL_RGBA8, kTW, kTH) && makeFbo(r.fboThumb, r.texThumb);
  ok = ok && makeTexture(r.texMask, GL_R8, kTW, kTH);
  if (ok) {
    std::vector<uint8_t> zero(kCells, 0);
    g.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTW, kTH, GL_RED, GL_UNSIGNED_BYTE, zero.data());   // texMask is still bound on unit 0
    g.glGenBuffers(kPbo, r.pbo);
    for (int i = 0; i < kPbo; ++i) { g.glBindBuffer(GL_PIXEL_PACK_BUFFER, r.pbo[i]); g.glBufferData(GL_PIXEL_PACK_BUFFER, kCells * 4, nullptr, GL_STREAM_READ); }
    g.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    ok = g.glGetError() == GL_NO_ERROR;
  }
  if (!ok) { FSTAB_LOGE("resource creation failed ({}x{}): frame generation disabled for this session", w, h); destroyResources(); mDead = true; return false; }
  FSTAB_LOGI("resources ready: {}x{} (mid {}x{}, thumb {}x{})", w, h, r.mw, r.mh, kTW, kTH);
  return true;
}

void FrameGen::checkErrors(const char* where) {
  auto& g = gl::api(); GLenum e = g.glGetError();
  if (e == GL_NO_ERROR) return;
  FSTAB_LOGW("GL error 0x{:x} after {}", unsigned(e), where);
  if (++mGlErrors > 20) { FSTAB_LOGE("too many GL errors: frame generation disabled for this session"); mDead = true; }
}

// ---------------------------------------------------------------- per-frame work
void FrameGen::dropCapture() { mEst.reset(); mHaveDs = false; mRes.pboWrites = 0; mRes.pboIdx = 0; }

void FrameGen::capture(int w, int h) {
  auto& g = gl::api(); auto& r = mRes;
  // finished frame -> full-size copy -> 1/4 -> thumbnail (all on the GPU)
  g.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0); g.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r.fboCur);
  g.glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  g.glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fboCur); g.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r.fboMid);
  g.glBlitFramebuffer(0, 0, w, h, 0, 0, r.mw, r.mh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  g.glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fboMid); g.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r.fboThumb);
  g.glBlitFramebuffer(0, 0, r.mw, r.mh, 0, 0, kTW, kTH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  g.glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fboThumb);
  // Asynchronous read-back through a ring of pixel-pack buffers: collect the thumbnail queued kPbo-1 frames ago (no GPU stall),
  // then queue this frame's.
  if (r.pboWrites >= kPbo - 1) {
    g.glBindBuffer(GL_PIXEL_PACK_BUFFER, r.pbo[(r.pboIdx + 1) % kPbo]);
    if (void* p = g.glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, kCells * 4, GL_MAP_READ_BIT)) { mEst.push(static_cast<const uint8_t*>(p)); g.glUnmapBuffer(GL_PIXEL_PACK_BUFFER); }
  }
  g.glBindBuffer(GL_PIXEL_PACK_BUFFER, r.pbo[r.pboIdx]);
  g.glReadPixels(0, 0, kTW, kTH, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  g.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  r.pboIdx = (r.pboIdx + 1) % kPbo; ++r.pboWrites;
}

void FrameGen::drawExtra(int w, int h, float sx, float sy, bool useMask) {
  auto& g = gl::api(); auto& r = mRes;
  g.glBindFramebuffer(GL_FRAMEBUFFER, 0);            // the new back buffer
  g.glViewport(0, 0, w, h);
  g.glDisable(GL_BLEND); g.glDisable(GL_DEPTH_TEST); g.glDisable(GL_CULL_FACE); g.glDisable(GL_STENCIL_TEST);
  g.glDisable(GL_SCISSOR_TEST); g.glDisable(GL_POLYGON_OFFSET_FILL); g.glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
  g.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  g.glUseProgram(r.prog);
  g.glActiveTexture(GL_TEXTURE1); g.glBindSampler(1, 0); g.glBindTexture(GL_TEXTURE_2D, r.texMask);
  if (useMask) g.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTW, kTH, GL_RED, GL_UNSIGNED_BYTE, mEst.overlayMask().data());
  g.glActiveTexture(GL_TEXTURE0); g.glBindSampler(0, 0); g.glBindTexture(GL_TEXTURE_2D, r.texCur);
  g.glUniform1i(r.uTex, 0); g.glUniform1i(r.uMask, 1); g.glUniform2f(r.uShift, sx, sy); g.glUniform1f(r.uUseMask, useMask ? 1.f : 0.f);
  g.glBindVertexArray(r.vao);
  g.glDrawArrays(GL_TRIANGLES, 0, 3);
}

EGLBoolean FrameGen::onSwap(EGLDisplay dpy, EGLSurface surf) {
  const int64_t now = nowNs();
  if (mLastSwapNs) { double dt = double(now - mLastSwapNs); if (dt < 1.0e9) mIntervalNs = mIntervalNs > 0 ? mIntervalNs * 0.9 + dt * 0.1 : dt; }
  mLastSwapNs = now; ++mFrame; ++mWinFrames;
  FrameStabilizerConfig cfg; { std::lock_guard<std::mutex> l(mCfgMutex); cfg = mCfg; }

  if (!mActive.load(std::memory_order_relaxed) || !cfg.general.enabled || mDead) {
    if (mRes.prog) { destroyResources(); mGenOn = false; }     // context is current here, so the objects can be deleted
    return mOrig(dpy, surf);
  }
  EGLint W = 0, H = 0;
  if (mQuerySurface) { mQuerySurface(dpy, surf, EGL_WIDTH, &W); mQuerySurface(dpy, surf, EGL_HEIGHT, &H); }
  if (W < 480 || H < 480) return mOrig(dpy, surf);            // not the game's window surface
  if (surf != mMainSurface) { mMainSurface = surf; dropCapture(); mGenOn = false; FSTAB_LOGI("window surface {}x{}", W, H); }

  // ---- gating: real fps window, warm-up, back-off after a failed attempt
  const double fps = mIntervalNs > 0 ? 1.0e9 / mIntervalNs : 0.0;
  const double hz = cfg.gen.maxOutputFps > 0 ? double(cfg.gen.maxOutputFps) : (mRefresh.hz() > 20.0 ? mRefresh.hz() : 90.0);   // 0 = auto-detect
  const double limit = hz * (mGenOn ? 1.10 : 0.98);
  const bool want = mFrame > 120 && mPresentTime && now >= mBackoffUntilNs && fps >= double(cfg.gen.minBaseFps) && fps * 2.0 <= limit;
  if (!want) {
    if (mGenOn) { mGenOn = false; FSTAB_LOGI("generation paused (real fps {:.1f}, window {}..{:.0f} fps)", fps, cfg.gen.minBaseFps, hz / 2.0); }
    dropCapture();
    return mOrig(dpy, surf);
  }
  if (!mGenOn) { mGenOn = true; mBaseIntervalNs = mIntervalNs; mGenOnFrames = 0; mGenInWindow = 0; FSTAB_LOGI("generation on (real fps {:.1f} -> up to {:.1f} presented, display {:.1f} Hz)", fps, fps * 2.0, hz); }
  ++mGenOnFrames;
  if (mGenOnFrames >= 90 && mGenInWindow >= 45 && mIntervalNs > mBaseIntervalNs * 1.30) {
    mBackoffUntilNs = now + 20000000000LL; mGenOn = false; dropCapture();
    FSTAB_LOGW("real frame time rose {:.0f}% after enabling generation: backing off for 20 s", (mIntervalNs / mBaseIntervalNs - 1.0) * 100.0);
    return mOrig(dpy, surf);
  }
  if (!gl::api().loaded && !gl::load()) { FSTAB_LOGE("OpenGL ES 3.0 functions unavailable: frame generation disabled"); mDead = true; return mOrig(dpy, surf); }

  // ---- capture + motion (before the real frame is presented)
  gl::StateSaver saver;
  if (!ensureResources(W, H)) return mOrig(dpy, surf);
  capture(W, H);
  MotionResult mr = mEst.ready() ? mEst.estimate() : MotionResult{};
  const bool gen = mr.valid && !mr.staticScene;
  if (gen) {
    const float sm = std::clamp(cfg.gen.smoothing, 0.f, 0.9f);
    if (mHaveDs) { mDsx = mDsx * sm + mr.dx * (1.f - sm); mDsy = mDsy * sm + mr.dy * (1.f - sm); } else { mDsx = mr.dx; mDsy = mr.dy; }
    mHaveDs = true; mMotionMagEma = mMotionMagEma * 0.95 + std::sqrt(double(mr.dx * mr.dx + mr.dy * mr.dy)) * 0.05;
  } else mHaveDs = false;
  if (mFrame < 400 || mGlErrors) checkErrors("capture");
  const int64_t tCaptured = nowNs();

  EGLBoolean ret;
  if (!gen || mDead) {
    ret = mOrig(dpy, surf);
  } else {
    setPresentTime(dpy, surf, kAutoTime);
    const int64_t tReal = nowNs();
    ret = mOrig(dpy, surf);                                      // 1) the real frame goes out first
    const float phase = std::clamp(cfg.gen.phase, 0.3f, 0.7f), k = std::clamp(cfg.gen.strength, 0.3f, 1.0f) * phase;
    const float sx = std::clamp(mDsx / float(kTW) * k, -0.08f, 0.08f), sy = std::clamp(mDsy / float(kTH) * k, -0.08f, 0.08f);
    const int64_t tDraw0 = nowNs();
    drawExtra(W, H, sx, sy, cfg.gen.hudProtect);                 // 2) the same image, moved a fraction of the way along the motion
    if (mFrame < 400 || mGlErrors) checkErrors("extra frame");
    const int64_t tDraw1 = nowNs();
    const int64_t when = tReal + int64_t(double(mIntervalNs) * double(phase));
    setPresentTime(dpy, surf, when);                             // 3) shown in the middle of the frame interval
    mOrig(dpy, surf);
    setPresentTime(dpy, surf, kAutoTime);
    ++mGenTotal; ++mWinGen; ++mGenInWindow;
    const double ms = double((tCaptured - now) + (tDraw1 - tDraw0)) / 1.0e6;
    mOverheadMsEma = mOverheadMsEma * 0.95 + ms * 0.05;
  }

  if (cfg.general.debugLog && now - mLastStatNs > 10000000000LL) {
    if (mLastStatNs) {
      const double sec = double(now - mLastStatNs) / 1.0e9;
      FSTAB_LOGI("real {:.1f} fps | presented {:.1f} fps | generated {}/{} frames | overhead {:.2f} ms/frame | motion {:.2f} thumb px/frame | gen {}",
              double(mWinFrames) / sec, double(mWinFrames + mWinGen) / sec, mWinGen, mWinFrames, mOverheadMsEma, mMotionMagEma, mGenOn ? "ON" : "off");
    }
    mLastStatNs = now; mWinFrames = 0; mWinGen = 0;
  }
  return ret;
}

}  // namespace fstab
