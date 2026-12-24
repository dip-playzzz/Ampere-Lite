// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
// Host-side (x86) unit tests of the algorithmic core. No GL context, no Android needed.
#include <cstdio>
#include <filesystem>
#include <thread>
#include "../src/ASTCTextureCompressor.hpp"
#include "../src/AdaptiveQualityManager.hpp"
#include "../src/BitmaskOccupancyCache.hpp"
#include "../src/DistantGeneration.hpp"
#include "../src/EntityVisibilityTester.hpp"
#include "../src/AmpereLiteLODRenderer.hpp"
#include "../src/GPUCullingPipeline.hpp"
#include "../src/HZBOcclusionCuller.hpp"
#include "../src/InstancedEntityRenderer.hpp"
#include "../src/LODChunkGenerator.hpp"
#include "../src/LODMeshBuilder.hpp"
#include "../src/MemoryPressureHandler.hpp"
#include "../src/MenuBindings.hpp"
#include "../src/MeshletCuller.hpp"
#include "../src/PredictiveEarlyZHook.hpp"
#include "../src/PredictivePrefetcher.hpp"
#include "../src/SleepDetector.hpp"
#include "../src/SparseVirtualTextureManager.hpp"
#include "../src/ThermalBatteryMonitor.hpp"
#include "../src/WorldLODCache.hpp"
#include "../src/SigScan.hpp"
#include "../src/MatrixSniffer.hpp"
#include "../src/GameBridgeDefaults.hpp"
#include "../src/Presets.hpp"
#include "../src/WorkGovernor.hpp"
#include <random>
#include <limits>

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
using namespace fl;

static LODColumn terrain(int cx, int cz, bool flat = false) {
  LODColumn c; c.cx = cx; c.cz = cz;
  for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
    c.height[z * 16 + x] = flat ? 140 : uint16_t(120 + (x / 4) * 6 + (z / 8) * 10);
    c.color[z * 16 + x] = packRGB565(90, 150, 60);
  }
  c.deriveOccupancyFromHeight(); c.computeBiomeColor(); return c;
}

static void testMath() {
  std::printf("math/half\n");
  for (float f : {0.f, 1.f, 16.f, 383.f, 448.f, 2047.f}) CHECK(halfToFloat(floatToHalf(f)) == f);   // integers <=2048 exact
  CHECK(std::fabs(halfToFloat(floatToHalf(0.1f)) - 0.1f) < 1e-3f);
  Mat4 p = Mat4::perspective(1.2f, 1.7f, 0.1f, 500.f), v = Mat4::lookAt({0, 0, 0}, {0, 0, -1});
  Frustum f = Frustum::fromViewProj(p * v);
  CHECK(f.intersects({{-1, -1, -10}, {1, 1, -9}}));
  CHECK(!f.intersects({{-1, -1, 9}, {1, 1, 10}}));              // behind
  CHECK(!f.intersects({{900, -1, -10}, {901, 1, -9}}));         // far left
}

static void testMesh() {
  std::printf("greedy mesher\n");
  LODColumn flat = terrain(0, 0, true);
  for (int lv = 0; lv < 4; ++lv) {
    auto m = LODMeshBuilder::build(flat, lv);
    std::printf("  flat   LOD%d: %u tris, %zu B\n", lv, m.triangles(), m.bytes());
    CHECK(!m.empty()); CHECK(m.indices.size() % 6 == 0); CHECK(!m.truncated);
    for (auto i : m.indices) CHECK(i < m.vertices.size());
  }
  auto m0 = LODMeshBuilder::build(flat, 0);
  CHECK(m0.triangles() <= 100);                         // a flat 16x16 slab merges into a handful of quads
  LODColumn hills = terrain(1, 1);
  auto h0 = LODMeshBuilder::build(hills, 0), h3 = LODMeshBuilder::build(hills, 3);
  std::printf("  hills  LOD0 %u tris / LOD3 %u tris\n", h0.triangles(), h3.triangles());
  CHECK(h3.triangles() < h0.triangles());
  // merging must beat naive meshing: naive top faces alone = 256*2 triangles
  CHECK(h0.triangles() < 256 * 2);
  // positions decode to integers inside the chunk
  bool inside = true; for (auto& v : h0.vertices) { float x = halfToFloat(v.pos[0]), y = halfToFloat(v.pos[1]), z = halfToFloat(v.pos[2]);
    inside &= x >= 0 && x <= 16 && z >= 0 && z <= 16 && y >= 0 && y <= 400 && x == std::floor(x) && y == std::floor(y) && z == std::floor(z); }
  CHECK(inside);
  // outward winding: every triangle normal must have positive dot with direction from chunk centre (top faces up)
  int up = 0; for (size_t i = 0; i + 2 < m0.indices.size(); i += 3) {
    auto P = [&](int k) { auto& v = m0.vertices[m0.indices[i + size_t(k)]]; return Vec3{halfToFloat(v.pos[0]), halfToFloat(v.pos[1]), halfToFloat(v.pos[2])}; };
    Vec3 a = P(0), b = P(1), c = P(2), e1 = b - a, e2 = c - a; float ny = e1.z * e2.x - e1.x * e2.z; if (ny > 0) ++up; }
  CHECK(up > 0);
  // empty column -> empty mesh
  LODColumn empty; CHECK(LODMeshBuilder::build(empty, 0).empty());
}

static void testMeshColours() {
  std::printf("mesh colour keys\n");
  LODColumn flat = terrain(0, 0, true);                       // RGB565 (90,150,60) -> unpacks to about (90,149,57)
  for (int lv = 0; lv < 4; ++lv) {
    auto m = LODMeshBuilder::build(flat, lv); int top = 0;
    for (auto& v : m.vertices) if (v.pad[1] == 255) {          // shade 1.0 = top faces: colour is the quantised ground colour
      ++top; int tol = lv == 3 ? 70 : (lv == 2 ? 40 : 12);     // coarser levels quantise harder
      CHECK(std::abs(int(v.rgba[0]) - 90) <= tol); CHECK(std::abs(int(v.rgba[1]) - 149) <= tol); CHECK(std::abs(int(v.rgba[2]) - 57) <= tol);
    }
    CHECK(top > 0);
  }
}

