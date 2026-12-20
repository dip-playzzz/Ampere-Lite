// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// AmpereLite configuration. One struct per optimisation family so the Mod Menu and the launcher's
// config UI (generated from the JSON schema) expose them as separate, independent groups.
#include <string>
#include <vector>

namespace fl {

struct GeneralConfig {
  bool enabled = true;
  bool debugOverlay = false;
  bool verboseLog = false;
  bool deviceProfile = true;
  int preset = 0;                   // 0 custom, 1 battery saver, 2 balanced, 3 smooth (90/120 Hz); applied once when selected in the menu
  float workBudgetMs = 2.5f;        // CPU ms per frame the mod itself may spend; above it for ~1.5 s the mod lowers its own LOD work (0 = off)        // auto-detect the GPU and cap settings to what it can sustain (e.g. Mali-G57 / Dimensity 6300)
};
struct LodConfig {
  bool enabled = true;
  int distanceChunks = 48;          // outer LOD radius, in chunks
  int vanillaDistanceChunks = 12;   // game render distance in chunks (inner LOD radius)
  int levelCount = 4;               // LOD0..LOD3
  float lod1Chunks = 4.f;           // distances (chunks beyond vanilla radius) where level changes
  float lod2Chunks = 12.f;
  float lod3Chunks = 24.f;
  float fadeWidth = 0.15f;          // fraction of the band used for dithered cross-fade
  bool dynamicDepthBias = true;
  int vramPoolMB = 512;
  int cacheMemoryMB = 64;           // in-RAM LOD cache (independent of the speculative bitmask cache)
  bool persistToDisk = true;
};
struct DistantGenConfig {
  bool enabled = false;
  float maxMultiplier = 2.0f;       // <= 2x vanilla distance
  bool tintProvisional = true;
  int worldSeed = 0;
};
struct CullingConfig {
  bool frustum = true;
  bool hzb = true;
  int hzbIntervalFrames = 2;
  bool gpuDriven = true;
  bool temporalReuse = true;
  int temporalMaxReuseFrames = 2;
  bool occlusionQueries = true;
  int queryLatencyFrames = 3;
  bool frontToBackSort = true;
  bool reverseZ = false;
};
struct PrepassConfig {
  bool depthPrepass = true;
  bool predictiveEarlyZ = true;
};
struct EntityConfig {
  bool visibilityTester = true;     // partial-visibility test
  bool instancing = true;
  bool meshletCulling = true;
  int meshletTriangles = 96;        // 64..128
  float distanceBlocks = 96.f;
  bool skipEntitiesInLod = true;    // always true by spec; exposed for debugging
};
struct SpeculativeConfig {
  bool bitmaskCache = true;
  int distanceChunks = 12;
  int cacheMemoryMB = 32;
};
struct AdaptiveConfig {
  bool enabled = true;
  float targetFrameMs = 16.6f;
  int targetFps = 0;                // > 0 overrides targetFrameMs with 1000 / targetFps (e.g. 45, 60, 90)
  int windowFrames = 90;
  bool dynamicResolution = true;
  float minResolutionScale = 0.6f;
  float minLodScale = 0.4f;
  float minEntityScale = 0.5f;
};
struct PowerConfig {
  bool thermalAware = true;
  bool batteryAware = true;
  int lowBatteryPercent = 20;
  bool respectPowerSave = true;
  bool strictThermal = false;       // stricter throttling curve for SoCs that heat up fast (set automatically by the device profile)
};
struct SleepConfig {
  bool enabled = true;
  float rotationThresholdRad = 0.01f;
  float translationThresholdBlocks = 0.1f;
  int framesToSleep = 6;
};
struct PrefetchConfig {
  bool enabled = true;
  float lookAheadSeconds = 2.5f;
  int maxChunksPerFrame = 8;
};
struct TextureConfig {
  bool astc = true;
  int astcBlock = 6;                // 4 or 6
  bool sparseVirtualTextures = true;
  int svtPoolMB = 32;
};
struct MemoryPressureConfig {
  bool enabled = true;              // user can disable completely
};
struct GameBridgeConfig {
  // Hooks need per-version signatures. Every signature field is an ordered LIST of byte patterns ("AA ?? BB", '?' or '??' = wildcard);
  // the resolver tries them in order and uses the first one that matches (preferring unique matches). Empty list = not configured.
  std::vector<std::string> cameraSignatures;      // function that receives a struct holding view/proj matrices in arg0
  std::vector<std::string> chunkLoadedSignatures; // function called with LevelChunk* in arg0 once a chunk is fully loaded
  std::vector<std::string> dynamicResolutionSignatures; // mce::framebuilder::DynamicResolutionController::update(this, double, double)
  std::string cameraSignature;      // legacy single-signature fields (appended to the lists above)
  std::string chunkLoadedSignature;
  int viewMatrixOffset = -1;        // float[16] column-major, byte offset from arg0 of the camera function; -1 = auto-discover at runtime
  int projMatrixOffset = -1;
  int cameraPosOffset = -1;         // float[3] world position (optional; derived from view matrix when -1)
  int chunkPosOffset = -1;          // int32 cx, cz (consecutive) relative to LevelChunk*
  int chunkHeightmapOffset = -1;    // uint16[256] (index z*16+x, blocks above world min) relative to LevelChunk*
  int chunkColorMapOffset = -1;     // uint16 RGB565[256] relative to LevelChunk*
  bool sniffGlMatrices = true;      // signature-free camera: recognise projection/view matrices in glUniformMatrix4fv / UBO uploads
  bool autoDiscoverCameraOffsets = true; // when the camera hook has no offsets, search arg0's struct for the matrices
  bool applyDynamicResolution = true;    // write AdaptiveQualityManager's resolution scale into the game's dynamic-resolution controller
  std::string worldDirectory;       // empty = auto-detect the most recently played world
  std::string libraryName = "libminecraftpe.so";
};

struct AmpereLiteConfig {
  int version = 1;
  GeneralConfig general;
  LodConfig lod;
  DistantGenConfig distantGeneration;
  CullingConfig culling;
  PrepassConfig prepass;
  EntityConfig entities;
  SpeculativeConfig speculative;
  AdaptiveConfig adaptive;
  PowerConfig power;
  SleepConfig sleep;
  PrefetchConfig prefetch;
  TextureConfig textures;
  MemoryPressureConfig memoryPressure;
  GameBridgeConfig gameBridge;
};

// The scene-end pass (LOD, HZB, culling, prepass) is triggered by the early-Z hook watching the game's depth invalidation.
// The hook must stay on whenever anything depends on that pass; device profiles may switch features off but never this trigger.
inline bool sceneEndDetectionWanted(const AmpereLiteConfig& c) { return c.lod.enabled || c.prepass.predictiveEarlyZ || c.culling.hzb; }

}  // namespace fl
