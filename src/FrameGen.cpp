#include "FrameGen.hpp"
#include <dlfcn.h>
#include <time.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <pl/memory/Hook.hpp>

namespace fstab {

namespace {
int64_t nowNs() { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec; }
constexpr EGLnsecsANDROID kAutoTime = INT64_MIN;     // "no desired presentation time": show as soon as possible
EGLBoolean hkSwap(EGLDisplay d, EGLSurface s) { return FrameGen::instance().onSwap(d, s); }

template <class F> struct ScopeExit { F f; ~ScopeExit() { f(); } };
template <class F> ScopeExit(F) -> ScopeExit<F>;

const char* kVert = R"(#version 300 es
void main() {
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
})";
// uSharp: copy whole pixels of the real frame (identical sharpness, mirrored at the edges). Otherwise: bilinear sampling.
const char* kFrag = R"(#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
out vec4 oColor;
uniform sampler2D uTex;
uniform sampler2D uMask;
uniform vec2 uSize;      // surface size in pixels
uniform vec2 uShift;     // content shift in uv units
uniform float uUseMask;
uniform float uSharp;
ivec2 mirrorIdx(ivec2 p, ivec2 sz) {
  p = ivec2(p.x < 0 ? -p.x - 1 : p.x, p.y < 0 ? -p.y - 1 : p.y);
  p = ivec2(p.x >= sz.x ? 2 * sz.x - 1 - p.x : p.x, p.y >= sz.y ? 2 * sz.y - 1 - p.y : p.y);
  return clamp(p, ivec2(0), sz - 1);
}
void main() {
  vec2 uv = gl_FragCoord.xy / uSize;
  float m = uUseMask > 0.5 ? texture(uMask, uv).r : 0.0;     // 1 = static overlay (HUD): do not move
  vec3 c;
  if (uSharp > 0.5) {
    ivec2 sz = ivec2(uSize);
    ivec2 p0 = ivec2(gl_FragCoord.xy);
    ivec2 sh = ivec2(floor(uShift * uSize + 0.5));
    c = mix(texelFetch(uTex, mirrorIdx(p0 - sh, sz), 0).rgb, texelFetch(uTex, mirrorIdx(p0, sz), 0).rgb, m);
  } else {
    c = texture(uTex, uv - uShift * (1.0 - m)).rgb;
  }
  oColor = vec4(c, 1.0);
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
  mGetError = reinterpret_cast<GetErrorFn>(dlsym(RTLD_DEFAULT, "eglGetError"));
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

// Timestamps the next swap. A failure for a real timestamp is counted; after 3 failures timing is declared unusable and generation stays off.
bool FrameGen::setPresentTime(EGLDisplay d, EGLSurface s, EGLnsecsANDROID t) {
  if (!mPresentTime) return false;
  if (mPresentTime(d, s, t) == EGL_TRUE) return true;
  if (t != kAutoTime && ++mPresentTimeFails <= 3)
    FSTAB_LOGW("eglPresentationTimeANDROID failed (egl error 0x{:x}, failure {})", mGetError ? unsigned(mGetError()) : 0u, mPresentTimeFails);
  if (mPresentTimeFails >= 3) { FSTAB_LOGE("presentation timestamps are not accepted by this device: frame generation disabled"); mPresentTime = nullptr; }
  return false;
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
  r.uSize = g.glGetUniformLocation(r.prog, "uSize"); r.uSharp = g.glGetUniformLocation(r.prog, "uSharp");
  return true;
}

bool FrameGen::makeTexture(GLuint& t, GLenum fmt, int w, int h, GLenum wrap) {
  auto& g = gl::api();
  g.glGenTextures(1, &t); g.glActiveTexture(GL_TEXTURE0); g.glBindSampler(0, 0); g.glBindTexture(GL_TEXTURE_2D, t);
  g.glTexStorage2D(GL_TEXTURE_2D, 1, fmt, w, h);
  g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GLint(wrap)); g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GLint(wrap));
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
  for (int i = 0; i < kPbo; ++i) if (r.fence[i]) g.glDeleteSync(r.fence[i]);
  if (r.prog) g.glDeleteProgram(r.prog);
  if (r.vao) g.glDeleteVertexArrays(1, &r.vao);
  GLuint tex[4] = {r.texCur, r.texMid, r.texThumb, r.texMask}; g.glDeleteTextures(4, tex);
  GLuint fbo[3] = {r.fboCur, r.fboMid, r.fboThumb}; g.glDeleteFramebuffers(3, fbo);
  g.glDeleteBuffers(kPbo, r.pbo);
  r = Res{};
  mEst.reset(); mGate.reset(); mHaveDs = false; mReuseOk = false; mLastConsumedFrame = mPrevConsumedFrame = mReuseFrame = 0;
}