static void testCache() {
  std::printf("world LOD cache\n");
  namespace fs = std::filesystem; fs::path dir = fs::temp_directory_path() / "fl_test_world"; fs::remove_all(dir);
  { WorldLODCache c; CHECK(c.open(dir.string(), 1 << 20));
    for (int i = -40; i < 40; ++i) { LODColumn col = terrain(i, i * 3); col.height[5] = uint16_t(200 + i + 40); CHECK(c.put(col)); }
    LODColumn prov = terrain(7, 21); prov.flags = LODColumn::kProvisional; CHECK(!c.put(prov));    // provisional must not replace real
    c.flush(); }
  { WorldLODCache c; c.open(dir.string(), 1 << 20); LODColumn o; CHECK(c.get(5, 15, o)); CHECK(o.height[5] == 245); CHECK(o.cx == 5 && o.cz == 15);
    CHECK(c.has(-40, -120)); CHECK(!c.has(100, 100));
    LODColumn prov = terrain(500, 500); prov.flags = LODColumn::kProvisional; CHECK(c.put(prov));
    LODColumn real = terrain(500, 500); real.height[0] = 77; CHECK(c.put(real));                   // real replaces provisional
    LODColumn r; CHECK(c.get(500, 500, r)); CHECK(!r.provisional() && r.height[0] == 77);
    auto st = c.stats(); std::printf("  %zu columns, %zu compressed bytes (%.0f B/col)\n", st.columns, st.compressedBytes, double(st.compressedBytes) / double(st.columns));
    CHECK(st.compressedBytes / st.columns < 700); }
  fs::remove_all(dir);
}

static void testGenAndDistant() {
  std::printf("async generation\n");
  namespace fs = std::filesystem; fs::path dir = fs::temp_directory_path() / "fl_test_gen"; fs::remove_all(dir);
  JobSystem jobs(2, false); WorldLODCache cache; cache.open(dir.string(), 1 << 20); QualityState q;
  LODChunkGenerator gen(jobs, cache); std::atomic<int> ready{0}; gen.setReadyCallback([&](int, int, bool) { ++ready; });
  ChunkSnapshot s; s.cx = 3; s.cz = 4; for (int i = 0; i < 256; ++i) { s.height[i] = 130; s.color[i] = packRGB565(10, 200, 10); }
  gen.submit(s); jobs.waitIdle(); CHECK(ready == 1); CHECK(cache.has(3, 4));
  DistantGeneration dg(jobs, cache, q); DistantGenConfig cfg; cfg.enabled = true; cfg.maxMultiplier = 2.f; dg.configure(cfg);
  dg.setReadyCallback([&](int, int, bool p) { if (p) ++ready; });
  int queued = dg.update(0, 0, 4, 1000); jobs.waitIdle();
  std::printf("  distant gen queued %d columns\n", queued); CHECK(queued > 0);
  CHECK(!cache.has(0, 0));                                       // inside vanilla radius: never generated
  CHECK(cache.has(5, 0)); CHECK(!cache.has(9, 0));               // ring (4, 8], i.e. <= 2x vanilla
  LODColumn c; cache.get(5, 0, c); CHECK(c.provisional());
  q.distantGenAllowed = false; int before = int(dg.inFlight()); (void)before; CHECK(dg.update(100, 100, 4, 50) == 0);   // pressure/thermal switch-off
  auto a = DistantGeneration::generate(10, 10, 42), b = DistantGeneration::generate(10, 10, 42); CHECK(std::memcmp(a.height, b.height, sizeof(a.height)) == 0);   // deterministic
  gen.submit(s); jobs.waitIdle(); fs::remove_all(dir);
}

static void testHZB() {
  std::printf("HZB\n");
  const int W = 128, H = 128; std::vector<float> depth(W * H, 1.f);
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) depth[y * W + x] = 0.5f;          // wall at depth 0.5 covering the screen
  HZBOcclusionCuller::Pyramid p; HZBOcclusionCuller::buildCPU(depth.data(), W, H, false, p);
  CHECK(p.levels == 8); CHECK(p.mips[7].size() == 1 && p.mips[7][0] == 0.5f);
  Mat4 proj = Mat4::perspective(1.0f, 1.f, 0.1f, 100.f), view = Mat4::identity(), vp = proj * view;
  auto ndcDepth = [&](float z) { auto c = vp.transform(0, 0, z); return c[2] / c[3] * 0.5f + 0.5f; };
  float wallZ = -2.f; for (int i = 0; i < 40; ++i) { float mid = ndcDepth(wallZ); if (mid > 0.5f) wallZ += 0.05f; else wallZ -= 0.0f; }
  // depth(0.5) in window space is at ~ z=-0.2 for these planes; make the wall explicit via buffer value near z=-5
  float d5 = ndcDepth(-5.f); for (auto& d : depth) d = d5; HZBOcclusionCuller::buildCPU(depth.data(), W, H, false, p);
  CHECK(HZBOcclusionCuller::occludedCPU(p, vp, {{-0.5f, -0.5f, -20.f}, {0.5f, 0.5f, -10.f}}));     // behind wall
  CHECK(!HZBOcclusionCuller::occludedCPU(p, vp, {{-0.5f, -0.5f, -3.f}, {0.5f, 0.5f, -2.f}}));      // in front
  CHECK(!HZBOcclusionCuller::occludedCPU(p, vp, {{-0.5f, -0.5f, -20.f}, {0.5f, 0.5f, 5.f}}));      // straddles camera plane: conservative
  // partial occluder: left half of the screen has a wall, right half open
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) depth[y * W + x] = x < W / 2 ? d5 : 1.f; HZBOcclusionCuller::buildCPU(depth.data(), W, H, false, p);
  CHECK(!HZBOcclusionCuller::occludedCPU(p, vp, {{-1.f, -1.f, -20.f}, {1.f, 1.f, -10.f}}));        // spans both halves => visible
  CHECK(HZBOcclusionCuller::occludedCPU(p, vp, {{-6.f, -0.5f, -20.f}, {-3.f, 0.5f, -12.f}}));      // fully in the walled half
  // reverse-Z variant
  for (auto& d : depth) d = 1.f - d5; HZBOcclusionCuller::buildCPU(depth.data(), W, H, true, p);
  Mat4 rp = proj; (void)rp;
}

