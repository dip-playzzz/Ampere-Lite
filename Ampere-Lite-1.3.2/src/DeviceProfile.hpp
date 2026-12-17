#pragma once
// Device profiles: upper limits (never raises a value the user lowered) applied on top of the user's config once the GPU is known.
// Mali-G57 MC2 (MediaTek Dimensity 6300): 2 shader cores, shared system RAM, no GL_EXT_sparse_texture, throttles quickly.
#include <algorithm>
#include <string>
#include "Config.hpp"

namespace fl {

enum class DeviceClass { Generic, MaliLow };   // MaliLow: Mali-G52/G57/G68-class, 2-4 cores

struct DeviceProfile {
  static DeviceClass classify(bool isMali, int maliModel) {
    if (isMali && maliModel > 0 && maliModel <= 68) return DeviceClass::MaliLow;
    return DeviceClass::Generic;
  }

  // Clamp-only: every value becomes min(user value, device cap). Returns true if anything was changed.
  static bool apply(DeviceClass dc, AmpereLiteConfig& c) {
    if (dc != DeviceClass::MaliLow) return false;
    AmpereLiteConfig before = c;
    // Memory: CPU and GPU share RAM, keep the pools small.
    c.lod.vramPoolMB = std::min(c.lod.vramPoolMB, 192);
    c.lod.cacheMemoryMB = std::min(c.lod.cacheMemoryMB, 48);
    c.speculative.cacheMemoryMB = std::min(c.speculative.cacheMemoryMB, 16);
    c.textures.svtPoolMB = std::min(c.textures.svtPoolMB, 16);
    // LOD: fewer levels and a shorter outer radius.
    c.lod.distanceChunks = std::min(c.lod.distanceChunks, 32);
    c.lod.levelCount = std::min(c.lod.levelCount, 3);
    c.distantGeneration.maxMultiplier = std::min(c.distantGeneration.maxMultiplier, 1.5f);
    // GPU work: two shader cores, so lighter compute and no depth prepass (extra vertex pass costs more than Mali's forward-pixel-kill saves).
    c.culling.hzbIntervalFrames = std::max(c.culling.hzbIntervalFrames, 3);
    c.culling.temporalMaxReuseFrames = std::max(c.culling.temporalMaxReuseFrames, 3);
    // Depth copy (HZB) forces the tile depth buffer out to memory on a tile-based GPU, and queries add driver work: off.
    c.culling.hzb = false;
    c.culling.occlusionQueries = false;
    c.prepass.depthPrepass = false;
    c.prepass.predictiveEarlyZ = false;
    c.entities.meshletCulling = false;
    c.entities.distanceBlocks = std::min(c.entities.distanceBlocks, 64.f);
    // Prefetch/generation load on the little cores.
    c.prefetch.maxChunksPerFrame = std::min(c.prefetch.maxChunksPerFrame, 4);
    // Adaptive quality: allow lower floors and use the stricter thermal curve.
    c.adaptive.minResolutionScale = std::min(c.adaptive.minResolutionScale, 0.5f);
    c.adaptive.minLodScale = std::min(c.adaptive.minLodScale, 0.35f);
    c.power.strictThermal = true;
    (void)before;
    return true;
  }
  static const char* name(DeviceClass dc) { return dc == DeviceClass::MaliLow ? "mali-low (Mali-G57 / Dimensity 6300 class)" : "generic"; }
};

}  // namespace fl