bool FrameGen::ensureResources(int w, int h) {
  auto& g = gl::api(); auto& r = mRes;
  EGLContext ctx = mGetCtx ? mGetCtx() : nullptr;
  if (r.prog && r.ctx != ctx) {                              // old names died with the old context: forget them, do not delete
    FSTAB_LOGW("GL context changed: recreating resources"); r = Res{};
    mEst.reset(); mGate.reset(); mHaveDs = false; mReuseOk = false; mLastConsumedFrame = mPrevConsumedFrame = mReuseFrame = 0;
  }
  if (r.prog && r.w == w && r.h == h) return true;
  if (r.prog) destroyResources();
  for (int i = 0; i < 8 && g.glGetError() != GL_NO_ERROR; ++i) {}   // drain errors left by the game, so ours are ours
  r.ctx = ctx; r.w = w; r.h = h; r.mw = std::max(w / 4, kTW); r.mh = std::max(h / 4, kTH);
  bool ok = compileProgram();
  if (ok) g.glGenVertexArrays(1, &r.vao);
  ok = ok && makeTexture(r.texCur, GL_RGBA8, w, h, GL_MIRRORED_REPEAT) && makeFbo(r.fboCur, r.texCur);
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
void FrameGen::dropCapture() {
  mEst.reset(); mGate.reset(); mHaveDs = false; mReuseOk = false; mReuseFrame = mLastConsumedFrame = mPrevConsumedFrame = 0;
  if (gl::api().loaded && mRes.prog) {
    auto& g = gl::api();
    for (int i = 0; i < kPbo; ++i) { if (mRes.fence[i]) { g.glDeleteSync(mRes.fence[i]); mRes.fence[i] = nullptr; } mRes.slotFrame[i] = 0; }
  }
  mRes.pboIdx = 0;
}

FrameGen::Readback FrameGen::capture(int w, int h, bool fenced) {
  auto& g = gl::api(); auto& r = mRes;
  // finished frame -> full-size copy -> 1/4 -> thumbnail (all on the GPU)
  g.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0); g.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r.fboCur);
  g.glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  g.glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fboCur); g.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r.fboMid);
  g.glBlitFramebuffer(0, 0, w, h, 0, 0, r.mw, r.mh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  g.glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fboMid); g.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r.fboThumb);
  g.glBlitFramebuffer(0, 0, r.mw, r.mh, 0, 0, kTW, kTH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  g.glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fboThumb);

  Readback rb;
  const int wslot = r.pboIdx;
  auto dropFence = [&](int s) { if (r.fence[s]) { g.glDeleteSync(r.fence[s]); r.fence[s] = nullptr; } };
  // Collect the newest read-back that has FINISHED (fenced: never blocks, and the age is known). Unfenced (legacy): the one queued 2 frames ago.
  const int firstAge = fenced ? 1 : 2, lastAge = fenced ? kPbo : 2;
  for (int age = firstAge; age <= lastAge; ++age) {
    const int s = ((wslot - age) % kPbo + kPbo) % kPbo;
    if (r.slotFrame[s] == 0 || r.slotFrame[s] <= mLastConsumedFrame) continue;
    if (fenced) {
      if (!r.fence[s]) continue;
      GLint st = 0; g.glGetSynciv(r.fence[s], GL_SYNC_STATUS, 1, nullptr, &st);
      if (st != GL_SIGNALED) continue;
    }
    g.glBindBuffer(GL_PIXEL_PACK_BUFFER, r.pbo[s]);
    if (void* p = g.glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, kCells * 4, GL_MAP_READ_BIT)) {
      mEst.push(static_cast<const uint8_t*>(p)); g.glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
      rb.pushed = true; rb.frameId = r.slotFrame[s]; mLastConsumedFrame = rb.frameId;
    } else ++mMapFails;
    for (int t = 0; t < kPbo; ++t) if (r.slotFrame[t] && r.slotFrame[t] <= r.slotFrame[s]) { dropFence(t); if (t != s) r.slotFrame[t] = 0; }   // older data is obsolete
    r.slotFrame[s] = 0;
    break;
  }
  // queue this frame's thumbnail
  dropFence(wslot);
  g.glBindBuffer(GL_PIXEL_PACK_BUFFER, r.pbo[wslot]);
  g.glReadPixels(0, 0, kTW, kTH, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  if (fenced) r.fence[wslot] = g.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  r.slotFrame[wslot] = mFrame;
  g.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  r.pboIdx = (wslot + 1) % kPbo;
  return rb;
}