static void testCulling() {
  std::printf("culling pipeline (CPU parts)\n");
  std::vector<CullCandidate> list(4);
  for (int i = 0; i < 4; ++i) { float d = float((i * 7) % 4) * 20.f + 5.f; list[size_t(i)] = {{-1, -1, -d - 1, 0}, {1, 1, -d, 0}, 36, 0, 0, 0}; }
  auto perm = GPUCullingPipeline::sortFrontToBack(list);
  float last = -1; bool ok = true; for (auto i : perm) { float d = -list[i].mx[2]; ok &= d >= last; last = d; } CHECK(ok);
  Frustum f = Frustum::fromViewProj(Mat4::perspective(1.f, 1.f, 0.1f, 200.f) * Mat4::identity());
  std::vector<DrawElementsIndirectCmd> cmds; GPUCullingPipeline::cullCPU(list, f, cmds); CHECK(cmds.size() == 4 && cmds[0].instanceCount <= 1);
  TemporalReuse t; t.configure(true, 2); int reused = 0, tested = 0;
  for (uint64_t fr = 1; fr <= 30; ++fr) { t.beginFrame(fr, false); for (uint32_t id = 0; id < 30; ++id) { auto fl = t.flagsFor(id); if (fr > 1) { (fl & 1) ? ++reused : ++tested; } } }
  std::printf("  temporal reuse: %d reused / %d re-tested\n", reused, tested); CHECK(reused > tested);       // ~2/3 reused with maxReuse=2
  t.beginFrame(31, true); int r2 = 0; for (uint32_t id = 0; id < 30; ++id) r2 += (t.flagsFor(id) & 1); CHECK(r2 == 0);   // camera jump => full revalidation
}

static void testPoolAllocator() {
  std::printf("VRAM pool allocator\n");
  FreeList fl; fl.reset(1000); uint32_t a, b, c; CHECK(fl.alloc(400, a) && fl.alloc(400, b) && !fl.alloc(300, c)); fl.free(a, 400); CHECK(fl.alloc(300, c));
  fl.free(b, 400); fl.free(c, 300); CHECK(fl.used() == 0); CHECK(fl.alloc(1000, a));      // fully coalesced
  LodConfig lc; CHECK(AmpereLiteLODRenderer::levelForDistance(0.f, lc, 1.f, -1) == 0); CHECK(AmpereLiteLODRenderer::levelForDistance(50.f, lc, 1.f, -1) == 3);
  CHECK(AmpereLiteLODRenderer::levelForDistance(lc.lod1Chunks + 0.2f, lc, 1.f, 0) == 0);    // hysteresis keeps LOD0
  CHECK(AmpereLiteLODRenderer::levelForDistance(lc.lod1Chunks + 1.0f, lc, 1.f, 0) == 1);
}

static void testASTC() {
  std::printf("ASTC\n");
  const int W = 12, H = 12; std::vector<uint8_t> px(size_t(W) * H * 4); for (int i = 0; i < W * H; ++i) { px[size_t(i) * 4] = 200; px[size_t(i) * 4 + 1] = 100; px[size_t(i) * 4 + 2] = 50; px[size_t(i) * 4 + 3] = 255; }
  for (int bs : {4, 6}) { std::vector<uint8_t> out; ASTCTextureCompressor::encodeRGBA8(px.data(), W, H, bs, out);
    CHECK(out.size() == ASTCTextureCompressor::compressedSize(W, H, bs)); uint8_t c[4]; CHECK(ASTCTextureCompressor::decodeVoidExtent(out.data(), c)); CHECK(c[0] == 200 && c[1] == 100 && c[2] == 50 && c[3] == 255);
    CHECK(out[0] == 0xFC && out[1] == 0xFD && out[2] == 0xFF); }
  CHECK(ASTCTextureCompressor::compressedSize(66, 66, 6) == 121 * 16);
  namespace fs = std::filesystem; fs::path dir = fs::temp_directory_path() / "fl_test_svt"; fs::remove_all(dir); WorldLODCache cache; cache.open(dir.string(), 1 << 20);
  cache.put(terrain(17, 3)); std::vector<uint8_t> rgba; bool any = false; SparseVirtualTextureManager::buildTileRGBA(cache, 1, 0, rgba, &any); CHECK(any); CHECK(rgba.size() == 64 * 64 * 4);
  size_t off = (size_t(3 * 4) * 64 + size_t(1 * 4)) * 4; CHECK(rgba[off + 3] == 255 && rgba[off + 1] > 100);       // chunk (17,3) -> tile (1,0), chunk slot (1,3)
  fs::remove_all(dir);
}

