// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Table that maps every Mod Menu entry to a field of AmpereLiteConfig. One menu module per optimisation family.
#include <functional>
#include <string>
#include <vector>
#include <cstdlib>
#include "Config.hpp"
#include "Presets.hpp"

namespace fl::menu {

enum class Kind { Toggle, SliderInt, SliderFloat };

struct Binding {
  std::string module, key, label; Kind kind; std::string minV, maxV;
  std::function<std::string(const AmpereLiteConfig&)> get;
  std::function<void(AmpereLiteConfig&, const std::string&)> set;
};

struct ModuleDef {
  std::string id, title, description;
  std::function<bool(const AmpereLiteConfig&)> enabled;           // the module's own on/off toggle
  std::function<void(AmpereLiteConfig&, bool)> setEnabled;
};

inline bool parseBool(const std::string& v, bool d) { if (v == "true" || v == "1") return true; if (v == "false" || v == "0") return false; return d; }
inline int parseInt(const std::string& v, int d) { char* e = nullptr; long x = std::strtol(v.c_str(), &e, 10); return (e == v.c_str()) ? d : int(x); }
inline float parseFloat(const std::string& v, float d) { char* e = nullptr; float x = std::strtof(v.c_str(), &e); return (e == v.c_str()) ? d : x; }
inline std::string fmtFloat(float f) { char b[32]; std::snprintf(b, sizeof(b), "%.3g", double(f)); return b; }

template <class S> Binding B(const char* mod, const char* key, const char* label, S AmpereLiteConfig::*sec, bool S::*m) {
  return {mod, key, label, Kind::Toggle, "", "", [=](const AmpereLiteConfig& c) { return (c.*sec).*m ? "true" : "false"; },
          [=](AmpereLiteConfig& c, const std::string& v) { (c.*sec).*m = parseBool(v, (c.*sec).*m); }};
}
template <class S> Binding B(const char* mod, const char* key, const char* label, S AmpereLiteConfig::*sec, int S::*m, int lo, int hi) {
  return {mod, key, label, Kind::SliderInt, std::to_string(lo), std::to_string(hi), [=](const AmpereLiteConfig& c) { return std::to_string((c.*sec).*m); },
          [=](AmpereLiteConfig& c, const std::string& v) { (c.*sec).*m = std::clamp(parseInt(v, (c.*sec).*m), lo, hi); }};
}
template <class S> Binding B(const char* mod, const char* key, const char* label, S AmpereLiteConfig::*sec, float S::*m, float lo, float hi) {
  return {mod, key, label, Kind::SliderFloat, fmtFloat(lo), fmtFloat(hi), [=](const AmpereLiteConfig& c) { return fmtFloat((c.*sec).*m); },
          [=](AmpereLiteConfig& c, const std::string& v) { (c.*sec).*m = std::clamp(parseFloat(v, (c.*sec).*m), lo, hi); }};
}

template <class S> ModuleDef M(const char* id, const char* title, const char* desc, S AmpereLiteConfig::*sec, bool S::*en) {
  return {id, title, desc, [=](const AmpereLiteConfig& c) { return (c.*sec).*en; }, [=](AmpereLiteConfig& c, bool v) { (c.*sec).*en = v; }};
}

inline const std::vector<ModuleDef>& modules() {
  static const std::vector<ModuleDef> m = {
    M("amperelite.general", "Ampere Lite - General", "Master switch and diagnostics.", &AmpereLiteConfig::general, &GeneralConfig::enabled),
    M("amperelite.lod", "Ampere Lite - LOD Terrain", "Distant terrain levels, VRAM pool and disk cache.", &AmpereLiteConfig::lod, &LodConfig::enabled),
    M("amperelite.distant", "Ampere Lite - Distant Generation", "Provisional LOD for ungenerated chunks (<= 2x vanilla distance).", &AmpereLiteConfig::distantGeneration, &DistantGenConfig::enabled),
    M("amperelite.culling", "Ampere Lite - Culling", "Frustum, HZB, GPU-driven indirect draws, temporal reuse, occlusion queries.", &AmpereLiteConfig::culling, &CullingConfig::frustum),
    M("amperelite.prepass", "Ampere Lite - Depth Prepass", "Two-phase depth/colour rendering, predictive Early-Z.", &AmpereLiteConfig::prepass, &PrepassConfig::depthPrepass),
    M("amperelite.entities", "Ampere Lite - Entities", "Partial visibility, instancing, meshlet culling.", &AmpereLiteConfig::entities, &EntityConfig::visibilityTester),
    M("amperelite.speculative", "Ampere Lite - Speculative Cache", "Bitmask occupancy cache (real chunks).", &AmpereLiteConfig::speculative, &SpeculativeConfig::bitmaskCache),
    M("amperelite.adaptive", "Ampere Lite - Adaptive Quality", "Frame-time driven distance and resolution scaling.", &AmpereLiteConfig::adaptive, &AdaptiveConfig::enabled),
    M("amperelite.power", "Ampere Lite - Thermal & Battery", "Reduce load before the OS throttles.", &AmpereLiteConfig::power, &PowerConfig::thermalAware),
    M("amperelite.sleep", "Ampere Lite - Sleep Detection", "Skip culling when nothing moves.", &AmpereLiteConfig::sleep, &SleepConfig::enabled),
    M("amperelite.prefetch", "Ampere Lite - Predictive Prefetch", "Load LODs ahead of fast movement.", &AmpereLiteConfig::prefetch, &PrefetchConfig::enabled),
    M("amperelite.textures", "Ampere Lite - Textures", "ASTC compression and sparse virtual textures.", &AmpereLiteConfig::textures, &TextureConfig::astc),
    M("amperelite.memory", "Ampere Lite - Memory Pressure", "React to Android onTrimMemory (optional, default on).", &AmpereLiteConfig::memoryPressure, &MemoryPressureConfig::enabled),
  };
  return m;
}

// Selecting a preset (1..3) applies a group of tuning values once; 0 = custom leaves everything as the user set it.
inline Binding presetBinding() {
  return {"amperelite.general", "preset", "Preset (0 custom, 1 battery, 2 balanced, 3 smooth)", Kind::SliderInt, "0", "3",
          [](const AmpereLiteConfig& c) { return std::to_string(c.general.preset); },
          [](AmpereLiteConfig& c, const std::string& v) { int p = std::clamp(parseInt(v, c.general.preset), 0, 3); if (p != c.general.preset) { c.general.preset = p; applyPreset(c, p); } }};
}

inline const std::vector<Binding>& bindings() {
  static const std::vector<Binding> b = {
    B("amperelite.general", "debugOverlay", "Debug stats in log", &AmpereLiteConfig::general, &GeneralConfig::debugOverlay),
    B("amperelite.general", "verboseLog", "Verbose log", &AmpereLiteConfig::general, &GeneralConfig::verboseLog),
    B("amperelite.general", "deviceProfile", "Auto device profile (Mali / PowerVR caps)", &AmpereLiteConfig::general, &GeneralConfig::deviceProfile),
    presetBinding(),
    B("amperelite.general", "workBudgetMs", "Own CPU budget (ms, 0 = off)", &AmpereLiteConfig::general, &GeneralConfig::workBudgetMs, 0.f, 10.f),

    B("amperelite.lod", "distanceChunks", "LOD distance (chunks)", &AmpereLiteConfig::lod, &LodConfig::distanceChunks, 8, 160),
    B("amperelite.lod", "vanillaDistanceChunks", "Vanilla render distance (chunks)", &AmpereLiteConfig::lod, &LodConfig::vanillaDistanceChunks, 2, 64),
    B("amperelite.lod", "levelCount", "LOD levels", &AmpereLiteConfig::lod, &LodConfig::levelCount, 1, 4),
    B("amperelite.lod", "lod1Chunks", "LOD1 starts (chunks)", &AmpereLiteConfig::lod, &LodConfig::lod1Chunks, 1.f, 32.f),
    B("amperelite.lod", "lod2Chunks", "LOD2 starts (chunks)", &AmpereLiteConfig::lod, &LodConfig::lod2Chunks, 2.f, 64.f),
    B("amperelite.lod", "lod3Chunks", "LOD3 starts (chunks)", &AmpereLiteConfig::lod, &LodConfig::lod3Chunks, 4.f, 128.f),
    B("amperelite.lod", "fadeWidth", "Fade width", &AmpereLiteConfig::lod, &LodConfig::fadeWidth, 0.f, 1.f),
    B("amperelite.lod", "dynamicDepthBias", "Dynamic depth bias", &AmpereLiteConfig::lod, &LodConfig::dynamicDepthBias),
    B("amperelite.lod", "vramPoolMB", "VRAM pool (MB)", &AmpereLiteConfig::lod, &LodConfig::vramPoolMB, 64, 1024),
    B("amperelite.lod", "cacheMemoryMB", "LOD RAM cache (MB)", &AmpereLiteConfig::lod, &LodConfig::cacheMemoryMB, 8, 512),
    B("amperelite.lod", "persistToDisk", "Save LOD to world folder", &AmpereLiteConfig::lod, &LodConfig::persistToDisk),

    B("amperelite.distant", "maxMultiplier", "Max distance (x vanilla)", &AmpereLiteConfig::distantGeneration, &DistantGenConfig::maxMultiplier, 1.f, 2.f),
    B("amperelite.distant", "tintProvisional", "Tint provisional terrain", &AmpereLiteConfig::distantGeneration, &DistantGenConfig::tintProvisional),
    B("amperelite.distant", "worldSeed", "World seed", &AmpereLiteConfig::distantGeneration, &DistantGenConfig::worldSeed, -2147483647, 2147483647),

    B("amperelite.culling", "frustum", "Frustum culling", &AmpereLiteConfig::culling, &CullingConfig::frustum),
    B("amperelite.culling", "hzb", "HZB occlusion culling", &AmpereLiteConfig::culling, &CullingConfig::hzb),
    B("amperelite.culling", "hzbIntervalFrames", "HZB rebuild interval (frames)", &AmpereLiteConfig::culling, &CullingConfig::hzbIntervalFrames, 1, 8),
    B("amperelite.culling", "gpuDriven", "GPU-driven indirect draws", &AmpereLiteConfig::culling, &CullingConfig::gpuDriven),
    B("amperelite.culling", "temporalReuse", "Temporal occlusion reuse", &AmpereLiteConfig::culling, &CullingConfig::temporalReuse),
    B("amperelite.culling", "temporalMaxReuseFrames", "Max reuse frames", &AmpereLiteConfig::culling, &CullingConfig::temporalMaxReuseFrames, 1, 4),
    B("amperelite.culling", "occlusionQueries", "Pipelined occlusion queries", &AmpereLiteConfig::culling, &CullingConfig::occlusionQueries),
    B("amperelite.culling", "queryLatencyFrames", "Query latency (frames)", &AmpereLiteConfig::culling, &CullingConfig::queryLatencyFrames, 2, 3),
    B("amperelite.culling", "frontToBackSort", "Front-to-back sorting", &AmpereLiteConfig::culling, &CullingConfig::frontToBackSort),
    B("amperelite.culling", "reverseZ", "Game uses reverse-Z", &AmpereLiteConfig::culling, &CullingConfig::reverseZ),

    B("amperelite.prepass", "predictiveEarlyZ", "Predictive Early-Z", &AmpereLiteConfig::prepass, &PrepassConfig::predictiveEarlyZ),

    B("amperelite.entities", "instancing", "Instanced rendering", &AmpereLiteConfig::entities, &EntityConfig::instancing),
    B("amperelite.entities", "meshletCulling", "Meshlet culling", &AmpereLiteConfig::entities, &EntityConfig::meshletCulling),
    B("amperelite.entities", "meshletTriangles", "Meshlet size (triangles)", &AmpereLiteConfig::entities, &EntityConfig::meshletTriangles, 64, 128),
    B("amperelite.entities", "distanceBlocks", "Entity distance (blocks)", &AmpereLiteConfig::entities, &EntityConfig::distanceBlocks, 16.f, 256.f),

    B("amperelite.speculative", "distanceChunks", "Speculative distance (chunks)", &AmpereLiteConfig::speculative, &SpeculativeConfig::distanceChunks, 2, 48),
    B("amperelite.speculative", "cacheMemoryMB", "Cache memory (MB)", &AmpereLiteConfig::speculative, &SpeculativeConfig::cacheMemoryMB, 4, 256),

    B("amperelite.adaptive", "targetFps", "Target FPS (0 = use ms below)", &AmpereLiteConfig::adaptive, &AdaptiveConfig::targetFps, 0, 240),
    B("amperelite.adaptive", "targetFrameMs", "Target frame time (ms)", &AmpereLiteConfig::adaptive, &AdaptiveConfig::targetFrameMs, 8.f, 50.f),
    B("amperelite.adaptive", "windowFrames", "Window (frames)", &AmpereLiteConfig::adaptive, &AdaptiveConfig::windowFrames, 20, 300),
    B("amperelite.adaptive", "dynamicResolution", "Dynamic resolution", &AmpereLiteConfig::adaptive, &AdaptiveConfig::dynamicResolution),
    B("amperelite.adaptive", "applyDynamicResolution", "Apply to game (needs Upscaling on)", &AmpereLiteConfig::gameBridge, &GameBridgeConfig::applyDynamicResolution),
    B("amperelite.adaptive", "sniffGlMatrices", "Camera from GL matrices", &AmpereLiteConfig::gameBridge, &GameBridgeConfig::sniffGlMatrices),
    B("amperelite.adaptive", "minResolutionScale", "Min resolution scale", &AmpereLiteConfig::adaptive, &AdaptiveConfig::minResolutionScale, 0.3f, 1.f),
    B("amperelite.adaptive", "minLodScale", "Min LOD scale", &AmpereLiteConfig::adaptive, &AdaptiveConfig::minLodScale, 0.1f, 1.f),
    B("amperelite.adaptive", "minEntityScale", "Min entity scale", &AmpereLiteConfig::adaptive, &AdaptiveConfig::minEntityScale, 0.1f, 1.f),

    B("amperelite.power", "batteryAware", "Battery aware", &AmpereLiteConfig::power, &PowerConfig::batteryAware),
    B("amperelite.power", "lowBatteryPercent", "Low battery (%)", &AmpereLiteConfig::power, &PowerConfig::lowBatteryPercent, 5, 50),
    B("amperelite.power", "strictThermal", "Strict thermal curve", &AmpereLiteConfig::power, &PowerConfig::strictThermal),
    B("amperelite.power", "respectPowerSave", "Respect power-save mode", &AmpereLiteConfig::power, &PowerConfig::respectPowerSave),

    B("amperelite.sleep", "rotationThresholdRad", "Rotation threshold (rad)", &AmpereLiteConfig::sleep, &SleepConfig::rotationThresholdRad, 0.001f, 0.1f),
    B("amperelite.sleep", "translationThresholdBlocks", "Translation threshold (blocks)", &AmpereLiteConfig::sleep, &SleepConfig::translationThresholdBlocks, 0.01f, 1.f),
    B("amperelite.sleep", "framesToSleep", "Frames until sleep", &AmpereLiteConfig::sleep, &SleepConfig::framesToSleep, 2, 60),

    B("amperelite.prefetch", "lookAheadSeconds", "Look-ahead (s)", &AmpereLiteConfig::prefetch, &PrefetchConfig::lookAheadSeconds, 0.5f, 6.f),
    B("amperelite.prefetch", "maxChunksPerFrame", "Chunks per frame", &AmpereLiteConfig::prefetch, &PrefetchConfig::maxChunksPerFrame, 1, 32),

    B("amperelite.textures", "astcBlock", "ASTC block (4 or 6)", &AmpereLiteConfig::textures, &TextureConfig::astcBlock, 4, 6),
    B("amperelite.textures", "sparseVirtualTextures", "Sparse virtual textures", &AmpereLiteConfig::textures, &TextureConfig::sparseVirtualTextures),
    B("amperelite.textures", "svtPoolMB", "SVT pool (MB)", &AmpereLiteConfig::textures, &TextureConfig::svtPoolMB, 8, 128),
  };
  return b;
}

}  // namespace fl::menu
