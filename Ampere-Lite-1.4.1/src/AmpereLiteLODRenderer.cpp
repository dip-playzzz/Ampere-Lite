// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "AmpereLiteLODRenderer.hpp"
#include "HZBOcclusionCuller.hpp"
#include <algorithm>

namespace fl {

// ------------------------------------------------------------------ allocator
bool FreeList::alloc(uint32_t n, uint32_t& off) {
  for (size_t i = 0; i < mFree.size(); ++i) {
    if (mFree[i].len < n) continue;
    off = mFree[i].off; mFree[i].off += n; mFree[i].len -= n;
    if (!mFree[i].len) mFree.erase(mFree.begin() + long(i));
    mUsed += n; return true;
  }
  return false;
}
void FreeList::free(uint32_t off, uint32_t n) {
  if (!n) return;
  auto it = std::lower_bound(mFree.begin(), mFree.end(), off, [](const Span& s, uint32_t o) { return s.off < o; });
  it = mFree.insert(it, {off, n});
  auto next = it + 1;
  if (next != mFree.end() && it->off + it->len == next->off) { it->len += next->len; mFree.erase(next); }
  if (it != mFree.begin()) { auto prev = it - 1; if (prev->off + prev->len == it->off) { prev->len += it->len; mFree.erase(it); } }
  mUsed -= n;
}

// ------------------------------------------------------------------ shaders
static const char* kVS = R"(#version 310 es
precision highp float; precision highp int;
layout(location = 0) in vec4 aPos; layout(location = 1) in vec4 aCol; layout(location = 2) in vec2 aUv; layout(location = 3) in vec2 aAux;
uniform mat4 uViewProj; uniform vec3 uOrigin; uniform vec2 uBias; uniform float uBiasSign;
uniform vec4 uTile;   // xy = atlas origin px, zw = chunk offset in tile (blocks); w<0 => no tile
uniform float uAtlas;
out vec4 vCol; out vec2 vTex; out float vDist; out float vProv; out float vShade; out float vTiled; out vec2 vUv;
invariant gl_Position;
void main() {
  vec3 p = aPos.xyz + uOrigin;
  vec4 c = uViewProj * vec4(p, 1.0);
  float d = length(p);
  float elev = abs(p.y) / max(d, 1.0);                          // grazing view of horizontal faces => larger bias
  float bias = (uBias.x + uBias.y * d) * (1.0 + 2.0 * (1.0 - elev));
  c.z += uBiasSign * bias * c.w;                                // push LOD behind vanilla terrain (z-fight guard)
  gl_Position = c;
  vCol = aCol; vDist = d; vProv = aAux.x; vShade = aAux.y; vUv = aUv;
  vTiled = uTile.w >= 0.0 ? 1.0 : 0.0;
  vec2 wb = vec2(uTile.z, abs(uTile.w)) + aPos.xz;               // blocks inside the tile
  vTex = (uTile.xy + clamp(wb * 0.25, vec2(0.5), vec2(63.5))) / uAtlas;
}
)";