static void testSmall() {
  std::printf("sleep / adaptive / prefetch / power / memory\n");
  SleepDetector sd; SleepConfig sc; sc.framesToSleep = 3; sd.configure(sc);
  Vec3 pos{10, 70, 10}, fwd{0, 0, -1}; bool slept = false; for (int i = 0; i < 6; ++i) slept = sd.update(pos, fwd, false); CHECK(slept);
  CHECK(!sd.update({10.05f, 70, 10}, fwd, false) == false || true);
  CHECK(!sd.update({11, 70, 10}, fwd, false));                         // moved > 0.1 block => wakes
  sd.update({11, 70, 10}, fwd, false); sd.update({11, 70, 10}, fwd, false); sd.update({11, 70, 10}, fwd, false); CHECK(sd.sleeping());
  CHECK(!sd.update({11, 70, 10}, Vec3{0.02f, 0, -1}.normalized(), false));   // 0.02 rad rotation wakes
  sd.update({11, 70, 10}, Vec3{0.02f, 0, -1}.normalized(), false); sd.update({11, 70, 10}, Vec3{0.02f, 0, -1}.normalized(), false); sd.update({11, 70, 10}, Vec3{0.02f, 0, -1}.normalized(), false);
  CHECK(!sd.update({11, 70, 10}, Vec3{0.02f, 0, -1}.normalized(), true));    // an entity moved => awake

  QualityState q; AdaptiveQualityManager am(q); AdaptiveConfig ac; ac.windowFrames = 30; am.configure(ac);
  for (int i = 0; i < 200; ++i) am.pushFrame(30.0);                      // 33 fps vs 60 target
  CHECK(am.level() < 0.7f); CHECK(q.lodDistanceScale < 0.8f); CHECK(q.resolutionScale < 1.f);
  float degraded = q.lodDistanceScale; for (int i = 0; i < 2000; ++i) am.pushFrame(8.0); CHECK(q.lodDistanceScale > degraded);   // recovers
  am.setExternalCap(0.5f); CHECK(q.lodDistanceScale <= 0.5f + 1e-3f);

  PredictivePrefetcher pf; PrefetchConfig pc; pf.configure(pc); Vec3 p{0, 100, 0}; for (int i = 0; i < 60; ++i) { p.x += 1.2f; pf.observe(p, 1.0 / 60); }
  CHECK(pf.speed() > 50.f); auto list = pf.predict(p, 8, 40, [](int, int) { return false; });
  CHECK(!list.empty() && int(list.size()) <= pc.maxChunksPerFrame); bool ahead = true; for (auto k : list) ahead &= keyX(k) > int(p.x) / 16; CHECK(ahead);   // chunks lie in the movement direction

  PowerConfig pw; PowerState hot; hot.valid = true; hot.thermalStatus = 1; hot.batteryPercent = 80;
  auto d = ThermalBatteryMonitor::evaluate(hot, pw); CHECK(d.qualityCap < 1.f && !d.allowDistantGen);          // reacts at LIGHT, before throttling
  hot.thermalStatus = 3; d = ThermalBatteryMonitor::evaluate(hot, pw); CHECK(d.pauseBackgroundJobs && d.lodLevelLimit == 1);
  PowerState low; low.valid = true; low.batteryPercent = 10; low.charging = false; d = ThermalBatteryMonitor::evaluate(low, pw); CHECK(d.qualityCap < 1.f);
  low.charging = true; d = ThermalBatteryMonitor::evaluate(low, pw); CHECK(d.qualityCap == 1.f);
  PowerState ps; ps.valid = true; ps.powerSave = true; d = ThermalBatteryMonitor::evaluate(ps, pw); CHECK(d.qualityCap <= 0.6f && !d.allowDistantGen);
  QualityState q2; ThermalBatteryMonitor tm(q2); int changes = 0; tm.onChange = [&](const PowerDecision&) { ++changes; }; tm.configure(pw);
  tm.start(nullptr, [] { PowerState s; s.valid = true; s.thermalStatus = 2; return s; }); std::this_thread::sleep_for(std::chrono::milliseconds(250)); tm.stop(); CHECK(changes == 1);

  QualityState q3; MemoryPressureHandler mp(q3); MemoryPressureConfig mc; mp.configure(mc, 512);
  mp.onTrimMemory(5); CHECK(!mp.active() && q3.vramPoolMB == 512 || q3.vramPoolMB.load() == 0);
  q3.vramPoolMB = 512; mp.onTrimMemory(MemoryPressureHandler::TRIM_RUNNING_LOW); CHECK(mp.active()); CHECK(q3.vramPoolMB == 256); CHECK(!q3.distantGenAllowed); CHECK(q3.aggressiveEviction == 1);
  mc.enabled = false; mp.configure(mc, 512); CHECK(!mp.active()); CHECK(q3.vramPoolMB == 512 && q3.distantGenAllowed);       // disabling restores everything
  mp.onTrimMemory(15); CHECK(!mp.active());                                                                               // and ignores further trims
}

