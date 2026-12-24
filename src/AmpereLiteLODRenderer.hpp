// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// LOD terrain renderer: fixed VRAM pool with LRU eviction, async mesh builds (Priority::Lowest), dithered
// cross-fade between levels, dynamic depth bias, GPU-driven culling + HZB, ASTC virtual-texture colour map.
#include <deque>
#include <functional>
#include <mutex>
#include <unordered_map>
#include "Config.hpp"
#include "GPUCullingPipeline.hpp"
#include "HZBOcclusionCuller.hpp"
#include "JobSystem.hpp"
#include "LODMeshBuilder.hpp"
#include "SparseVirtualTextureManager.hpp"
#include "WorldLODCache.hpp"

namespace fl {

struct FrameView {
  Vec3 camPos;
  Mat4 view, proj;
  int width = 0, height = 0;
  int vanillaRadiusChunks = 12;
  uint64_t frame = 0;
  bool reverseZ = false;
  float fogColor[3] = {0.7f, 0.8f, 1.0f};
  std::function<bool(int cx, int cz)> isRealChunkLoaded;   // true when the vanilla renderer owns this chunk
  std::function<bool(int cx, int cz)> likelyVisible;       // speculative occlusion-query verdict (null = always)
  Mat4 viewProjRelative() const { Mat4 v = view; v.at(0, 3) = v.at(1, 3) = v.at(2, 3) = 0; return proj * v; }
};

class FreeList {   // first-fit allocator with coalescing; units are vertices or indices
 public:
  void reset(uint32_t capacity) { mFree.clear(); mFree.push_back({0, capacity}); mUsed = 0; mCap = capacity; }
  bool alloc(uint32_t n, uint32_t& off);
  void free(uint32_t off, uint32_t n);
  uint32_t used() const { return mUsed; }
  uint32_t capacity() const { return mCap; }
 private:
  struct Span { uint32_t off, len; };
  std::vector<Span> mFree; uint32_t mUsed = 0, mCap = 0;
};

class AmpereLiteLODRenderer {
 public:
  struct Stats { size_t residentMeshes = 0, bytesUsed = 0, bytesBudget = 0, candidates = 0, trianglesResident = 0, pendingBuilds = 0, evictions = 0, svtTiles = 0; };

  AmpereLiteLODRenderer(WorldLODCache& cache, JobSystem& jobs, QualityState& q, GPUCullingPipeline& cull, SparseVirtualTextureManager& svt)
      : mCache(cache), mJobs(jobs), mQuality(q), mCull(cull), mSvt(svt) {}
  bool init(const AmpereLiteConfig& cfg);
  void shutdown();
  bool ready() const { return mReady; }
  void configure(const AmpereLiteConfig& cfg) { std::lock_guard<std::mutex> l(mCfgMutex); mCfg = cfg; }
  // Thread-safe: a column (real or provisional) was written to the cache.
  void onColumnReady(int cx, int cz, bool provisional);
  // Per frame on the render thread: select, schedule builds, upload finished meshes, run culling dispatch.
  void update(const FrameView& v, const HZBOcclusionCuller* hzb);
  void drawDepth(const FrameView& v);       // depth-only prepass over the surviving draws
  void drawColor(const FrameView& v, bool depthEqual);
  // Warm chunks (from PredictivePrefetcher) so their meshes exist before they enter the frustum.
  void prefetch(const std::vector<uint64_t>& keys, const FrameView& v);
  void flushBudget();                       // evict until under the (possibly reduced) VRAM budget
  Stats stats() const;
  // Chunks drawn last frame (for SVT requests, prefetch and tests).
  const std::vector<uint64_t>& visibleChunks() const { return mVisibleKeys; }
  const std::vector<std::pair<float, float>>& visibleYRanges() const { return mVisibleY; }   // world-space y0,y1, parallel to visibleChunks()
  bool drawnThisFrame() const { return !mDraws.empty(); }
  static int levelForDistance(float bandChunks, const LodConfig& c, float scale, int prevLevel);

 private:
  struct Slot { uint32_t vOff = 0, vCount = 0, iOff = 0, iCount = 0; bool valid = false; };
  struct Entry {
    uint64_t key = 0; int cx = 0, cz = 0; uint32_t id = 0;
    Slot cur, prev; int curLevel = -1, prevLevel = -1, wantLevel = 0, buildingLevel = -1; bool curProv = false;
    float y0 = 0, y1 = 0, prevY0 = 0, prevY1 = 0; uint64_t lastUsed = 0; uint32_t version = 0, wantedVersion = 1;
    int transitionFrames = 0; float realFade = 0; bool realLoaded = false; float dist = 0; uint32_t emptyVersion = 0;   // emptyVersion: data version known to mesh to nothing
  };
  struct Ready { uint64_t key; int level; uint32_t version; LODMesh mesh; };
  struct Draw { uint32_t entry; bool prev; float origin[3]; float fade; int invert; float edge; SparseVirtualTextureManager::Binding tile; };

  bool allocSlot(Slot& s, uint32_t verts, uint32_t idx, uint64_t frame, uint64_t protectFrame);
  void freeSlot(Slot& s);
  void evictOne(uint64_t protectFrame, bool& ok);
  void scanGrid(const FrameView& v, const AmpereLiteConfig& cfg);
  void scheduleBuild(Entry& e, int level);
  void uploadReady(uint64_t frame, size_t budgetBytes);
  void drawPass(const FrameView& v, bool depthOnly, bool depthEqual);

  WorldLODCache& mCache; JobSystem& mJobs; QualityState& mQuality; GPUCullingPipeline& mCull; SparseVirtualTextureManager& mSvt;
  AmpereLiteConfig mCfg; std::mutex mCfgMutex; bool mReady = false;
  gl::Program mColor, mDepth; GLuint mVao = 0; gl::Buffer mVbo, mIbo, mCpuCmds;
  FreeList mVFree, mIFree; size_t mBudgetBytes = 0;
  std::unordered_map<uint64_t, Entry> mEntries; std::unordered_map<uint64_t, uint64_t> mMissing;   // key -> frame checked
  std::vector<uint32_t> mFreeIds; uint32_t mNextId = 0;
  std::mutex mReadyMutex; std::deque<Ready> mReadyQueue; std::atomic<size_t> mBuilding{0};
  std::mutex mDirtyMutex; std::vector<uint64_t> mDirty;
  std::vector<Draw> mDraws; std::vector<uint64_t> mVisibleKeys; std::vector<std::pair<float, float>> mVisibleY;
  int mLastCx = INT32_MIN, mLastCz = INT32_MIN; uint64_t mLastScan = 0; size_t mEvictions = 0; size_t mCandidates = 0; size_t mTris = 0;
  bool mUsedGpuCull = false; uint64_t mFrame = 0; Vec3 mCamForDraw;
};

}  // namespace fl