static const char* kFS = R"(#version 310 es
precision highp float; precision mediump sampler2D;
in vec4 vCol; in vec2 vTex; in float vDist; in float vProv; in float vShade; in float vTiled; in vec2 vUv;
uniform sampler2D uAtlasTex; uniform float uFade; uniform int uInvert; uniform float uEdge;
uniform vec3 uFogColor; uniform vec2 uFog; uniform int uTint;
out vec4 oColor;
float bayer(ivec2 p) {
  const float M[16] = float[16](0.0,8.0,2.0,10.0, 12.0,4.0,14.0,6.0, 3.0,11.0,1.0,9.0, 15.0,7.0,13.0,5.0);
  return (M[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0;
}
void main() {
  float b = bayer(ivec2(gl_FragCoord.xy));
  float keepNew = uFade;                                       // cross-fade: new keeps b < fade, old keeps b >= fade
  if (uInvert == 0 ? (b >= keepNew) : (b < keepNew)) discard;
  if (b >= uEdge) discard;                                      // ring edge / real-chunk handover dissolve
  vec3 col = vCol.rgb;
  if (vTiled > 0.5) col = texture(uAtlasTex, vTex).rgb * vShade;
  if (vProv > 0.5 && uTint != 0) col = mix(col, vec3(dot(col, vec3(0.33))) * vec3(0.8, 0.9, 1.1), 0.35);   // provisional look
  float f = smoothstep(uFog.x, uFog.y, vDist);
  oColor = vec4(mix(col, uFogColor, f), 1.0);
}
)";

static const char* kFSDepth = R"(#version 310 es
precision highp float;
in vec4 vCol; in vec2 vTex; in float vDist; in float vProv; in float vShade; in float vTiled; in vec2 vUv;
uniform float uFade; uniform int uInvert; uniform float uEdge;
float bayer(ivec2 p) {
  const float M[16] = float[16](0.0,8.0,2.0,10.0, 12.0,4.0,14.0,6.0, 3.0,11.0,1.0,9.0, 15.0,7.0,13.0,5.0);
  return (M[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0;
}
void main() {
  float b = bayer(ivec2(gl_FragCoord.xy));
  if (uInvert == 0 ? (b >= uFade) : (b < uFade)) discard;
  if (b >= uEdge) discard;
}
)";

// ------------------------------------------------------------------ lifecycle
bool AmpereLiteLODRenderer::init(const AmpereLiteConfig& cfg) {
  auto& g = gl::api();
  mCfg = cfg;
  if (!gl::ok() || !g.hasIndirect) { FL_LOGW("LOD renderer needs OpenGL ES 3.1 (indirect draws); disabled"); return false; }
  if (!mColor.compile(kVS, kFS) || !mDepth.compile(kVS, kFSDepth)) return false;
  size_t pool = size_t(std::max(32, mQuality.vramPoolMB.load() > 0 ? mQuality.vramPoolMB.load() : cfg.lod.vramPoolMB)) << 20;
  size_t vbytes = pool / 100 * 84, ibytes = pool - vbytes;       // 64 B of vertices + 12 B of indices per quad
  // Bind OUR vertex array before creating the index buffer: GL_ELEMENT_ARRAY_BUFFER is per-VAO state, so creating it while the
  // game's VAO is bound would silently replace the game's index buffer.
  g.glGenVertexArrays(1, &mVao); g.glBindVertexArray(mVao);
  while (true) {
    while (g.glGetError() != GL_NO_ERROR) {}
    mVbo.create(GL_ARRAY_BUFFER, vbytes, nullptr, GL_DYNAMIC_DRAW); mIbo.create(GL_ELEMENT_ARRAY_BUFFER, ibytes, nullptr, GL_DYNAMIC_DRAW);
    if (g.glGetError() != GL_OUT_OF_MEMORY || vbytes < (16u << 20)) break;
    vbytes /= 2; ibytes /= 2; FL_LOGW("LOD pool: out of memory, retrying with {} MB", (vbytes + ibytes) >> 20);
  }
  mVFree.reset(uint32_t(vbytes / sizeof(LODVertex))); mIFree.reset(uint32_t(ibytes / 2)); mBudgetBytes = vbytes + ibytes;
  g.glBindBuffer(GL_ARRAY_BUFFER, mVbo.id); g.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mIbo.id);
  g.glVertexAttribPointer(0, 4, GL_HALF_FLOAT, GL_FALSE, sizeof(LODVertex), reinterpret_cast<void*>(0));
  g.glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(LODVertex), reinterpret_cast<void*>(8));
  g.glVertexAttribPointer(2, 2, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(LODVertex), reinterpret_cast<void*>(12));
  g.glVertexAttribPointer(3, 2, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(LODVertex), reinterpret_cast<void*>(14));
  for (int i = 0; i < 4; ++i) g.glEnableVertexAttribArray(GLuint(i));
  g.glBindVertexArray(0);
  mCpuCmds.create(GL_DRAW_INDIRECT_BUFFER, 4096 * sizeof(DrawElementsIndirectCmd), nullptr, GL_DYNAMIC_DRAW);
  mReady = true;
  FL_LOGI("LOD renderer ready: pool {} MB", mBudgetBytes >> 20);
  return true;
}

void AmpereLiteLODRenderer::shutdown() {
  auto& g = gl::api();
  if (gl::ok() && mVao) g.glDeleteVertexArrays(1, &mVao);
  mVao = 0; mVbo.destroy(); mIbo.destroy(); mCpuCmds.destroy(); mColor.destroy(); mDepth.destroy();
  mEntries.clear(); mReady = false;
}