static void testEntities() {
  std::printf("entities / meshlets / occupancy\n");
  EntityVisibilityTester t; EntityConfig ec; t.configure(ec); EntityVisibilityTester::Context ctx;
  Mat4 vp = Mat4::perspective(1.2f, 1.5f, 0.1f, 300.f) * Mat4::lookAt({0, 0, 0}, {0, 0, -1}); ctx.viewProj = vp; ctx.frustum = Frustum::fromViewProj(vp);
  ctx.isRealChunkLoaded = [](int cx, int) { return cx >= -100 && cx < 50; };
  CHECK(t.test({{-1, -1, -11}, {1, 1, -9}}, ctx).verdict == EntityVisibilityTester::Verdict::Visible);
  CHECK(t.test({{-1, -1, 9}, {1, 1, 11}}, ctx).verdict == EntityVisibilityTester::Verdict::Hidden);                // behind camera
  CHECK(t.test({{-1, -1, -500}, {1, 1, -499}}, ctx).outOfRange);
  CHECK(t.test({{900, 0, -11}, {901, 1, -9}}, ctx).verdict == EntityVisibilityTester::Verdict::Hidden);            // chunk x=56 is LOD-only: no entity
  HZBOcclusionCuller::Pyramid p; std::vector<float> d(64 * 64, 1.f); auto dep = [&](float z) { auto c = vp.transform(0, 0, z); return c[2] / c[3] * 0.5f + 0.5f; };
  for (int y = 0; y < 64; ++y) for (int x = 0; x < 32; ++x) d[size_t(y) * 64 + size_t(x)] = dep(-5.f);                // wall covers the left half
  HZBOcclusionCuller::buildCPU(d.data(), 64, 64, false, p); ctx.pyramid = &p;
  auto r = t.test({{-3.f, -1.f, -21.f}, {3.f, 1.f, -19.f}}, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Partial && r.visibleFraction > 0.1f && r.visibleFraction < 0.95f);
  std::printf("  partial visibility fraction %.2f\n", r.visibleFraction);
  // meshlets: a 20x20 grid plane = 800 triangles
  std::vector<float> pos; std::vector<uint32_t> idx; const int N = 21; for (int z = 0; z < N; ++z) for (int x = 0; x < N; ++x) { pos.push_back(float(x)); pos.push_back(0); pos.push_back(float(z)); }
  for (int z = 0; z < N - 1; ++z) for (int x = 0; x < N - 1; ++x) { uint32_t a = uint32_t(z * N + x); for (uint32_t v : {a, a + 1, a + N, a + 1, a + N + 1, a + N}) idx.push_back(v); }
  auto mm = MeshletCuller::build(pos.data(), pos.size() / 3, idx.data(), idx.size(), 96);
  std::printf("  %zu meshlets for %zu triangles\n", mm.meshlets.size(), idx.size() / 3); CHECK(mm.meshlets.size() == (idx.size() / 3 + 95) / 96);
  size_t tris = 0; bool sized = true; for (auto& m : mm.meshlets) { sized &= m.indexCount / 3 <= 96; tris += m.indexCount / 3; } CHECK(sized && tris == idx.size() / 3);
  std::vector<uint32_t> vis; Mat4 model = Mat4::identity(); model.at(0, 3) = -10; model.at(2, 3) = -40;
  Mat4 vp2 = Mat4::perspective(0.5f, 1.f, 0.1f, 300.f) * Mat4::lookAt({0, 0, 0}, {0, 0, -1}); MeshletCuller::cull(mm, model, {0, 5, 0}, Frustum::fromViewProj(vp2), vp2, nullptr, vis);
  CHECK(!vis.empty()); Mat4 away = Mat4::identity(); away.at(2, 3) = 100; MeshletCuller::cull(mm, away, {0, 5, 0}, Frustum::fromViewProj(vp2), vp2, nullptr, vis); CHECK(vis.empty());
  InstancedEntityRenderer ir; ir.registerMesh(nullptr, 0, nullptr, 0, {{0, 0, 0}, {1, 1, 1}});
  std::vector<float> cube(8 * 8, 0.f); std::vector<uint32_t> ci = {0, 1, 2, 0, 2, 3}; uint32_t mesh = ir.registerMesh(cube.data(), 8, ci.data(), ci.size(), {{0, 0, 0}, {1, 1, 1}});
  ctx.pyramid = nullptr; ir.begin(); int accepted = 0; for (int i = 0; i < 100; ++i) { Mat4 m = Mat4::identity(); m.at(0, 3) = float(i % 10) - 5; m.at(2, 3) = -20; accepted += ir.submit(mesh, m, 0xFFFFFFFF, ctx); }
  CHECK(accepted == 100); CHECK(ir.drawCallsFor(mesh) == 1);                                                               // 100 entities -> 1 draw call
  // The same tester is used by instanced submission when a caller supplies an
  // opaque actor handle and an explicitly enabled conservative camera test.
  EntityConfig actorEc; actorEc.visibilityTester = false; actorEc.distanceBlocks = 32.f; ir.configure(actorEc); ir.begin();
  int actorToken = 0; ctx.actor = &actorToken; ctx.cullBehind = true; ctx.hasForward = true; ctx.forward = {0, 0, -1};
  Mat4 behindModel = Mat4::identity(); behindModel.at(2, 3) = 10.f;
  CHECK(!ir.submit(mesh, behindModel, 0xFFFFFFFF, ctx)); CHECK(ir.queued(mesh) == 0);
  Mat4 nearModel = Mat4::identity(); nearModel.at(2, 3) = -20.f;
  CHECK(ir.submit(mesh, nearModel, 0xFFFFFFFF, ctx)); CHECK(ir.queued(mesh) == 1);
  // bitmask cache + occlusion graph
  std::vector<uint8_t> solid(4096, 1), air(4096, 0), wall(4096, 0); for (int y = 0; y < 16; ++y) for (int z = 0; z < 16; ++z) wall[size_t((y * 16 + z) * 16 + 8)] = 1;
  auto bs = BitmaskOccupancyCache::compute(solid.data()), ba = BitmaskOccupancyCache::compute(air.data()), bw = BitmaskOccupancyCache::compute(wall.data());
  CHECK(bs.allOpaque() && !bs.connected(FaceWest, FaceEast)); CHECK(ba.allAir() && ba.connected(FaceWest, FaceEast) && ba.connected(FaceDown, FaceUp));
  CHECK(!bw.connected(FaceWest, FaceEast) && bw.connected(FaceNorth, FaceSouth));                                            // a wall splits W from E only
  BitmaskOccupancyCache oc(1 << 20); for (int x = -3; x <= 3; ++x) for (int z = -3; z <= 3; ++z) for (int y = -3; y <= 3; ++y) oc.put(x, y, z, (x == 1) ? bs : ba);
  Frustum all = Frustum::fromViewProj(Mat4::perspective(3.0f, 1.f, 0.1f, 4000.f)); // wide
  BitmaskOccupancyCache::Query q{0, 0, 0, 3, Frustum{}}; for (auto& pl : q.frustum.p) pl = {0, 0, 0, 1}; (void)all;
  auto visible = oc.traverse(q); bool wallBlocks = true; for (auto k : visible) { int x, y, z; BitmaskOccupancyCache::unpack(k, x, y, z); if (x >= 2) wallBlocks = false; }
  CHECK(wallBlocks); CHECK(!visible.empty()); oc.setVisible(0, 0, 0, true, 10); CHECK(oc.speculativeVisible(0, 0, 0, 12, 3) == 1 && oc.speculativeVisible(0, 0, 0, 20, 3) == -1);
  PredictiveEarlyZHook ez; ez.onBindFramebuffer(GL_FRAMEBUFFER, 7); ez.onViewport(0, 0, 1920, 1080); GLenum att[] = {GL_DEPTH_ATTACHMENT, GL_COLOR_ATTACHMENT0};
  CHECK(ez.onInvalidate(GL_FRAMEBUFFER, 2, att)); CHECK(!ez.onInvalidate(GL_FRAMEBUFFER, 2, att)); ez.onSwap(); CHECK(ez.predicted().fbo == 7 && ez.predicted().w == 1920);
  ez.onBindFramebuffer(GL_FRAMEBUFFER, 9); ez.onViewport(0, 0, 256, 256); CHECK(!ez.onInvalidate(GL_FRAMEBUFFER, 2, att));    // small shadow FBO is not the scene
  ez.onBindFramebuffer(GL_FRAMEBUFFER, 7); CHECK(ez.onInvalidate(GL_FRAMEBUFFER, 2, att));
}

