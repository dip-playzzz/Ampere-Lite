// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Device profiles: upper limits (never raises a value the user lowered) applied on top of the user's config once the GPU is known.
//   MaliLow    Mali-G52/G57/G68-class (e.g. Dimensity 6300: 2 shader cores, shared RAM, throttles quickly)
//   PowerVrLow PowerVR Rogue (Series 5-9: GE8320, GM9446, GX6250 ...) - the weakest GPUs, usually in Helio-class phones with little RAM
//   PowerVrMid PowerVR B-Series BXE/BXM, or a PowerVR whose family could not be read
// Stronger GPUs (Adreno, newer Mali/Immortalis, PowerVR BXS / C- / D-Series) and anything unknown get no caps.
// All three are tile-based GPUs: a depth copy (HZB) forces the tile depth out to memory, occlusion queries add driver work, and PowerVR's
// hidden-surface removal makes a depth prepass pure extra work, so those are switched off. The scene-end trigger is never touched
// (see sceneEndDetectionWanted in Config.hpp): switching it off silently disabled the whole LOD pass.
#include <algorithm>
#include <string>
#include "Config.hpp"
#include "GpuInfo.hpp"

namespace fl {

enum class DeviceClass { Generic, MaliLow, PowerVrLow, PowerVrMid };

struct DeviceProfile {
  static DeviceClass classify(const GpuInfo& g) {
    switch (g.vendor) {
      case GpuVendor::Mali: return (g.model > 0 && g.model <= 68) ? DeviceClass::MaliLow : DeviceClass::Generic;
      case GpuVendor::PowerVR:
        switch (g.pvr) {
          case PowerVrSeries::Rogue: return DeviceClass::PowerVrLow;
          case PowerVrSeries::B: return g.sub == 's' ? DeviceClass::Generic : DeviceClass::PowerVrMid;
          case PowerVrSeries::C: case PowerVrSeries::D: return DeviceClass::Generic;
          default: return DeviceClass::PowerVrMid;     // a PowerVR whose family is unknown: moderate caps are safer than none
        }
      default: return DeviceClass::Generic;
    }
  }
  static DeviceClass classify(bool isMali, int maliModel) {   // kept for older callers / tests
    GpuInfo g; if (isMali) { g.vendor = GpuVendor::Mali; g.model = maliModel; } return classify(g);
  }

  struct Caps { int vramMB, cacheMB, specMB, svtMB, distanceChunks, levels; float distMul; int hzbInterval, reuseFrames; float entityBlocks; int prefetch; float minRes, minLod; float workBudgetMs; bool strictThermal; };
  static Caps caps(DeviceClass dc) {
    switch (dc) {
      case DeviceClass::MaliLow:    return {192, 48, 16, 16, 32, 3, 1.5f, 3, 3, 64.f, 4, 0.5f, 0.35f, 0.f, true};
      case DeviceClass::PowerVrLow: return {128, 32, 8, 8, 24, 3, 1.25f, 4, 4, 48.f, 3, 0.5f, 0.30f, 1.5f, true};
      default:                      return {256, 64, 24, 24, 36, 4, 1.5f, 3, 3, 80.f, 6, 0.5f, 0.35f, 0.f, false};   // PowerVrMid
    }
  }

  // Clamp-only: every value becomes min(user value, device cap) (or max for "at least" values). Returns true if a profile was applied.
  static bool apply(DeviceClass dc, AmpereLiteConfig& c) {
    if (dc == DeviceClass::Generic) return false;
    const Caps k = caps(dc);
    // Memory: CPU and GPU share system RAM, keep the pools small.
    c.lod.vramPoolMB = std::min(c.lod.vramPoolMB, k.vramMB);
    c.lod.cacheMemoryMB = std::min(c.lod.cacheMemoryMB, k.cacheMB);
    c.speculative.cacheMemoryMB = std::min(c.speculative.cacheMemoryMB, k.specMB);
    c.textures.svtPoolMB = std::min(c.textures.svtPoolMB, k.svtMB);
    // LOD: fewer levels and a shorter outer radius.
    c.lod.distanceChunks = std::min(c.lod.distanceChunks, k.distanceChunks);
    c.lod.levelCount = std::min(c.lod.levelCount, k.levels);
    c.distantGeneration.maxMultiplier = std::min(c.distantGeneration.maxMultiplier, k.distMul);
    // Tile-based GPUs: no depth copy (HZB), no occlusion queries, no depth prepass, no compute meshlet culling; less frequent culling work.
    c.culling.hzb = false;
    c.culling.occlusionQueries = false;
    c.culling.hzbIntervalFrames = std::max(c.culling.hzbIntervalFrames, k.hzbInterval);
    c.culling.temporalMaxReuseFrames = std::max(c.culling.temporalMaxReuseFrames, k.reuseFrames);
    c.prepass.depthPrepass = false;
    c.entities.meshletCulling = false;
    c.entities.distanceBlocks = std::min(c.entities.distanceBlocks, k.entityBlocks);
    c.prefetch.maxChunksPerFrame = std::min(c.prefetch.maxChunksPerFrame, k.prefetch);
    // Adaptive quality: allow lower floors; own CPU budget (0 = off stays off).
    c.adaptive.minResolutionScale = std::min(c.adaptive.minResolutionScale, k.minRes);
    c.adaptive.minLodScale = std::min(c.adaptive.minLodScale, k.minLod);
    if (k.workBudgetMs > 0.f) c.general.workBudgetMs = std::min(c.general.workBudgetMs, k.workBudgetMs);
    if (k.strictThermal) c.power.strictThermal = true;
    return true;
  }
  static const char* name(DeviceClass dc) {
    switch (dc) {
      case DeviceClass::MaliLow: return "mali-low (Mali-G52/G57/G68 class, e.g. Dimensity 6300)";
      case DeviceClass::PowerVrLow: return "powervr-low (PowerVR Rogue Series 5-9, e.g. GE8320)";
      case DeviceClass::PowerVrMid: return "powervr-mid (PowerVR B-Series or unrecognised family)";
      default: return "generic";
    }
  }
};

}  // namespace fl