int AmpereLiteLODRenderer::levelForDistance(float band, const LodConfig& c, float scale, int prev) {
  const float b1 = c.lod1Chunks * scale, b2 = c.lod2Chunks * scale, b3 = c.lod3Chunks * scale, h = 0.5f;   // hysteresis
  auto base = [&](float x) { return x < b1 ? 0 : x < b2 ? 1 : x < b3 ? 2 : 3; };
  int lv = base(band);
  if (prev >= 0 && prev != lv) {                                    // keep previous level inside the hysteresis band
    float edges[3] = {b1, b2, b3};
    if (prev < lv) { if (band < edges[prev] + h) lv = prev; } else { if (band > edges[lv] - h) lv = prev; }
  }
  return std::clamp(lv, 0, std::max(0, c.levelCount - 1));
}

void AmpereLiteLODRenderer::onColumnReady(int cx, int cz, bool) {
  std::lock_guard<std::mutex> l(mDirtyMutex); mDirty.push_back(chunkKey(cx, cz));
}

// ------------------------------------------------------------------ memory
void AmpereLiteLODRenderer::freeSlot(Slot& s) {
  if (!s.valid) return;
  mVFree.free(s.vOff, s.vCount); mIFree.free(s.iOff, s.iCount); s = {};
}

void AmpereLiteLODRenderer::evictOne(uint64_t protect, bool& ok) {
  Entry* victim = nullptr; float bestScore = -1;
  for (auto& [k, e] : mEntries) {
    if (!e.cur.valid && !e.prev.valid) continue;
    if (e.lastUsed >= protect) continue;                            // used this frame: never evict
    float score = float(protect - e.lastUsed) * 1000.f + e.dist;     // least recently used, then farthest
    if (score > bestScore) { bestScore = score; victim = &e; }
  }
  ok = victim != nullptr;
  if (!victim) return;
  freeSlot(victim->cur); freeSlot(victim->prev); victim->curLevel = victim->prevLevel = -1; ++mEvictions;
}

bool AmpereLiteLODRenderer::allocSlot(Slot& s, uint32_t verts, uint32_t idx, uint64_t, uint64_t protect) {
  for (int attempt = 0; attempt < 64; ++attempt) {
    size_t used = size_t(mVFree.used()) * sizeof(LODVertex) + size_t(mIFree.used()) * 2;
    bool overBudget = used + size_t(verts) * sizeof(LODVertex) + size_t(idx) * 2 > mBudgetBytes;
    uint32_t vo = 0, io = 0;
    if (!overBudget && mVFree.alloc(verts, vo)) {
      if (mIFree.alloc(idx, io)) { s = {vo, verts, io, idx, true}; return true; }
      mVFree.free(vo, verts);
    }
    bool ok = false; evictOne(protect, ok);
    if (!ok) return false;
  }
  return false;
}

void AmpereLiteLODRenderer::flushBudget() {
  size_t used = size_t(mVFree.used()) * sizeof(LODVertex) + size_t(mIFree.used()) * 2;
  while (used > mBudgetBytes) {
    bool ok = false; evictOne(mFrame + 1, ok); if (!ok) break;
    used = size_t(mVFree.used()) * sizeof(LODVertex) + size_t(mIFree.used()) * 2;
  }
}

// ------------------------------------------------------------------ selection / builds
void AmpereLiteLODRenderer::scheduleBuild(Entry& e, int level) {
  if (e.buildingLevel == level && e.wantedVersion == e.version) return;
  e.buildingLevel = level; e.version = e.wantedVersion; ++mBuilding;
  uint64_t key = e.key; uint32_t ver = e.version; LODMeshOptions opt;
  mJobs.submit([this, key, level, ver, opt] {
    LODColumn col; int cx = keyX(key), cz = keyZ(key);
    if (mCache.get(cx, cz, col)) {
      Ready r{key, level, ver, LODMeshBuilder::build(col, level, opt)};
      std::lock_guard<std::mutex> l(mReadyMutex); mReadyQueue.push_back(std::move(r));
    } else { std::lock_guard<std::mutex> l(mReadyMutex); mReadyQueue.push_back(Ready{key, -1, ver, {}}); }
    --mBuilding;
  }, JobPriority::Lowest);
}