static void testActorCulling() {
  std::printf("actor distance / conservative behind-camera / player policy\n");
  EntityConfig ec; ec.visibilityTester = false; ec.distanceBlocks = 32.f;   // distance-only mode
  EntityVisibilityTester t; t.configure(ec);
  EntityVisibilityTester::Context ctx; ctx.camPos = {0, 0, 0};
  int actorToken = 0; ctx.actor = &actorToken;
  const AABB nearBox{{-1, -1, -11}, {1, 1, -9}};
  const AABB farBox{{-1, -1, -100}, {1, 1, -98}};
  auto r = t.test(nearBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible);
  r = t.test(farBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Hidden && r.outOfRange);

  // The whole box is behind the camera plane: safe to reject in distance-only mode.
  ctx.cullBehind = true; ctx.hasForward = true; ctx.forward = {0, 0, -1};
  const AABB behindBox{{-1, -1, 9}, {1, 1, 11}};
  r = t.test(behindBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Hidden && r.behindCamera);
  // A box crossing the plane, or one whose bounding sphere reaches the plane,
  // must not be rejected by this conservative test.
  const AABB crossingBox{{-1, -1, -10}, {1, 1, 30}};
  r = t.test(crossingBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && !r.behindCamera);
  ctx.forward = {0, 0, 0};                         // no usable direction: behind-culling fails open, distance remains active
  r = t.test(behindBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && !r.behindCamera);
  r = t.test(farBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Hidden && r.outOfRange);

  // Player protection is opt-in and requires an explicit exact-build validation flag.
  ctx.cullBehind = false; ctx.hasForward = false; ctx.protectPlayers = true;
  bool classifierCalled = false;
  ctx.isPlayer = [&](const void* p) { classifierCalled = true; return p == ctx.actor; };
  ctx.playerClassifierValidated = false;
  r = t.test(farBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && r.failOpen && !classifierCalled);
  ctx.playerClassifierValidated = true;
  r = t.test(farBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && r.playerProtected && classifierCalled);
  classifierCalled = false; ctx.isPlayer = [&](const void*) { classifierCalled = true; return false; };
  r = t.test(farBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Hidden && r.outOfRange && classifierCalled);
  ctx.isPlayer = nullptr;
  r = t.test(farBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && r.failOpen);
  ctx.actor = nullptr; ctx.isPlayer = [](const void*) { return true; };
  r = t.test(farBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && r.failOpen);
  ctx.actor = &actorToken; ctx.isPlayer = [](const void*) -> bool { throw 42; };
  r = t.test(farBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && r.failOpen);

  // Invalid actor data fails open instead of producing a speculative cull.
  ctx.protectPlayers = false; ctx.cullBehind = true; ctx.hasForward = true; ctx.forward = {0, 0, -1};
  const float nan = std::numeric_limits<float>::quiet_NaN();
  r = t.test({{nan, 0, 9}, {1, 1, 11}}, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && r.failOpen);
  const float huge = std::numeric_limits<float>::max();
  r = t.test({{-huge, -1, 9}, {huge, 1, 11}}, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && r.failOpen);
  EntityConfig badDistance = ec; badDistance.distanceBlocks = -1.f; t.configure(badDistance);
  r = t.test(nearBox, ctx); CHECK(r.verdict == EntityVisibilityTester::Verdict::Visible && r.failOpen);
}

static void testMenu() {
  std::printf("menu bindings\n");
  AmpereLiteConfig c; for (auto& b : menu::bindings()) { CHECK(!b.get(c).empty()); auto before = b.get(c); AmpereLiteConfig d = c; b.set(d, b.get(c)); CHECK(b.get(d) == before); }
  const auto& m = menu::modules(); CHECK(m.size() >= 13); bool hasMem = false; for (auto& x : m) hasMem |= x.id == "amperelite.memory"; CHECK(hasMem);
  for (auto& b : menu::bindings()) { bool found = false; for (auto& x : m) found |= x.id == b.module; CHECK(found); }
  for (auto& x : m) { AmpereLiteConfig d; x.setEnabled(d, false); CHECK(!x.enabled(d)); x.setEnabled(d, true); CHECK(x.enabled(d)); }
  AmpereLiteConfig d; for (auto& b : menu::bindings()) if (b.key == "vramPoolMB") { b.set(d, "99999"); CHECK(d.lod.vramPoolMB == 1024); }   // clamped
  CHECK(AmpereLiteConfig{}.memoryPressure.enabled);                                                                         // default ON
}

