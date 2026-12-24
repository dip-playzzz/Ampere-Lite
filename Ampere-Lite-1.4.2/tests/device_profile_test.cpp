// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
// Standalone check for GPU detection and device profiles (no deps): g++ -std=c++20 -I src tests/device_profile_test.cpp -o /tmp/dp && /tmp/dp
#include <cstdio>
#include <string>
#include "DeviceProfile.hpp"
using namespace fl;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

int main() {
  // ---- older entry point still works
  CHECK(DeviceProfile::classify(true, 57) == DeviceClass::MaliLow);
  CHECK(DeviceProfile::classify(true, 710) == DeviceClass::Generic);
  CHECK(DeviceProfile::classify(false, 0) == DeviceClass::Generic);

  // ---- renderer strings -> class (strings follow how these drivers commonly report themselves; real devices may differ, see README)
  struct Row { const char* renderer; const char* vendor; GpuVendor v; int model; DeviceClass c; };
  const Row rows[] = {
    {"Mali-G57 MC2", "ARM", GpuVendor::Mali, 57, DeviceClass::MaliLow}, {"Mali-G52 MC2", "ARM", GpuVendor::Mali, 52, DeviceClass::MaliLow},
    {"Mali-G68 MC4", "ARM", GpuVendor::Mali, 68, DeviceClass::MaliLow}, {"Mali-G610 MC6", "ARM", GpuVendor::Mali, 610, DeviceClass::Generic},
    {"Mali-G715-Immortalis MC11", "ARM", GpuVendor::Mali, 715, DeviceClass::Generic}, {"Mali-T880 MP12", "ARM", GpuVendor::Mali, 0, DeviceClass::Generic},
    {"PowerVR Rogue GE8320", "Imagination Technologies", GpuVendor::PowerVR, 8320, DeviceClass::PowerVrLow},
    {"PowerVR Rogue GE8322", "Imagination Technologies", GpuVendor::PowerVR, 8322, DeviceClass::PowerVrLow},
    {"PowerVR Rogue GM9446", "Imagination Technologies", GpuVendor::PowerVR, 9446, DeviceClass::PowerVrLow},
    {"PowerVR Rogue GX6250", "Imagination Technologies", GpuVendor::PowerVR, 6250, DeviceClass::PowerVrLow},
    {"PowerVR Rogue G6430", "Imagination Technologies", GpuVendor::PowerVR, 6430, DeviceClass::PowerVrLow},
    {"PowerVR Rogue GT7600", "Imagination Technologies", GpuVendor::PowerVR, 7600, DeviceClass::PowerVrLow},
    {"PowerVR SGX544MP", "Imagination Technologies", GpuVendor::PowerVR, 544, DeviceClass::PowerVrLow},
    {"powervr rogue ge8320", "", GpuVendor::PowerVR, 8320, DeviceClass::PowerVrLow},                       // case-insensitive
    {"GE8320", "Imagination Technologies", GpuVendor::PowerVR, 8320, DeviceClass::PowerVrLow},            // vendor string alone identifies PowerVR
    {"PowerVR B-Series BXM-8-256", "Imagination Technologies", GpuVendor::PowerVR, 8, DeviceClass::PowerVrMid},
    {"PowerVR BXE-2-32", "Imagination Technologies", GpuVendor::PowerVR, 2, DeviceClass::PowerVrMid},
    {"PowerVR B-Series BXS-4-64", "Imagination Technologies", GpuVendor::PowerVR, 4, DeviceClass::Generic},
    {"PowerVR C-Series CXT-48-1536", "Imagination Technologies", GpuVendor::PowerVR, 48, DeviceClass::Generic},
    {"PowerVR D-Series DXT-48-1536", "Imagination Technologies", GpuVendor::PowerVR, 48, DeviceClass::Generic},
    {"PowerVR DXT-48-1536", "Imagination Technologies", GpuVendor::PowerVR, 48, DeviceClass::Generic},
    {"PowerVR", "Imagination Technologies", GpuVendor::PowerVR, 0, DeviceClass::PowerVrMid},              // unreadable family: moderate caps
    {"Adreno (TM) 619", "Qualcomm", GpuVendor::Adreno, 619, DeviceClass::Generic}, {"Adreno (TM) 740", "Qualcomm", GpuVendor::Adreno, 740, DeviceClass::Generic},
    {"Immortalis-G715", "ARM", GpuVendor::Other, 0, DeviceClass::Generic}, {"Xclipse 920", "Samsung", GpuVendor::Other, 0, DeviceClass::Generic},
    {"llvmpipe (LLVM 15.0.7, 128 bits)", "Mesa", GpuVendor::Other, 0, DeviceClass::Generic}, {"", "", GpuVendor::Other, 0, DeviceClass::Generic},
  };
  for (const auto& r : rows) {
    GpuInfo g = classifyRenderer(r.renderer, r.vendor);
    if (g.vendor != r.v || g.model != r.model || DeviceProfile::classify(g) != r.c) { std::printf("FAIL renderer \"%s\": vendor %d model %d class %d\n", r.renderer, int(g.vendor), g.model, int(DeviceProfile::classify(g))); ++fails; }
  }

  // ---- profiles: clamp-only, idempotent, stricter for weaker GPUs
  CHECK(DeviceProfile::caps(DeviceClass::PowerVrLow).vramMB <= DeviceProfile::caps(DeviceClass::MaliLow).vramMB);
  CHECK(DeviceProfile::caps(DeviceClass::PowerVrLow).distanceChunks <= DeviceProfile::caps(DeviceClass::MaliLow).distanceChunks);
  CHECK(DeviceProfile::caps(DeviceClass::PowerVrMid).vramMB >= DeviceProfile::caps(DeviceClass::MaliLow).vramMB);
  AmpereLiteConfig d;
  { AmpereLiteConfig g = d; CHECK(!DeviceProfile::apply(DeviceClass::Generic, g) && g.lod.vramPoolMB == d.lod.vramPoolMB && g.culling.hzb == d.culling.hzb); }
  for (DeviceClass dc : {DeviceClass::MaliLow, DeviceClass::PowerVrLow, DeviceClass::PowerVrMid}) {
    const auto k = DeviceProfile::caps(dc);
    AmpereLiteConfig m = d; CHECK(DeviceProfile::apply(dc, m));
    CHECK(m.lod.vramPoolMB == std::min(d.lod.vramPoolMB, k.vramMB) && m.lod.distanceChunks == std::min(d.lod.distanceChunks, k.distanceChunks) && m.lod.levelCount == std::min(d.lod.levelCount, k.levels));
    CHECK(!m.culling.hzb && !m.culling.occlusionQueries && !m.prepass.depthPrepass && !m.entities.meshletCulling);
    CHECK(m.culling.hzbIntervalFrames >= k.hzbInterval && m.adaptive.minResolutionScale <= k.minRes);
    // regression: the scene-end trigger must survive every profile (the Mali profile used to switch it off, which disabled the LOD pass)
    CHECK(m.prepass.predictiveEarlyZ == d.prepass.predictiveEarlyZ); CHECK(sceneEndDetectionWanted(m));
    { AmpereLiteConfig x = d; x.prepass.predictiveEarlyZ = false; x.culling.hzb = false; DeviceProfile::apply(dc, x); CHECK(sceneEndDetectionWanted(x)); x.lod.enabled = false; CHECK(!sceneEndDetectionWanted(x)); }
    AmpereLiteConfig again = m; DeviceProfile::apply(dc, again);                                              // idempotent
    CHECK(again.lod.vramPoolMB == m.lod.vramPoolMB && again.lod.distanceChunks == m.lod.distanceChunks && again.culling.hzbIntervalFrames == m.culling.hzbIntervalFrames && again.general.workBudgetMs == m.general.workBudgetMs);
    AmpereLiteConfig low = d; low.lod.vramPoolMB = 50; low.lod.distanceChunks = 12; low.culling.hzbIntervalFrames = 8; low.general.workBudgetMs = 0.f; low.adaptive.minResolutionScale = 0.4f;
    DeviceProfile::apply(dc, low);                                                                           // never raises what the user lowered
    CHECK(low.lod.vramPoolMB == 50 && low.lod.distanceChunks == 12 && low.culling.hzbIntervalFrames == 8 && low.general.workBudgetMs == 0.f && low.adaptive.minResolutionScale == 0.4f);
  }
  { AmpereLiteConfig p = d; DeviceProfile::apply(DeviceClass::PowerVrLow, p); CHECK(p.power.strictThermal && p.general.workBudgetMs == 1.5f);
    AmpereLiteConfig mm = d; DeviceProfile::apply(DeviceClass::MaliLow, mm); CHECK(mm.power.strictThermal && mm.general.workBudgetMs == d.general.workBudgetMs);
    AmpereLiteConfig pm = d; DeviceProfile::apply(DeviceClass::PowerVrMid, pm); CHECK(!pm.power.strictThermal); }
  { // the Mali numbers are unchanged from 1.4.0 and earlier
    AmpereLiteConfig m = d; DeviceProfile::apply(DeviceClass::MaliLow, m);
    CHECK(m.lod.vramPoolMB == 192 && m.lod.cacheMemoryMB == 48 && m.lod.levelCount == 3 && m.lod.distanceChunks == 32 && m.culling.hzbIntervalFrames == 3 && m.entities.distanceBlocks == 64.f && m.prefetch.maxChunksPerFrame == 4); }
  std::printf(fails ? "FAILED (%d)\n" : "device profile + gpu detection ok\n", fails); return fails;
}