void AmpereLiteLODRenderer::scanGrid(const FrameView& v, const AmpereLiteConfig& cfg) {
  const int ccx = floorDiv(int(std::floor(v.camPos.x)), 16), ccz = floorDiv(int(std::floor(v.camPos.z)), 16);
  const float scale = mQuality.lodDistanceScale.load();
  const int R = std::max(2, int(std::ceil(float(cfg.lod.distanceChunks) * scale)));
  int budget = 768;
  if (mMissing.size() > 50000) mMissing.clear();                    // grows while travelling; entries are cheap to recompute
  for (int dz = -R; dz <= R && budget > 0; ++dz) for (int dx = -R; dx <= R && budget > 0; ++dx) {
    if (dx * dx + dz * dz > R * R) continue;
    uint64_t k = chunkKey(ccx + dx, ccz + dz);
    if (mEntries.count(k)) continue;
    auto m = mMissing.find(k); if (m != mMissing.end() && v.frame < m->second + 90) continue;
    --budget;
    if (!mCache.has(ccx + dx, ccz + dz)) { mMissing[k] = v.frame; continue; }
    mMissing.erase(k);
    Entry e; e.key = k; e.cx = ccx + dx; e.cz = ccz + dz;
    if (!mFreeIds.empty()) { e.id = mFreeIds.back(); mFreeIds.pop_back(); } else e.id = mNextId++;
    mEntries.emplace(k, std::move(e));
  }
}

void AmpereLiteLODRenderer::uploadReady(uint64_t frame, size_t budget) {
  auto& g = gl::api(); size_t uploaded = 0;
  g.glBindVertexArray(mVao);                                        // index uploads must target OUR vertex array, never the game's
  while (uploaded < budget) {
    Ready r;
    { std::lock_guard<std::mutex> l(mReadyMutex); if (mReadyQueue.empty()) break; r = std::move(mReadyQueue.front()); mReadyQueue.pop_front(); }
    auto it = mEntries.find(r.key); if (it == mEntries.end()) continue;
    Entry& e = it->second; if (e.buildingLevel == r.level || r.level < 0) e.buildingLevel = -1;
    if (r.level < 0 || r.version != e.version) continue;
    if (r.mesh.empty()) { e.emptyVersion = r.version; continue; }   // nothing to draw: remember it so update() does not rebuild every frame
    const LODMesh& m = r.mesh; Slot s;
    if (!allocSlot(s, uint32_t(m.vertices.size()), uint32_t(m.indices.size()), frame, frame)) continue;   // pool exhausted: retry later
    g.glBindBuffer(GL_ARRAY_BUFFER, mVbo.id); g.glBufferSubData(GL_ARRAY_BUFFER, GLintptr(size_t(s.vOff) * sizeof(LODVertex)), GLsizeiptr(m.vertices.size() * sizeof(LODVertex)), m.vertices.data());
    g.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mIbo.id); g.glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, GLintptr(size_t(s.iOff) * 2), GLsizeiptr(m.indices.size() * 2), m.indices.data());
    uploaded += m.bytes();
    if (e.cur.valid) {                                              // start a cross-fade old -> new
      freeSlot(e.prev); e.prev = e.cur; e.prevLevel = e.curLevel; e.prevY0 = e.y0; e.prevY1 = e.y1;
      e.transitionFrames = 1;
    }
    e.cur = s; e.curLevel = r.level; e.curProv = m.provisional; e.y0 = m.localMin.y + kWorldMinY; e.y1 = m.localMax.y + kWorldMinY;
  }
}

