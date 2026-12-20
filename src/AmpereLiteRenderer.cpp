// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "AmpereLiteRenderer.hpp"
#include <thread>
#include <chrono>
#include <dlfcn.h>
#include "WorldLocator.hpp"
#include <fmt/ranges.h>

namespace fl {

AmpereLiteRenderer::AmpereLiteRenderer()
    : mJobs(0, true), mGenerator(mJobs, mCache), mDistant(mJobs, mCache, mQuality), mCull(), mSvt(mCache, mJobs),
      mLod(mCache, mJobs, mQuality, mCull, mSvt), mAdaptive(mQuality), mThermal(mQuality), mMemory(mQuality) {}
AmpereLiteRenderer::~AmpereLiteRenderer() { shutdown(); }

bool AmpereLiteRenderer::init(JavaVM* vm, const std::filesystem::path& dataDir, const AmpereLiteConfig& cfg) {
  mVm = vm; mDataDir = dataDir; mCfg = mPending = cfg;
  mQuality.vramPoolMB = cfg.lod.vramPoolMB;
  auto onReady = [this](int cx, int cz, bool prov) { mLod.onColumnReady(cx, cz, prov); };
  mGenerator.setReadyCallback(onReady); mDistant.setReadyCallback(onReady);
  applyPendingConfig();
  // Background monitors need no GL context: start them right away.
  mThermal.onChange = [this](const PowerDecision& d) {
    mPower = d; mAdaptive.setExternalCap(d.qualityCap);
    mQuality.distantGenAllowed = d.allowDistantGen && !mMemory.active();
    mJobs.setLowPriorityPaused(d.pauseBackgroundJobs);                         // LOD jobs wait while the SoC is hot
    FL_LOGI("power: cap={:.2f} distantGen={} pauseJobs={}", d.qualityCap, d.allowDistantGen, d.pauseBackgroundJobs);
  };
  mMemory.onChange = [this](bool) { mQuality.distantGenAllowed = mPower.allowDistantGen && !mMemory.active(); };
  mThermal.start(vm); mMemory.start(vm);
  FL_LOGI("AmpereLite core ready: {} job workers on cores [{}]", mJobs.workerCount(), fmt::join(mJobs.cores(), ","));
  mBaseReady = true; return true;
}

void AmpereLiteRenderer::shutdown() {
  if (!mBaseReady) return;
  mBaseReady = false;
  mThermal.stop(); mMemory.stop();
  mJobs.setPaused(false); mJobs.waitIdle();
  if (mGlReady) {
    // Normally already released on the render thread (requestGlRelease). Only free here if THIS thread has a GL context (e.g. the
    // destructor ran on the render thread); otherwise the calls would hit no context, so leak the pool instead and say so.
    using CurCtx = void* (*)();
    auto cur = reinterpret_cast<CurCtx>(dlsym(RTLD_DEFAULT, "eglGetCurrentContext"));
    if (cur && cur() != nullptr) releaseGl();
    else { FL_LOGW("GL resources were not released on the render thread (game not rendering?); they stay allocated until the process exits"); mGlReady = false; mGlLive = false; }
  }
  mCache.close();
}

void AmpereLiteRenderer::releaseGl() {
  if (!mGlReady) return;
  gl::StateGuard guard;
  mInstanced.shutdown(); mLod.shutdown(); mSvt.shutdown(); mCull.shutdown(); mHzb.shutdown();
  mGlReady = false; mActive = false; mGlLive = false;
  FL_LOGI("GL resources released on the render thread");
}

bool AmpereLiteRenderer::waitGlReleased(int timeoutMs) {
  for (int waited = 0; mGlLive.load() && waited < timeoutMs; waited += 5) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  return !mGlLive.load();
}

void AmpereLiteRenderer::applyConfig(const AmpereLiteConfig& cfg) { { std::lock_guard<std::mutex> l(mCfgMutex); mPending = cfg; } mCfgDirty = true; }

void AmpereLiteRenderer::applyPendingConfig() {
  AmpereLiteConfig c; { std::lock_guard<std::mutex> l(mCfgMutex); c = mPending; } mCfgDirty = false;
  if (c.general.deviceProfile) DeviceProfile::apply(mDevice, c);   // clamp-only caps for weak GPUs
  if (c.adaptive.targetFps > 0) c.adaptive.targetFrameMs = 1000.f / float(std::clamp(c.adaptive.targetFps, 20, 240));   // fps wins over ms
  mCfg = c;
  mLod.configure(c); mDistant.configure(c.distantGeneration); mPrepass.configure(c.prepass); mAdaptive.configure(c.adaptive);
  mThermal.configure(c.power); mSleep.configure(c.sleep); mPrefetch.configure(c.prefetch); mBitmask.configure(c.speculative);
  mInstanced.configure(c.entities); mEntityTester.configure(c.entities); mEarlyZ.setEnabled(sceneEndDetectionWanted(c));
  mMemory.configure(c.memoryPressure, c.lod.vramPoolMB);
  if (!mMemory.active()) mQuality.vramPoolMB = c.lod.vramPoolMB;
  mCull.temporal().configure(c.culling.temporalReuse, c.culling.temporalMaxReuseFrames);
  mCache.setMemoryBudget(size_t(std::max(4, c.lod.cacheMemoryMB)) << 20);
  if (c.memoryPressure.enabled == false) mQuality.aggressiveEviction = 0;
}

void AmpereLiteRenderer::setCamera(const Mat4& v, const Mat4& p) { std::lock_guard<std::mutex> l(mCamMutex); mView = v; mProj = p; mHaveCamera.store(true, std::memory_order_release); }

void AmpereLiteRenderer::onChunkLoaded(const ChunkSnapshot& snap) {
  mChunkEvents.fetch_add(1, std::memory_order_relaxed);
  { std::lock_guard<std::mutex> l(mChunkMutex); mRealChunks.insert(chunkKey(snap.cx, snap.cz)); if (mRealChunks.size() > 20000) mRealChunks.clear(); }
  if (mCfg.lod.enabled && mCache.isOpen()) mGenerator.submit(snap);        // copy already taken by the caller
  mBitmask.invalidateChunk(snap.cx, snap.cz);
}

void AmpereLiteRenderer::setWorldDirectory(const std::string& dir) {
  mCache.close();
  mCache.open(dir, size_t(std::max(4, mCfg.lod.cacheMemoryMB)) << 20, mCfg.lod.persistToDisk);
  mWorldOpen = true; { std::lock_guard<std::mutex> l(mChunkMutex); mRealChunks.clear(); }
  FL_LOGI("LOD cache: {}", mCache.directory());
}

void AmpereLiteRenderer::openDefaultWorldIfNeeded() {
  if (mWorldOpen || mFrame < mLastWorldTry + 300) return;
  mLastWorldTry = mFrame;
  std::string w = mCfg.gameBridge.worldDirectory.empty() ? findLatestWorld() : mCfg.gameBridge.worldDirectory;
  if (w.empty()) { w = (mDataDir / "lod_cache" / "default").string(); FL_LOGW("no Bedrock world found; LOD cache stored in {}", w); }
  setWorldDirectory(w);
}

bool AmpereLiteRenderer::isRealLoaded(int cx, int cz) const {
  Vec3 c = mLastCamPos; float dx = float(cx) + 0.5f - c.x / 16.f, dz = float(cz) + 0.5f - c.z / 16.f;
  if (std::sqrt(dx * dx + dz * dz) <= float(mCfg.lod.vanillaDistanceChunks) - 0.5f) return true;      // inside the vanilla radius
  auto* self = const_cast<AmpereLiteRenderer*>(this); std::lock_guard<std::mutex> l(self->mChunkMutex);
  return mRealChunks.count(chunkKey(cx, cz)) != 0;
}

bool AmpereLiteRenderer::initGl() {
  mGlTried = true;
  if (!gl::load()) { FL_LOGE("GLES entry points unavailable; AmpereLite rendering features disabled"); return false; }
  gl::StateGuard guard;   // resource creation binds buffers, VAOs and textures: give the game its GL state back afterwards
  auto& a = gl::api();
  mDevice = DeviceProfile::classify(a.gpu);
  if (mCfg.general.deviceProfile && mDevice != DeviceClass::Generic) {
    FL_LOGI("device profile: {} (GPU \"{}\")", DeviceProfile::name(mDevice), a.renderer);
    applyPendingConfig();   // re-derive mCfg with the caps before any GPU resource is sized
  }
  if (!a.hasCompute) FL_LOGW("OpenGL ES < 3.1: compute/indirect features unavailable, LOD renderer disabled");
  mHzb.init(); mCull.init(); mCull.queries().init(mCfg.culling.queryLatencyFrames);
  mSvt.init(mCfg.textures); mInstanced.init();
  bool ok = mLod.init(mCfg);
  mGlReady = true; mGlLive = true; FL_LOGI("GL init: lod={} hzb={} gpuCull={} svt={}", ok, mHzb.ready(), mCull.ready(), mSvt.enabled());
  return true;
}

void AmpereLiteRenderer::onSwapBuffers() {
  if (!mBaseReady) return;
  if (mGlReleaseRequested.load(std::memory_order_relaxed)) { releaseGl(); return; }   // render thread: the GL context is current here
  double now = nowMs(); double dt = mLastSwapMs > 0 ? now - mLastSwapMs : 16.6; mLastSwapMs = now;
  ++mFrame; mEarlyZ.onSwap();
  if (mCfgDirty) applyPendingConfig();
  if (mCfg.general.enabled) mAdaptive.pushFrame(dt);
  openDefaultWorldIfNeeded();
  // The LOD cache used to be written only when the world closed (a phone kills a backgrounded game instead, losing the whole session) and
  // its memory budget was never enforced. Every ~15 s, one lowest-priority job writes dirty regions and drops clean ones beyond budget.
  if (mCache.isOpen() && mFrame - mLastMaintFrame >= 900 && !mMaintBusy.exchange(true)) {
    mLastMaintFrame = mFrame;
    mJobs.submit([this] { mCache.flush(); mCache.trim(); mMaintBusy = false; }, JobPriority::Lowest);
  }
  if (mCfg.general.debugOverlay && mFrame % 300 == 0) FL_LOGI("{}", statusLine());
}

EntityVisibilityTester::Context AmpereLiteRenderer::entityContext(int w, int h) {
  EntityVisibilityTester::Context c; c.camPos = mLastCamPos; c.distanceScale = mQuality.entityDistanceScale.load();
  Mat4 vp; { std::lock_guard<std::mutex> l(mCamMutex); vp = mProj * mView; }
  c.viewProj = vp; c.frustum = Frustum::fromViewProj(vp); (void)w; (void)h;
  c.isRealChunkLoaded = [this](int cx, int cz) { return isRealLoaded(cx, cz); };
  c.queryVerdict = [this](uint32_t g) { return mCull.queries().likelyVisible(g) ? 1 : 0; };
  return c;
}

void AmpereLiteRenderer::onSceneEnd(GLuint fbo, int w, int h) {
  if (!mBaseReady || !mCfg.general.enabled || !mHaveCamera) return;
  Mat4 view, proj; { std::lock_guard<std::mutex> l(mCamMutex); view = mView; proj = mProj; }

  FrameView fv; fv.view = view; fv.proj = proj; fv.width = w; fv.height = h; fv.frame = mFrame; fv.reverseZ = mCfg.culling.reverseZ;
  fv.vanillaRadiusChunks = mCfg.lod.vanillaDistanceChunks;
  // camera position = -R^T * t (view = [R|t])
  Vec3 t{view.at(0, 3), view.at(1, 3), view.at(2, 3)};
  fv.camPos = {-(view.at(0, 0) * t.x + view.at(1, 0) * t.y + view.at(2, 0) * t.z), -(view.at(0, 1) * t.x + view.at(1, 1) * t.y + view.at(2, 1) * t.z),
               -(view.at(0, 2) * t.x + view.at(1, 2) * t.y + view.at(2, 2) * t.z)};
  Vec3 fwd{-view.at(2, 0), -view.at(2, 1), -view.at(2, 2)};
  bool sleeping = mSleep.update(fv.camPos, fwd, false);
  const double sceneNow = nowMs();
  const double dtSec = std::max(1e-3, mLastObserveMs > 0 ? (sceneNow - mLastObserveMs) / 1000.0 : 0.016);
  mLastObserveMs = sceneNow;
  mPrefetch.observe(fv.camPos, dtSec);
  mLastCamPos = fv.camPos;
  fv.isRealChunkLoaded = [this](int cx, int cz) { return isRealLoaded(cx, cz); };

  // ---- Work gate. Everything below costs GPU/driver time (GL state save, depth copy, compute, queries, a large VRAM pool).
  // Without LOD data there is nothing to draw, so do NOTHING: no GL init, no allocations, no state save. On a tile-based GPU
  // (Mali) a depth copy every few frames plus glGet* state queries is a net loss when nothing is drawn.
  if (!mCfg.lod.enabled) { mActive = false; return; }
  const bool hasWork = mDistant.active() || mChunkEvents.load(std::memory_order_relaxed) > 0 || mLod.drawnThisFrame();
  if (!hasWork) {
    mActive = false;
    if (!mIdleLogged && ++mIdleFrames == 600) {
      mIdleLogged = true;
      FL_LOGI("idle: no LOD data (chunk events=0, Distant Generation off). Ampere-lite is doing no GPU work. Turn on Distant Generation to draw terrain beyond the render distance.");
    }
    return;
  }
  if (!mGlTried && !initGl()) return;
  if (!mGlReady || !mLod.ready()) return;
  if (w <= 0 || h <= 0) return;   // viewport unknown (first frame, before GL entry points were resolved)
  mActive = true;
  gl::StateGuard guard;
  gl::StateGuard::neutralizeDrawState();   // the game may have left blend / scissor / stencil on: it must not affect the mod's geometry
  const double workStart = nowMs();
  if (mCfg.culling.occlusionQueries && mCull.queries().ready()) {
    fv.likelyVisible = [this](int cx, int cz) { return mCull.queries().likelyVisible(queryGroup(cx, cz)); };
  }
  if (!mCfg.lod.enabled || !mLod.ready()) return;

  // ---- depth pyramid (every N frames; the scene depth is still alive because we run before the discard)
  uint64_t interval = uint64_t(std::max(1, mCfg.culling.hzbIntervalFrames));
  bool hzbOn = mCfg.culling.hzb && mHzb.ready();
  if (hzbOn && !sleeping && mHzb.due(mFrame, int(interval))) {
    if (mHzb.captureDepth(fbo, w, h)) { mHzb.buildGPU(fv.reverseZ); mHzb.markBuilt(mFrame); mHzb.setBuiltViewProj(proj * view); mHzb.setBuilt(fv.viewProjRelative(), fv.camPos); }
    else hzbOn = false;
  }
  mCull.queries().beginFrame(mFrame);
  mCull.temporal().beginFrame(mFrame, mSleep.lastTranslation() > 2.f || mSleep.lastRotation() > 0.15f);   // big camera jump: no reuse

  // ---- LOD update: skipped while the camera sleeps (reuse last culling list), except a periodic refresh for uploads
  bool skipUpdate = sleeping && (mFrame % 8 != 0) && mLod.drawnThisFrame();
  if (!skipUpdate) {
    // prefetch + distant generation use the PREDICTED position so the horizon is ready before it is needed
    Vec3 pp = mPrefetch.predictedPosition(fv.camPos);
    int pcx = floorDiv(int(std::floor(pp.x)), 16), pcz = floorDiv(int(std::floor(pp.z)), 16);
    mLod.prefetch(mPrefetch.predict(fv.camPos, mCfg.lod.vanillaDistanceChunks, int(mCfg.lod.distanceChunks * mQuality.lodDistanceScale.load()),
                                    [&](int cx, int cz) { return isRealLoaded(cx, cz); }), fv);
    if (mDistant.active()) mDistant.update(pcx, pcz, mCfg.lod.vanillaDistanceChunks, 24);
    mLod.update(fv, hzbOn ? &mHzb : nullptr);
  }

  // ---- depth prepass + colour
  mPrepass.run([&](DepthPrepassRenderer::Pass p) {
    if (p == DepthPrepassRenderer::Pass::Depth) mLod.drawDepth(fv);
    else mLod.drawColor(fv, p == DepthPrepassRenderer::Pass::ColorEqual);
  }, fv.reverseZ);

  // ---- occlusion queries for coarse 4x4-chunk regions (results arrive 2-3 frames later)
  if (mCfg.culling.occlusionQueries && !sleeping) {
    std::unordered_map<uint32_t, std::array<float, 6>> regions;
    const auto& keys = mLod.visibleChunks(); const auto& ys = mLod.visibleYRanges();
    for (size_t i = 0; i < keys.size(); ++i) {
      int cx = keyX(keys[i]), cz = keyZ(keys[i]);
      uint32_t g = queryGroup(cx, cz);
      auto& r = regions.try_emplace(g, std::array<float, 6>{1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f}).first->second;
      r[0] = std::min(r[0], float(cx * 16) - fv.camPos.x); r[2] = std::min(r[2], float(cz * 16) - fv.camPos.z);
      r[3] = std::max(r[3], float(cx * 16 + 16) - fv.camPos.x); r[5] = std::max(r[5], float(cz * 16 + 16) - fv.camPos.z);
      r[1] = std::min(r[1], ys[i].first - fv.camPos.y); r[4] = std::max(r[4], ys[i].second - fv.camPos.y);
    }
    Mat4 vpRel = fv.viewProjRelative(); int issued = 0;
    gl::api().glDepthFunc(fv.reverseZ ? GL_GEQUAL : GL_LEQUAL); gl::api().glEnable(GL_DEPTH_TEST);
    for (auto& [g, r] : regions) {
      if (issued++ >= 24) break;
      float mn[3] = {r[0], r[1], r[2]}, mx[3] = {r[3], r[4], r[5]};
      float vp[16]; std::memcpy(vp, vpRel.data(), 64); mCull.queries().test(g, mn, mx, vp);
    }
  }
  mLastW = w; mLastH = h;
  mWorkMsEma = mWorkMsEma * 0.95 + (nowMs() - workStart) * 0.05;
  // Work budget: if the mod itself keeps costing more CPU time than allowed, shrink its own LOD / entity work (never the render resolution).
  const float cap = mGov.update(mWorkMsEma, double(mCfg.general.workBudgetMs));
  if (cap != mSelfCap) {
    FL_LOGI("work budget {:.2f} ms: mod CPU time {:.2f} ms -> own quality cap {:.2f} (was {:.2f})", mCfg.general.workBudgetMs, mWorkMsEma, cap, mSelfCap);
    mSelfCap = cap; mAdaptive.setSelfCap(cap);
  }
}

std::string AmpereLiteRenderer::statusLine() const {
  auto s = const_cast<AmpereLiteLODRenderer&>(mLod).stats(); auto cs = const_cast<WorldLODCache&>(mCache).stats();
  return fmt::format("frame {} avg {:.1f}ms p95 {:.1f}ms q={:.2f} lodScale={:.2f} | LOD meshes {} tris {} pool {}/{} MB evict {} cand {} | cache cols {} ({} KB) | svt {} | power cap {:.2f} | {} work {:.2f}ms chunkEvents {}",
                     mFrame, mAdaptive.averageMs(), mAdaptive.p95Ms(), mAdaptive.level(), mQuality.lodDistanceScale.load(), s.residentMeshes, s.trianglesResident,
                     s.bytesUsed >> 20, s.bytesBudget >> 20, s.evictions, s.candidates, cs.columns, cs.compressedBytes >> 10, s.svtTiles, mPower.qualityCap, mActive.load() ? "ACTIVE" : "idle", mWorkMsEma, mChunkEvents.load());
}

}  // namespace fl
