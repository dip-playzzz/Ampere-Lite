// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Speculative bitmask cache for REAL chunks only (independent from the LOD cache). Each 16^3 section stores
//  - a 64-bit coarse opaque mask (4x4x4 cells of 4^3 blocks, bit set = fully opaque),
//  - a 15-bit face-to-face connectivity mask (which pairs of section faces are connected through non-opaque
//    blocks): the data behind the occlusion graph (cave culling),
//  - the last visibility verdict, reused speculatively for a few frames.
#include <list>
#include <unordered_map>
#include <vector>
#include "Common.hpp"
#include "Config.hpp"

namespace fl {

enum Face : int { FaceDown = 0, FaceUp, FaceNorth, FaceSouth, FaceWest, FaceEast };

struct SectionBits {
  uint64_t opaque4 = 0;             // coarse 4x4x4 mask, index (y*4+z)*4+x
  uint16_t connectivity = 0;        // bit pairIndex(a,b)
  bool allOpaque() const { return opaque4 == ~0ull; }
  bool allAir() const { return opaque4 == 0; }
  static int pairIndex(int a, int b) { if (a > b) std::swap(a, b); return a * 6 - a * (a + 1) / 2 + (b - a - 1); }   // 0..14
  bool connected(int a, int b) const { return a == b || (connectivity >> pairIndex(a, b)) & 1; }
};

class BitmaskOccupancyCache {
 public:
  explicit BitmaskOccupancyCache(size_t budgetBytes = 32u << 20) : mBudget(budgetBytes) {}
  void configure(const SpeculativeConfig& c) { mBudget = size_t(std::max(1, c.cacheMemoryMB)) << 20; mEnabled = c.bitmaskCache; }
  // opaque: 4096 bytes (index (y*16+z)*16+x), non-zero = opaque block.
  static SectionBits compute(const uint8_t* opaque);
  void put(int cx, int sy, int cz, const SectionBits& bits);
  bool get(int cx, int sy, int cz, SectionBits& out);
  void invalidate(int cx, int sy, int cz);
  void invalidateChunk(int cx, int cz);
  // Speculative visibility: last verdict valid for `ttl` frames; 0 = unknown/expired.
  void setVisible(int cx, int sy, int cz, bool vis, uint64_t frame);
  int speculativeVisible(int cx, int sy, int cz, uint64_t frame, int ttl) const;   // -1 unknown, 0 hidden, 1 visible
  size_t size() const { return mMap.size(); }
  size_t bytes() const { return mMap.size() * (sizeof(Node) + 48); }
  // Occlusion-graph BFS from the camera section: returns visible section keys (cx, sy, cz packed in key()).
  struct Query { int camCx, camSy, camCz, radiusSections; Frustum frustum; };
  std::vector<uint64_t> traverse(const Query& q);
  static uint64_t key(int cx, int sy, int cz) { return (uint64_t(uint32_t(cx) & 0xFFFFFF) << 40) | (uint64_t(uint32_t(sy) & 0xFFFF) << 24) | (uint64_t(uint32_t(cz)) & 0xFFFFFF); }
  static void unpack(uint64_t k, int& cx, int& sy, int& cz);
 private:
  struct Node { SectionBits bits; bool hasVis = false, vis = false; uint64_t visFrame = 0; std::list<uint64_t>::iterator lru; };
  void touch(Node& n, uint64_t k); void evict();
  std::unordered_map<uint64_t, Node> mMap; std::list<uint64_t> mLru; size_t mBudget; bool mEnabled = true;
};

}  // namespace fl