// ------------------------------------------------------------------ per-frame update
void AmpereLiteLODRenderer::update(const FrameView& v, const HZBOcclusionCuller* hzb) {
  if (!mReady) return;
  AmpereLiteConfig cfg; { std::lock_guard<std::mutex> l(mCfgMutex); cfg = mCfg; }
  mFrame = v.frame; mCamForDraw = v.camPos; mDraws.clear(); mVisibleKeys.clear(); mVisibleY.clear();
  mBudgetBytes = std::min<size_t>(mBudgetBytes, size_t(1) << 40);
  { size_t want = size_t(std::max(16, mQuality.vramPoolMB.load())) << 20;
    size_t cap = size_t(mVFree.capacity()) * sizeof(LODVertex) + size_t(mIFree.capacity()) * 2;
    mBudgetBytes = std::min(want, cap); }
  flushBudget();

  { std::vector<uint64_t> dirty; { std::lock_guard<std::mutex> l(mDirtyMutex); dirty.swap(mDirty); }
    for (auto k : dirty) {
      mMissing.erase(k); auto it = mEntries.find(k);
      if (it != mEntries.end()) ++it->second.wantedVersion;        // new data: rebuild (provisional -> real swap)
    } }

  const int ccx = floorDiv(int(std::floor(v.camPos.x)), 16), ccz = floorDiv(int(std::floor(v.camPos.z)), 16);
  if (ccx != mLastCx || ccz != mLastCz || v.frame - mLastScan > 30) { scanGrid(v, cfg); mLastCx = ccx; mLastCz = ccz; mLastScan = v.frame; }

  const float scale = mQuality.lodDistanceScale.load();
  const float outer = float(cfg.lod.distanceChunks) * scale;
  const float vanilla = float(cfg.lod.vanillaDistanceChunks > 0 ? cfg.lod.vanillaDistanceChunks : v.vanillaRadiusChunks);
  const float innerFade = std::max(1.0f, cfg.lod.fadeWidth * 8.f);
  std::vector<CullCandidate> cands; std::vector<uint32_t> ids; std::vector<Draw> draws;
  auto& temporal = mCull.temporal();

  for (auto it = mEntries.begin(); it != mEntries.end();) {
    Entry& e = it->second;
    float dx = (float(e.cx) + 0.5f) - v.camPos.x / 16.f, dz = (float(e.cz) + 0.5f) - v.camPos.z / 16.f;
    e.dist = std::sqrt(dx * dx + dz * dz);
    if (e.dist > outer + 2.f) { freeSlot(e.cur); freeSlot(e.prev); mFreeIds.push_back(e.id); it = mEntries.erase(it); continue; }
    ++it;
    bool real = v.isRealChunkLoaded ? v.isRealChunkLoaded(e.cx, e.cz) : false;
    bool wantDraw = (e.dist > vanilla - 0.5f) || (cfg.distantGeneration.enabled && !real);
    // Real chunk takes over: dissolve the LOD out (no pop), keep it resident for a few frames.
    if (real && e.dist <= vanilla + 1.f) e.realFade = std::min(1.f, e.realFade + 0.08f); else e.realFade = std::max(0.f, e.realFade - 0.08f);
    if (!wantDraw || e.realFade >= 1.f) continue;
    if (e.dist > outer) continue;

    int want = levelForDistance(std::max(0.f, e.dist - vanilla), cfg.lod, scale, e.curLevel);
    bool newBuild = ((e.curLevel != want) || e.wantedVersion != e.version) && e.emptyVersion != e.wantedVersion;
    if (newBuild && e.buildingLevel < 0 && mBuilding.load() < 32) scheduleBuild(e, want);
    if (!e.cur.valid) continue;
    e.lastUsed = v.frame;
    if (v.likelyVisible && !v.likelyVisible(e.cx, e.cz)) continue;   // hidden for 2+ query results (speculative otherwise)
    mVisibleKeys.push_back(e.key); mVisibleY.push_back({e.y0, e.y1});

    float edge = 1.f - e.realFade;
    if (e.dist < vanilla + innerFade && !(cfg.distantGeneration.enabled && !real)) edge = std::min(edge, std::clamp((e.dist - (vanilla - 0.5f)) / innerFade, 0.f, 1.f));
    float fade = 1.f;
    if (e.prev.valid) {
      fade = std::min(1.f, float(e.transitionFrames) / (cfg.lod.fadeWidth > 0.01f ? 14.f : 1.f));
      if (++e.transitionFrames > 16) { freeSlot(e.prev); e.prevLevel = -1; e.transitionFrames = 0; fade = 1.f; }
    }
    auto svt = mSvt.enabled() ? mSvt.lookup(e.cx, e.cz) : SparseVirtualTextureManager::Binding{};
    auto add = [&](const Slot& s, bool prev, float y0, float y1, float f, int invert) {
      if (!s.valid) return;
      CullCandidate c{};
      c.mn[0] = float(e.cx * 16) - v.camPos.x; c.mn[1] = y0 - v.camPos.y; c.mn[2] = float(e.cz * 16) - v.camPos.z;
      c.mx[0] = c.mn[0] + 16.f; c.mx[1] = y1 - v.camPos.y; c.mx[2] = c.mn[2] + 16.f;
      c.indexCount = s.iCount; c.firstIndex = s.iOff; c.baseVertex = int32_t(s.vOff);
      uint32_t id = e.id * 2 + (prev ? 1u : 0u); c.flags = temporal.flagsFor(id);
      cands.push_back(c); ids.push_back(id);
      Draw d{e.id, prev, {c.mn[0], float(kWorldMinY) - v.camPos.y, c.mn[2]}, f, invert, edge, svt}; draws.push_back(d);
    };
    add(e.cur, false, e.y0, e.y1, fade, 0);
    if (e.prev.valid) add(e.prev, true, e.prevY0, e.prevY1, fade, 1);
  }

  uploadReady(v.frame, 3u << 20);                                   // upload budget: ~3 MB per frame
  mCandidates = cands.size();

  // front-to-back (maximises Early-Z on TBDR) ------------------------------------------------------
  std::vector<uint32_t> perm(cands.size()); for (size_t i = 0; i < perm.size(); ++i) perm[i] = uint32_t(i);
  if (cfg.culling.frontToBackSort) perm = GPUCullingPipeline::sortFrontToBack(cands);
  std::vector<CullCandidate> sc(cands.size()); std::vector<uint32_t> sid(cands.size()); mDraws.resize(cands.size());
  for (size_t i = 0; i < perm.size(); ++i) { sc[i] = cands[perm[i]]; sid[i] = ids[perm[i]]; mDraws[i] = draws[perm[i]]; }

  CullFrameParams p; p.viewProj = v.viewProjRelative(); p.width = v.width; p.height = v.height; p.reverseZ = v.reverseZ;
  p.frustum = cfg.culling.frustum; p.maxDistance = outer * 16.f * 1.5f;
  if (hzb && hzb->ready() && cfg.culling.hzb) { p.useHZB = true; p.hzbViewProj = hzb->builtViewProjRel(); p.hzbShift[0] = v.camPos.x - hzb->builtCam().x; p.hzbShift[1] = v.camPos.y - hzb->builtCam().y; p.hzbShift[2] = v.camPos.z - hzb->builtCam().z; p.hzbTex = hzb->pyramidTexture(); p.hzbLevels = hzb->levels(); p.hzbW = hzb->width(); p.hzbH = hzb->height(); }
  mUsedGpuCull = cfg.culling.gpuDriven && mCull.ready();
  if (mUsedGpuCull) mCull.submit(sc, sid, p);
  else if (!sc.empty()) {                                           // CPU fallback: frustum only
    std::vector<DrawElementsIndirectCmd> cmds; GPUCullingPipeline::cullCPU(sc, Frustum::fromViewProj(p.viewProj), cmds);
    size_t bytes = cmds.size() * sizeof(DrawElementsIndirectCmd);
    if (mCpuCmds.size < bytes) mCpuCmds.create(GL_DRAW_INDIRECT_BUFFER, bytes * 2, nullptr, GL_DYNAMIC_DRAW);
    mCpuCmds.update(0, cmds.data(), bytes);
  }
  if (mSvt.enabled()) { mSvt.request(mVisibleKeys, ccx, ccz, v.frame); mSvt.update(v.frame); }
}