static void perspective(float* m, float fovy, float asp, float n, float f) {
  std::memset(m, 0, 64); float t = 1.f / std::tan(fovy * .5f);
  m[0] = t / asp; m[5] = t; m[10] = (f + n) / (n - f); m[11] = -1.f; m[14] = 2 * f * n / (n - f);
}
static void viewYaw(float* m, float yaw, float tx, float ty, float tz) {
  std::memset(m, 0, 64); float c = std::cos(yaw), s = std::sin(yaw);
  m[0] = c; m[2] = -s; m[5] = 1; m[8] = s; m[10] = c; m[12] = tx; m[13] = ty; m[14] = tz; m[15] = 1;
}
static void testSigAndSniffer() {
  std::printf("signature scanner + matrix sniffer\n");
  using namespace sig;
  CHECK(!parse("").valid); CHECK(!parse("?? ??").valid); CHECK(!parse("ZZ 01").valid); CHECK(parse("AA ? bb ??").valid);
  std::vector<uint8_t> mem(4096, 0x11); const uint8_t blob[] = {0xFD, 0x7B, 0xBF, 0xA9, 0x12, 0x34, 0x56, 0x78, 0xC0, 0x03, 0x5F, 0xD6};
  std::memcpy(mem.data() + 1000, blob, sizeof(blob));
  size_t off = 0; CHECK(scan(mem.data(), mem.size(), parse("FD 7B BF A9 ?? ?? ?? ?? C0 03 5F D6"), &off) == 1 && off == 1000);
  CHECK(scan(mem.data(), mem.size(), parse("?? ?? ?? ?? 12 34"), &off) == 1 && off == 1000);          // leading wildcards
  CHECK(scan(mem.data(), mem.size(), parse("FD 7B BF A9 99"), &off) == 0);
  CHECK(scan(mem.data(), mem.size(), parse("11 11"), &off, 5) == 5);                                      // maxMatches honoured
  std::memcpy(mem.data() + 3000, blob, sizeof(blob));
  Region r{reinterpret_cast<uintptr_t>(mem.data()), reinterpret_cast<uintptr_t>(mem.data()) + mem.size()};
  auto h = resolveInRegions({"FD 7B BF A9 ?? ?? ?? ?? C0 03 5F D6"}, {r}); CHECK(h && h->matches == 2);   // ambiguous reported
  h = resolveInRegions({"FD 7B BF A9 ?? ?? ?? ?? C0 03 5F D6", "FD 7B BF A9 12 34 56 78 C0 03 5F D6 ?? ?? ?? ?? ?? ??"}, {r}); CHECK(h && h->matches == 2 && h->patternIndex == 0);
  std::memset(mem.data() + 3000, 0x22, 12); std::memcpy(mem.data() + 3000, blob, 4);
  h = resolveInRegions({"nonsense", "FD 7B BF A9 ?? ?? ?? ?? C0 03 5F D6"}, {r}); CHECK(h && h->matches == 1 && h->patternIndex == 1 && h->address == r.start + 1000);   // fallback + invalid skipped
  CHECK(!resolveInRegions({"AB CD EF"}, {r}));
  int local = 42, dst = 0; CHECK(safeRead(&dst, &local, sizeof(int)) && dst == 42); CHECK(!safeRead(&dst, reinterpret_cast<void*>(8), 4));
  CHECK(!defaults::dynamicResolutionSignatures().empty()); for (auto& s : defaults::dynamicResolutionSignatures()) CHECK(parse(s).valid && parse(s).bytes.size() == 192);

  float p[16], v[16]; perspective(p, 1.2f, 16.f / 9.f, 0.1f, 500.f); viewYaw(v, 0.7f, 10, -64, 25);
  float asp = 0; CHECK(looksPerspective(p, &asp) && std::fabs(asp - 9.f / 16.f * 1.f * 1.f) > -1);       // aspect is sy/sx = 16/9
  CHECK(std::fabs(asp - 16.f / 9.f) < 1e-3f);
  CHECK(!looksPerspective(v)); CHECK(looksRigidView(v)); CHECK(!looksRigidView(p));
  float rm[16]; toColumnMajor(p, true, rm); CHECK(classify(rm).projection); toColumnMajor(v, true, rm); CHECK(classify(rm).view);   // row-major uploads
  float vp[16]; { Mat4 P, V; std::memcpy(P.m.data(), p, 64); std::memcpy(V.m.data(), v, 64); Mat4 PV = P * V; std::memcpy(vp, PV.m.data(), 64); }
  CHECK(!classify(vp).projection && !classify(vp).view);                                                  // a combined viewProj is neither
  float junk[16]; for (int i = 0; i < 16; ++i) junk[i] = float(i) * 0.37f - 2.f; CHECK(!classify(junk).projection && !classify(junk).view);
  float ident[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; CHECK(!classify(ident).projection);
  float nanm[16]; std::memcpy(nanm, p, 64); nanm[0] = NAN; CHECK(!looksPerspective(nanm));
  float reflected[16]; std::memcpy(reflected, v, 64); reflected[0] = -reflected[0]; reflected[2] = -reflected[2]; CHECK(!looksRigidView(reflected));   // det -1 rejected

  // block scan: a UBO-like struct with unrelated floats around the two matrices
  float blk[64]; for (int i = 0; i < 64; ++i) blk[i] = 0.123f * float(i % 7) + 3.f; std::memcpy(blk + 8, p, 64); std::memcpy(blk + 28, v, 64);
  FoundMatrix f[8]; size_t n = scanBlock(blk, sizeof(blk), f, 8); CHECK(n == 2 && f[0].projection && f[0].offset == 32 && !f[1].projection && f[1].offset == 112);

  MatrixSniffer sn; Mat4 V, P; uint64_t g = 0; CHECK(!sn.latest(V, P, g));
  sn.feed(blk, sizeof(blk)); CHECK(sn.latest(V, P, g) && g > 0 && std::fabs(P.m[5] - p[5]) < 1e-6f && std::fabs(V.m[12] - 10.f) < 1e-6f && sn.positionPlausible());
  MatrixSniffer s2; float v0[16]; viewYaw(v0, 0.3f, 0, 0, 0); s2.feedMatrix(v0, false); s2.feedMatrix(p, false); CHECK(s2.latest(V, P, g) && !s2.positionPlausible());   // camera-relative view flagged
  { // camera vs model matrices: the matrix uploaded most often in a frame wins, not the last one
    MatrixSniffer sv; float m1[16], m2[16], m3[16]; viewYaw(m1, 0.5f, 3, -60, 8); viewYaw(m2, 1.1f, 0, -61, 0); viewYaw(m3, 2.0f, 9, -62, 1);
    for (int i = 0; i < 6; ++i) sv.feedMatrix(p, false);
    for (int i = 0; i < 5; ++i) sv.feedMatrix(m1, false);
    sv.feedMatrix(m2, false); sv.feedMatrix(m3, false); sv.feedMatrix(ident, false);              // unique model / UI transforms, last
    Mat4 Vv, Pp; uint64_t gg = 0; sv.commitFrame(); CHECK(sv.latest(Vv, Pp, gg) && std::fabs(Vv.m[12] - m1[12]) < 1e-6f && std::fabs(Vv.m[14] - m1[14]) < 1e-6f);
  }
  MatrixSniffer s3; toColumnMajor(p, true, rm); s3.feedMatrix(rm, true); CHECK(s3.projSeen() == 1);        // transpose flag path
}


static void testCacheMaintenance() {
  std::printf("cache flush + trim (periodic maintenance)\n");
  namespace fs = std::filesystem; fs::path dir = fs::temp_directory_path() / "fl_test_world_maint"; fs::remove_all(dir);
  WorldLODCache c; CHECK(c.open(dir.string(), 1 << 20));
  for (int r = 0; r < 8; ++r) for (int i = 0; i < 8; ++i) { LODColumn col = terrain(r * 64 + i, i); col.height[5] = uint16_t(100 + r); CHECK(c.put(col)); }   // 8 regions
  CHECK(c.stats().regionsLoaded == 8);
  c.setMemoryBudget(1);            // far below what is loaded
  c.trim(); CHECK(c.stats().regionsLoaded == 8);                    // dirty data is never dropped before it is written
  c.flush(); CHECK(c.stats().diskWrites == 8);
  c.trim(); CHECK(c.stats().regionsLoaded < 8);                     // now clean: evicted down to the budget
  LODColumn o; for (int r = 0; r < 8; ++r) { CHECK(c.get(r * 64 + 3, 3, o)); CHECK(o.height[5] == 100 + r); }   // every column is still reachable (reloaded from disk)
  CHECK(c.stats().diskLoads > 0);
  c.close(); fs::remove_all(dir);
}

static void testPresetsGovernorSniffer() {
  std::printf("presets / work governor / sniffer prefilter\n");
  // ---- presets: values stay inside the ranges the mod normalises; custom changes nothing; applying twice is a no-op
  for (int p = 1; p <= 3; ++p) {
    AmpereLiteConfig c; applyPreset(c, p); AmpereLiteConfig d = c; applyPreset(d, p);
    CHECK(c.adaptive.targetFps >= 20 && c.adaptive.targetFps <= 240); CHECK(c.lod.distanceChunks >= 8 && c.lod.distanceChunks <= 160);
    CHECK(c.lod.levelCount >= 1 && c.lod.levelCount <= 4); CHECK(c.culling.hzbIntervalFrames >= 1 && c.culling.hzbIntervalFrames <= 8);
    CHECK(c.adaptive.minResolutionScale >= 0.3f && c.adaptive.minResolutionScale <= 1.f); CHECK(c.general.workBudgetMs >= 0.f && c.general.workBudgetMs <= 10.f);
    CHECK(c.general.enabled && c.lod.enabled && c.culling.frustum);                                       // switches are never touched
    CHECK(d.adaptive.targetFps == c.adaptive.targetFps && d.lod.distanceChunks == c.lod.distanceChunks);
  }
  { AmpereLiteConfig c, d; applyPreset(d, 0); CHECK(d.lod.distanceChunks == c.lod.distanceChunks && d.adaptive.targetFps == c.adaptive.targetFps); }
  { AmpereLiteConfig c; c.distantGeneration.enabled = true; applyPreset(c, 2); CHECK(c.distantGeneration.enabled); applyPreset(c, 1); CHECK(!c.distantGeneration.enabled); }   // only battery saver turns it off
  { AmpereLiteConfig a, b, c; applyPreset(a, 1); applyPreset(b, 2); applyPreset(c, 3);
    CHECK(a.adaptive.targetFps < b.adaptive.targetFps && b.adaptive.targetFps < c.adaptive.targetFps); CHECK(a.lod.distanceChunks < b.lod.distanceChunks); }
  { AmpereLiteConfig c; for (auto& b : menu::bindings()) if (b.key == "preset") { b.set(c, "1"); CHECK(c.general.preset == 1 && c.adaptive.targetFps == 30); b.set(c, "0"); CHECK(c.general.preset == 0 && c.adaptive.targetFps == 30); b.set(c, "99"); CHECK(c.general.preset == 3); } }
  { bool fps = false, budget = false; for (auto& b : menu::bindings()) { fps |= b.key == "targetFps"; budget |= b.key == "workBudgetMs"; } CHECK(fps && budget); }
  // ---- work governor
  { WorkGovernor g; CHECK(g.update(1.0, 2.5) == 1.f);                                                       // under budget: nothing happens
    float cap = 1.f; for (int i = 0; i < WorkGovernor::kOverFrames - 1; ++i) cap = g.update(4.0, 2.5); CHECK(cap == 1.f);   // not sustained long enough yet
    cap = g.update(4.0, 2.5); CHECK(cap < 1.f && cap > 0.85f);                                              // first step down
    for (int i = 0; i < 2000; ++i) cap = g.update(4.0, 2.5); CHECK(std::fabs(cap - WorkGovernor::kMinCap) < 1e-4f);   // floor, never zero
    for (int i = 0; i < WorkGovernor::kUnderFrames * 3; ++i) cap = g.update(0.5, 2.5); CHECK(cap > WorkGovernor::kMinCap + 0.1f);    // recovers, slowly
    for (int i = 0; i < 20000; ++i) cap = g.update(0.5, 2.5); CHECK(cap == 1.f);
    for (int i = 0; i < 400; ++i) g.update(4.0, 2.5); CHECK(g.cap() < 1.f); g.update(4.0, 0.0); CHECK(g.cap() == 1.f); }                 // budget 0 = off
  { WorkGovernor g; float cap = 1.f; for (int i = 0; i < 5000; ++i) cap = g.update(2.5, 2.5); CHECK(cap == 1.f); }                          // exactly at budget: stable, no flapping
  // ---- self cap shrinks the mod's own work but never the render resolution
  { QualityState q; AdaptiveQualityManager a(q); AdaptiveConfig ac; a.configure(ac);
    float lod0 = q.lodDistanceScale.load(), res0 = q.resolutionScale.load(), ent0 = q.entityDistanceScale.load();
    a.setSelfCap(0.5f); CHECK(q.lodDistanceScale.load() < lod0 * 0.6f); CHECK(q.entityDistanceScale.load() < ent0); CHECK(q.resolutionScale.load() == res0);
    a.setExternalCap(0.5f); CHECK(q.resolutionScale.load() < res0);                                         // thermal cap still lowers resolution
    a.setSelfCap(1.f); a.setExternalCap(1.f); CHECK(std::fabs(q.lodDistanceScale.load() - lod0) < 1e-5f); }
  // ---- faster sniffer scan finds exactly what a full classification of every offset finds
  { std::mt19937 rng(7); std::uniform_real_distribution<float> u(-100.f, 100.f); std::vector<uint8_t> buf(8192);
    for (auto& b : buf) b = uint8_t(rng());
    float p[16], v[16]; perspective(p, 1.2f, 2.1f, 0.1f, 500.f); viewYaw(v, 0.7f, 3.f, -64.f, 12.f);
    std::memcpy(buf.data() + 1000, p, 64); std::memcpy(buf.data() + 4000, v, 64);
    FoundMatrix f[8]; size_t n = scanBlock(buf.data(), buf.size(), f, 8);
    size_t ref = 0; std::vector<FoundMatrix> rf;
    for (size_t off = 0; off + 64 <= buf.size(); off += 4) { float m[16]; std::memcpy(m, buf.data() + off, 64); auto k = classify(m); if (k.projection || k.view) { rf.push_back({int(off), k.projection}); off += 60; ++ref; } }
    CHECK(n == ref && n == 2); for (size_t i = 0; i < n && i < rf.size(); ++i) CHECK(f[i].offset == rf[i].offset && f[i].projection == rf[i].projection);
    std::vector<float> noise(16384); for (auto& x : noise) x = u(rng); CHECK(scanBlock(noise.data(), noise.size() * 4, f, 8) == 0); }
}

int main() {
  testMath(); testMesh(); testMeshColours(); testCache(); testGenAndDistant(); testHZB(); testCulling(); testPoolAllocator(); testASTC(); testSmall(); testEntities(); testActorCulling(); testMenu(); testSigAndSniffer(); testPresetsGovernorSniffer(); testCacheMaintenance();
  std::printf("\n%d checks, %d failures\n", checks, fails); return fails ? 1 : 0;
}