void FrameGen::drawExtra(int w, int h, float sx, float sy, bool useMask, bool sharp) {
  auto& g = gl::api(); auto& r = mRes;
  g.glBindFramebuffer(GL_FRAMEBUFFER, 0);            // the new back buffer
  g.glViewport(0, 0, w, h);
  g.glDisable(GL_BLEND); g.glDisable(GL_DEPTH_TEST); g.glDisable(GL_CULL_FACE); g.glDisable(GL_STENCIL_TEST);
  g.glDisable(GL_SCISSOR_TEST); g.glDisable(GL_POLYGON_OFFSET_FILL); g.glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE); g.glDisable(GL_DITHER);
  g.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  g.glUseProgram(r.prog);
  g.glActiveTexture(GL_TEXTURE1); g.glBindSampler(1, 0); g.glBindTexture(GL_TEXTURE_2D, r.texMask);
  if (useMask) g.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTW, kTH, GL_RED, GL_UNSIGNED_BYTE, mEst.overlayMask().data());
  g.glActiveTexture(GL_TEXTURE0); g.glBindSampler(0, 0); g.glBindTexture(GL_TEXTURE_2D, r.texCur);
  g.glUniform1i(r.uTex, 0); g.glUniform1i(r.uMask, 1); g.glUniform2f(r.uShift, sx, sy);
  g.glUniform2f(r.uSize, float(w), float(h)); g.glUniform1f(r.uUseMask, useMask ? 1.f : 0.f); g.glUniform1f(r.uSharp, sharp ? 1.f : 0.f);
  g.glBindVertexArray(r.vao);
  g.glDrawArrays(GL_TRIANGLES, 0, 3);
}

void FrameGen::logStats(int64_t now, const FrameStabilizerConfig& cfg) {
  if (!cfg.general.debugLog || now - mLastStatNs <= 10000000000LL) return;
  if (mLastStatNs) {
    const double sec = double(now - mLastStatNs) / 1.0e9;
    FSTAB_LOGI("real {:.1f} fps | presented {:.1f} fps | generated {}/{} | overhead {:.2f} ms | swap {:.2f} ms draw {:.2f} ms | motion {:.2f} px/frame | gen {}",
               double(mWinFrames) / sec, double(mWinFrames + mWinGen) / sec, mWinGen, mWinFrames, mOverheadMsEma, mSwapMsEma, mDrawMsEma, mMotionMagEma, mGenOn ? "ON" : "off");
    FSTAB_LOGI("skips: slowSwap {} late {} motion {} stale {} noData {} | readback age {:.1f} frames, pushes {}, mapFails {}, reused {} | swapFails {}",
               mSkipSlowSwap, mSkipLate, mSkipMotion, mSkipStale, mSkipNoData, mAgeEma, mPushes, mMapFails, mReused, mSwapFailTotal);
  }
  mLastStatNs = now; mWinFrames = 0; mWinGen = 0;
}