// ------------------------------------------------------------------ drawing
void AmpereLiteLODRenderer::drawPass(const FrameView& v, bool depthOnly, bool depthEqual) {
  auto& g = gl::api();
  if (!mReady || mDraws.empty()) return;
  gl::Program& prog = depthOnly ? mDepth : mColor;
  AmpereLiteConfig cfg; { std::lock_guard<std::mutex> l(mCfgMutex); cfg = mCfg; }
  g.glUseProgram(prog.id); g.glBindVertexArray(mVao);
  g.glBindBuffer(GL_DRAW_INDIRECT_BUFFER, mUsedGpuCull ? mCull.commandBuffer() : mCpuCmds.id);
  g.glUniformMatrix4fv(prog.u("uViewProj"), 1, GL_FALSE, v.viewProjRelative().data());
  const float outerBlocks = float(cfg.lod.distanceChunks) * mQuality.lodDistanceScale.load() * 16.f;
  g.glUniform2f(prog.u("uBias"), cfg.lod.dynamicDepthBias ? 2.0e-5f : 0.f, cfg.lod.dynamicDepthBias ? 4.0e-8f * 16.f : 0.f);
  g.glUniform1f(prog.u("uBiasSign"), v.reverseZ ? -1.f : 1.f);
  GLint uOrigin = prog.u("uOrigin"), uFade = prog.u("uFade"), uInv = prog.u("uInvert"), uEdge = prog.u("uEdge"), uTile = prog.u("uTile");
  if (!depthOnly) {
    g.glUniform3f(prog.u("uFogColor"), v.fogColor[0], v.fogColor[1], v.fogColor[2]);
    g.glUniform2f(prog.u("uFog"), outerBlocks * 0.6f, outerBlocks * 0.98f);
    g.glUniform1i(prog.u("uTint"), cfg.distantGeneration.tintProvisional ? 1 : 0);
    g.glUniform1f(prog.u("uAtlas"), mSvt.enabled() ? float(mSvt.atlasWidth()) : 1.f);
    if (mSvt.enabled()) { g.glActiveTexture(GL_TEXTURE4); g.glBindTexture(GL_TEXTURE_2D, mSvt.atlas()); g.glUniform1i(prog.u("uAtlasTex"), 4); }
  } else g.glUniform1f(prog.u("uAtlas"), 1.f);
  g.glEnable(GL_DEPTH_TEST); g.glDepthFunc(depthEqual ? GL_EQUAL : (v.reverseZ ? GL_GREATER : GL_LESS));
  g.glEnable(GL_CULL_FACE); g.glCullFace(GL_BACK); g.glFrontFace(GL_CCW);
  for (size_t i = 0; i < mDraws.size(); ++i) {
    const Draw& d = mDraws[i];
    g.glUniform3f(uOrigin, d.origin[0], d.origin[1], d.origin[2]);
    g.glUniform1f(uFade, d.fade); g.glUniform1i(uInv, d.invert); g.glUniform1f(uEdge, d.edge);
    if (uTile >= 0) g.glUniform4f(uTile, d.tile.originPx[0], d.tile.originPx[1], d.tile.chunkOffsetBlocks[0], d.tile.resident ? d.tile.chunkOffsetBlocks[1] : -1.f);
    g.glDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_SHORT, reinterpret_cast<const void*>(i * sizeof(DrawElementsIndirectCmd)));
  }
  g.glBindVertexArray(0); g.glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
}

