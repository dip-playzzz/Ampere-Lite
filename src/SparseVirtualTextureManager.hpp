// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Software sparse virtual texture for the distant-terrain colour map. The virtual space is the whole world
// (1 texel = 4x4 blocks); only tiles covering LOD chunks that are on screen are resident in a fixed ASTC
// atlas (LRU). With GL_EXT_sparse_texture present the atlas could be made sparse, but the software
// page-table is portable and keeps the same footprint guarantees.
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include "Config.hpp"
#include "GL.hpp"
#include "JobSystem.hpp"
#include "WorldLODCache.hpp"

namespace fl {

class SparseVirtualTextureManager {
 public:
  static constexpr int kTileChunks = 16;              // tile = 16x16 chunks = 256x256 blocks
  static constexpr int kTileTexels = 64;              // 4 blocks per texel

  struct Binding { bool resident = false; float originPx[2] = {0, 0}; float chunkOffsetBlocks[2] = {0, 0}; };

  SparseVirtualTextureManager(WorldLODCache& c, JobSystem& j) : mCache(c), mJobs(j) {}
  bool init(const TextureConfig& cfg);                // needs ASTC; returns false (feature off) otherwise
  void shutdown();
  bool enabled() const { return mEnabled; }
  // Mark the chunks visible this frame; non-resident tiles are generated asynchronously (nearest first).
  void request(const std::vector<uint64_t>& visibleChunkKeys, int camCx, int camCz, uint64_t frame);
  void update(uint64_t frame, int maxUploadsPerFrame = 2);   // main/GL thread: upload finished tiles, evict LRU
  Binding lookup(int cx, int cz) const;
  GLuint atlas() const { return mAtlas; }
  int atlasWidth() const { return mAtlasW; }
  size_t residentTiles() const { return mResident.size(); }
  size_t capacityTiles() const { return size_t(mCapacity); }
  // CPU: build one tile as RGBA8 (kTileTexels^2) from the cache; missing chunks stay transparent.
  static void buildTileRGBA(WorldLODCache& cache, int tx, int tz, std::vector<uint8_t>& rgba, bool* anyData = nullptr);
  int tileStridePx() const { return mTilePx; }

 private:
  struct Resident { int slot; uint64_t lastUsed; };
  struct Ready { uint64_t key; std::vector<uint8_t> data; };
  static uint64_t tileKey(int tx, int tz) { return chunkKey(tx, tz); }
  WorldLODCache& mCache; JobSystem& mJobs; bool mEnabled = false; int mBlock = 6, mTilePx = 66, mCapacity = 0, mPerRow = 0, mAtlasW = 0;
  GLuint mAtlas = 0;
  std::unordered_map<uint64_t, Resident> mResident; std::unordered_set<uint64_t> mPending;
  std::vector<int> mFreeSlots; std::vector<Ready> mReady; std::mutex mMutex;
  std::unordered_set<uint64_t> mNeeded;
};

}  // namespace fl