EGLBoolean FrameGen::onSwap(EGLDisplay dpy, EGLSurface surf) {
  const int64_t now = nowNs();
  if (mLastSwapNs) { double dt = double(now - mLastSwapNs); if (dt < 1.0e9) mIntervalNs = mIntervalNs > 0 ? mIntervalNs * 0.9 + dt * 0.1 : dt; }
  mLastSwapNs = now; ++mFrame; ++mWinFrames;
  FrameStabilizerConfig cfg; { std::lock_guard<std::mutex> l(mCfgMutex); cfg = mCfg; }
  logStats(now, cfg);

  if (!mActive.load(std::memory_order_relaxed) || !cfg.general.enabled || mDead) {
    if (mRes.prog) { dropCapture(); destroyResources(); mGenOn = false; }     // context is current here, so the objects can be deleted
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
  const Readback rb = capture(W, H, cfg.advanced.fenceReadback);
  MotionResult mr;
  if (rb.pushed) {
    ++mPushes;
    const int gap = mPrevConsumedFrame ? int(rb.frameId - mPrevConsumedFrame) : 0;     // real frames between the two thumbnails
    mPrevConsumedFrame = rb.frameId;
    const uint64_t age = mFrame - rb.frameId;                                         // how old the newest thumbnail is
    mAgeEma = mAgeEma * 0.95 + double(age) * 0.05;
    float vx = 0, vy = 0;
    mr = mEst.ready() ? mEst.estimate(cfg.advanced.stableMask) : MotionResult{};
    bool ok = mEst.ready() && mGate.accept(mr, gap, cfg.advanced.strictMotion, vx, vy);
    if (ok && cfg.advanced.fenceReadback && age > 3) { ok = false; ++mSkipStale; }
    if (!ok && mr.valid && !mr.staticScene) ++mSkipMotion;
    mReuseOk = ok; mReuseVx = vx; mReuseVy = vy; mReuseFrame = rb.frameId;
    if (ok) {
      const float sm = std::clamp(cfg.gen.smoothing, 0.f, 0.9f);
      if (mHaveDs) { mDsx = mDsx * sm + vx * (1.f - sm); mDsy = mDsy * sm + vy * (1.f - sm); } else { mDsx = vx; mDsy = vy; }
      mHaveDs = true; mMotionMagEma = mMotionMagEma * 0.95 + std::sqrt(double(vx * vx + vy * vy)) * 0.05;
    } else mHaveDs = false;
  }
  // A read-back that is late is reused for at most 3 frames; older motion is never used silently.
  const uint64_t motionAge = mReuseFrame ? mFrame - mReuseFrame : 999;
  const bool gen = mReuseOk && mHaveDs && motionAge <= 3 && !mDead;
  if (!rb.pushed) { if (gen) ++mReused; else ++mSkipNoData; }
  if (mFrame < 400 || mGlErrors) checkErrors("capture");
  const int64_t tCaptured = nowNs();

  EGLBoolean ret;
  if (!gen) {
    ret = mOrig(dpy, surf);
  } else {
    setPresentTime(dpy, surf, kAutoTime);
    const int64_t tSwap0 = nowNs();
    ret = mOrig(dpy, surf);                                      // 1) the real frame goes out first
    const int64_t tQueued = nowNs();                             // ...and is now with the compositor; the extra frame is timed from here
    const double swapMs = double(tQueued - tSwap0) / 1.0e6, intervalMs = mIntervalNs / 1.0e6;
    mSwapMsEma = mSwapMsEma * 0.9 + swapMs * 0.1;
    const float phase = std::clamp(cfg.gen.phase, 0.3f, 0.7f);
    const int64_t when = tQueued + int64_t(std::min(mIntervalNs * double(phase), 25.0e6));    // middle of the frame interval
    bool skip = false;
    if (cfg.advanced.lateFrameSkip) {
      if (swapMs > 0.6 * intervalMs) { skip = true; ++mSkipSlowSwap; }                            // the swap itself blocked: already behind
      else if (double(when - tQueued) / 1.0e6 < mDrawMsEma + 1.0) { skip = true; ++mSkipLate; }  // not enough time left to draw and submit
    }
    if (!skip) {
      const float k = std::clamp(cfg.gen.strength, 0.3f, 1.0f) * phase;
      const float sx = std::clamp(mDsx / float(kTW) * k, -0.04f, 0.04f), sy = std::clamp(mDsy / float(kTH) * k, -0.04f, 0.04f);
      const int64_t d0 = nowNs();
      drawExtra(W, H, sx, sy, cfg.gen.hudProtect, cfg.advanced.sharpWarp);   // 2) the same image, moved a fraction of the way along the motion
      if (mFrame < 400 || mGlErrors) checkErrors("extra frame");
      const int64_t d1 = nowNs();
      const double drawMs = double(d1 - d0) / 1.0e6; mDrawMsEma = mDrawMsEma * 0.9 + drawMs * 0.1;
      if (cfg.advanced.lateFrameSkip && d1 + 500000 > when) {
        ++mSkipLate;                                             // the deadline passed while drawing: never submit a late frame
      } else {
        bool armed = false;
        ScopeExit restore{[&] { if (armed) setPresentTime(dpy, surf, kAutoTime); }};   // timestamp is always reset, on every path
        armed = setPresentTime(dpy, surf, when);                 // 3) shown in the middle of the frame interval
        if (armed) {
          const int64_t tSub = nowNs();
          const EGLBoolean ok2 = mOrig(dpy, surf);
          if (ok2 == EGL_TRUE) { mSwapFails = 0; ++mGenTotal; ++mWinGen; ++mGenInWindow; }
          else {
            ++mSwapFails; ++mSwapFailTotal;
            if (mSwapFailTotal <= 5) FSTAB_LOGW("extra-frame swap failed (egl error 0x{:x})", mGetError ? unsigned(mGetError()) : 0u);
            if (mSwapFails >= 5) { mBackoffUntilNs = nowNs() + 30000000000LL; mGenOn = false; dropCapture(); FSTAB_LOGW("extra-frame swaps keep failing: backing off for 30 s"); }
          }
          if (cfg.general.debugLog && (mGenTotal <= 20 || mGenTotal % 300 == 0))
            FSTAB_LOGI("gen#{}: swap1 {:.2f} ms, draw {:.2f} ms, deadline +{:.2f} ms at submit, age {} frames, v=({:.2f},{:.2f}) valid={} contrast={:.2f} diff={:.1f}, swap2 {}",
                       mGenTotal, swapMs, drawMs, double(when - tSub) / 1.0e6, motionAge, mDsx, mDsy, mr.valid, mr.contrast, mr.meanDiff, ok2 == EGL_TRUE ? "ok" : "FAILED");
        }
      }
      mOverheadMsEma = mOverheadMsEma * 0.95 + (double(tCaptured - now) / 1.0e6 + drawMs) * 0.05;
    }
  }
  return ret;
}

}  // namespace fstab
