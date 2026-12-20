// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
#include <atomic>
// Top-level orchestrator. Owns every subsystem and runs the frame:
//   onSwapBuffers()  -> frame boundary: timing, adaptive quality, sleep bookkeeping, deferred config
//   onSceneEnd()     -> the 3D pass just finished (depth valid): HZB capture -> LOD select/cull -> prepass -> colour
#include <filesystem>
#include <memory>
#include <mutex>
#include <unordered_set>
#include "AdaptiveQualityManager.hpp"
#include "BitmaskOccupancyCache.hpp"
#include "Config.hpp"
#include "WorkGovernor.hpp"
#include "DeviceProfile.hpp"
#include "DepthPrepassRenderer.hpp"
#include "DistantGeneration.hpp"
#include "EntityVisibilityTester.hpp"
#include "AmpereLiteLODRenderer.hpp"
#include "GPUCullingPipeline.hpp"
#include "HZBOcclusionCuller.hpp"
#include "InstancedEntityRenderer.hpp"
#include "JobSystem.hpp"
#include "LODChunkGenerator.hpp"
#include "MemoryPressureHandler.hpp"
#include "PredictiveEarlyZHook.hpp"
#include "PredictivePrefetcher.hpp"
#include "SleepDetector.hpp"
#include "SparseVirtualTextureManager.hpp"
#include "ThermalBatteryMonitor.hpp"
#include "WorldLODCache.hpp"

namespace fl {

class AmpereLiteRenderer {
 public:
  AmpereLiteRenderer();
  ~AmpereLiteRenderer();
  bool init(JavaVM* vm, const std::filesystem::path& dataDir, const AmpereLiteConfig& cfg);
  void shutdown();
  // GL objects may only be deleted on the render thread (the thread with the GL context). disable() calls requestGlRelease(), the render
  // thread frees everything at its next swap, and waitGlReleased() returns once that happened (false = the game is not rendering).
  void requestGlRelease() { mGlReleaseRequested = true; }
  bool waitGlReleased(int timeoutMs);
  void applyConfig(const AmpereLiteConfig& cfg);               // any thread
  AmpereLiteConfig config() const { std::lock_guard<std::mutex> l(mCfgMutex); return mPending; }

  // ---- feeds from the game bridge
  void setCamera(const Mat4& view, const Mat4& proj);
  void onChunkLoaded(const ChunkSnapshot& snap);
  void setWorldDirectory(const std::string& dir);
  // ---- frame hooks (render thread, GL context current)
  void onSwapBuffers();
  void onSceneEnd(GLuint fbo, int w, int h);

  PredictiveEarlyZHook& earlyZ() { return mEarlyZ; }
  InstancedEntityRenderer& entities() { return mInstanced; }
  EntityVisibilityTester& entityTester() { return mEntityTester; }
  EntityVisibilityTester::Context entityContext(int w, int h);
  QualityState& quality() { return mQuality; }
  MemoryPressureHandler& memory() { return mMemory; }
  ThermalBatteryMonitor& thermal() { return mThermal; }
  AdaptiveQualityManager& adaptive() { return mAdaptive; }
  BitmaskOccupancyCache& bitmaskCache() { return mBitmask; }
  AmpereLiteLODRenderer& lod() { return mLod; }
  WorldLODCache& lodCache() { return mCache; }
  std::string statusLine() const;
  bool glReady() const { return mGlReady; }
  bool hasCamera() const { return mHaveCamera; }

 private:
  void applyPendingConfig();
  bool initGl();
  void openDefaultWorldIfNeeded();
  bool isRealLoaded(int cx, int cz) const;

  mutable std::mutex mCfgMutex; AmpereLiteConfig mPending, mCfg; std::atomic<bool> mCfgDirty{false};
  JavaVM* mVm = nullptr; std::filesystem::path mDataDir;
  QualityState mQuality; JobSystem mJobs; WorldLODCache mCache; LODChunkGenerator mGenerator; DistantGeneration mDistant;
  HZBOcclusionCuller mHzb; GPUCullingPipeline mCull; SparseVirtualTextureManager mSvt; AmpereLiteLODRenderer mLod;
  DepthPrepassRenderer mPrepass; AdaptiveQualityManager mAdaptive; ThermalBatteryMonitor mThermal; MemoryPressureHandler mMemory;
  SleepDetector mSleep; PredictivePrefetcher mPrefetch; BitmaskOccupancyCache mBitmask; EntityVisibilityTester mEntityTester;
  InstancedEntityRenderer mInstanced; PredictiveEarlyZHook mEarlyZ;

  std::mutex mCamMutex; Mat4 mView, mProj; std::atomic<bool> mHaveCamera{false};
  std::mutex mChunkMutex; std::unordered_set<uint64_t> mRealChunks;
  DeviceClass mDevice = DeviceClass::Generic;
  std::atomic<bool> mGlReleaseRequested{false}, mGlLive{false};   // mGlLive: GL resources exist and still have to be freed
  void releaseGl();                                                // render thread only
  bool mGlReady = false, mGlTried = false, mWorldOpen = false, mBaseReady = false;
  std::atomic<uint64_t> mChunkEvents{0};   // real chunk-loaded events seen (0 = the chunk hook is not delivering)
  std::atomic<bool> mActive{false};         // true once the LOD pipeline has data and is running
  std::atomic<bool> mMaintBusy{false}; uint64_t mLastMaintFrame = 0;   // periodic LOD-cache flush + trim (one background job at a time)
  WorkGovernor mGov; float mSelfCap = 1.f;   // keeps the mod's own CPU time under general.workBudgetMs
  double mLastObserveMs = 0; double mWorkMsEma = 0; uint64_t mIdleFrames = 0; bool mIdleLogged = false;
  uint64_t mFrame = 0; double mLastSwapMs = 0; uint64_t mLastWorldTry = 0;
  Vec3 mLastCamPos; Mat4 mLastViewProjRel; int mLastW = 0, mLastH = 0;
  double mSceneMsAcc = 0; PowerDecision mPower;
};

}  // namespace fl