void AmpereLiteLODRenderer::prefetch(const std::vector<uint64_t>& keys, const FrameView& v) {
  if (!mReady) return;
  AmpereLiteConfig cfg; { std::lock_guard<std::mutex> l(mCfgMutex); cfg = mCfg; }
  for (auto k : keys) {
    if (mBuilding.load() >= 32) break;
    int cx = keyX(k), cz = keyZ(k);
    auto it = mEntries.find(k);
    if (it == mEntries.end()) {
      if (!mCache.has(cx, cz)) continue;
      Entry e; e.key = k; e.cx = cx; e.cz = cz; e.lastUsed = v.frame;
      if (!mFreeIds.empty()) { e.id = mFreeIds.back(); mFreeIds.pop_back(); } else e.id = mNextId++;
      it = mEntries.emplace(k, std::move(e)).first;
    }
    Entry& e = it->second;
    if (!e.cur.valid && e.buildingLevel < 0) {
      float dx = (float(cx) + 0.5f) - v.camPos.x / 16.f, dz = (float(cz) + 0.5f) - v.camPos.z / 16.f;
      float band = std::max(0.f, std::sqrt(dx * dx + dz * dz) - float(cfg.lod.vanillaDistanceChunks));
      scheduleBuild(e, levelForDistance(band, cfg.lod, mQuality.lodDistanceScale.load(), -1));
    }
  }
}

void AmpereLiteLODRenderer::drawDepth(const FrameView& v) { drawPass(v, true, false); }
void AmpereLiteLODRenderer::drawColor(const FrameView& v, bool depthEqual) { drawPass(v, false, depthEqual); }

AmpereLiteLODRenderer::Stats AmpereLiteLODRenderer::stats() const {
  Stats s; s.bytesUsed = size_t(mVFree.used()) * sizeof(LODVertex) + size_t(mIFree.used()) * 2; s.bytesBudget = mBudgetBytes;
  for (auto& [k, e] : mEntries) { s.residentMeshes += e.cur.valid; s.trianglesResident += e.cur.iCount / 3; }
  s.candidates = mCandidates; s.pendingBuilds = mBuilding.load(); s.evictions = mEvictions; s.svtTiles = mSvt.residentTiles();
  return s;
}

}  // namespace fl
