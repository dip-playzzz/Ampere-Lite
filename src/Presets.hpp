// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// One-tap quality presets. A preset only sets a group of tuning values; it never touches on/off switches of modules, hooks, paths or
// signatures (except that the battery saver turns Distant Generation off). Values are chosen inside the ranges Main.cpp normalises.
#include "Config.hpp"

namespace fl {

inline const char* presetName(int p) {
  switch (p) { case 1: return "Battery saver (30 fps)"; case 2: return "Balanced (60 fps)"; case 3: return "Smooth (90 fps)"; default: return "Custom"; }
}

inline void applyPreset(AmpereLiteConfig& c, int preset) {
  switch (preset) {
    case 1:   // longest battery life, coolest phone
      c.adaptive.targetFps = 30; c.adaptive.minResolutionScale = 0.5f; c.adaptive.minLodScale = 0.3f; c.adaptive.minEntityScale = 0.4f;
      c.lod.distanceChunks = 24; c.lod.levelCount = 3; c.culling.hzbIntervalFrames = 4; c.culling.occlusionQueries = false; c.prepass.depthPrepass = false;
      c.entities.distanceBlocks = 64.f; c.prefetch.maxChunksPerFrame = 3; c.distantGeneration.enabled = false;
      c.power.lowBatteryPercent = 30; c.general.workBudgetMs = 1.5f; break;
    case 2:   // default look, 60 fps target
      c.adaptive.targetFps = 60; c.adaptive.minResolutionScale = 0.6f; c.adaptive.minLodScale = 0.4f; c.adaptive.minEntityScale = 0.5f;
      c.lod.distanceChunks = 48; c.lod.levelCount = 4; c.culling.hzbIntervalFrames = 2; c.culling.occlusionQueries = true; c.prepass.depthPrepass = true;
      c.entities.distanceBlocks = 96.f; c.prefetch.maxChunksPerFrame = 8; c.power.lowBatteryPercent = 20; c.general.workBudgetMs = 2.5f; break;
    case 3:   // 90 / 120 Hz screens: lower the resolution floor sooner, keep the mod's own work small
      c.adaptive.targetFps = 90; c.adaptive.minResolutionScale = 0.5f; c.adaptive.minLodScale = 0.35f; c.adaptive.minEntityScale = 0.4f;
      c.lod.distanceChunks = 40; c.lod.levelCount = 3; c.culling.hzbIntervalFrames = 3; c.culling.occlusionQueries = true; c.prepass.depthPrepass = false;
      c.entities.distanceBlocks = 80.f; c.prefetch.maxChunksPerFrame = 6; c.power.lowBatteryPercent = 20; c.general.workBudgetMs = 2.0f; break;
    default: break;   // 0 = custom: leave everything as the user set it
  }
}

}  // namespace fl
