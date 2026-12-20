// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "BitmaskOccupancyCache.hpp"
#include <queue>

namespace fl {

SectionBits BitmaskOccupancyCache::compute(const uint8_t* opaque) {
  SectionBits r;
  for (int cy = 0; cy < 4; ++cy) for (int cz = 0; cz < 4; ++cz) for (int cx = 0; cx < 4; ++cx) {
    bool full = true;
    for (int y = 0; y < 4 && full; ++y) for (int z = 0; z < 4 && full; ++z) for (int x = 0; x < 4; ++x)
      if (!opaque[((cy * 4 + y) * 16 + cz * 4 + z) * 16 + cx * 4 + x]) { full = false; break; }
    if (full) r.opaque4 |= 1ull << ((cy * 4 + cz) * 4 + cx);
  }
  // Flood fill every connected non-opaque region; faces touched by one region are mutually connected.
  static thread_local std::vector<uint8_t> seen; seen.assign(4096, 0);
  std::vector<int> stack;
  for (int start = 0; start < 4096; ++start) {
    if (opaque[start] || seen[size_t(start)]) continue;
    uint8_t faces = 0; stack.clear(); stack.push_back(start); seen[size_t(start)] = 1;
    while (!stack.empty()) {
      int i = stack.back(); stack.pop_back(); int x = i & 15, z = (i >> 4) & 15, y = i >> 8;
      if (y == 0) faces |= 1u << FaceDown; if (y == 15) faces |= 1u << FaceUp;
      if (z == 0) faces |= 1u << FaceNorth; if (z == 15) faces |= 1u << FaceSouth;
      if (x == 0) faces |= 1u << FaceWest; if (x == 15) faces |= 1u << FaceEast;
      const int nb[6] = {y > 0 ? i - 256 : -1, y < 15 ? i + 256 : -1, z > 0 ? i - 16 : -1, z < 15 ? i + 16 : -1, x > 0 ? i - 1 : -1, x < 15 ? i + 1 : -1};
      for (int n : nb) if (n >= 0 && !opaque[n] && !seen[size_t(n)]) { seen[size_t(n)] = 1; stack.push_back(n); }
    }
    for (int a = 0; a < 6; ++a) for (int b = a + 1; b < 6; ++b) if ((faces >> a & 1) && (faces >> b & 1)) r.connectivity |= uint16_t(1u << SectionBits::pairIndex(a, b));
  }
  return r;
}

void BitmaskOccupancyCache::unpack(uint64_t k, int& cx, int& sy, int& cz) {
  auto sx = [](uint32_t v, int bits) { int s = 32 - bits; return int32_t(v << s) >> s; };
  cx = sx(uint32_t(k >> 40) & 0xFFFFFF, 24); sy = sx(uint32_t(k >> 24) & 0xFFFF, 16); cz = sx(uint32_t(k) & 0xFFFFFF, 24);
}

void BitmaskOccupancyCache::touch(Node& n, uint64_t k) { mLru.erase(n.lru); mLru.push_front(k); n.lru = mLru.begin(); }
void BitmaskOccupancyCache::evict() { while (bytes() > mBudget && !mLru.empty()) { uint64_t k = mLru.back(); mLru.pop_back(); mMap.erase(k); } }

void BitmaskOccupancyCache::put(int cx, int sy, int cz, const SectionBits& b) {
  if (!mEnabled) return; uint64_t k = key(cx, sy, cz); auto it = mMap.find(k);
  if (it == mMap.end()) { mLru.push_front(k); Node n; n.bits = b; n.lru = mLru.begin(); mMap.emplace(k, n); evict(); }
  else { it->second.bits = b; it->second.hasVis = false; touch(it->second, k); }
}
bool BitmaskOccupancyCache::get(int cx, int sy, int cz, SectionBits& out) {
  auto it = mMap.find(key(cx, sy, cz)); if (it == mMap.end()) return false; out = it->second.bits; touch(it->second, it->first); return true;
}
void BitmaskOccupancyCache::invalidate(int cx, int sy, int cz) { uint64_t k = key(cx, sy, cz); auto it = mMap.find(k); if (it != mMap.end()) { mLru.erase(it->second.lru); mMap.erase(it); } }
void BitmaskOccupancyCache::invalidateChunk(int cx, int cz) { for (int sy = -4; sy < 20; ++sy) invalidate(cx, sy, cz); }
void BitmaskOccupancyCache::setVisible(int cx, int sy, int cz, bool v, uint64_t f) { auto it = mMap.find(key(cx, sy, cz)); if (it != mMap.end()) { it->second.hasVis = true; it->second.vis = v; it->second.visFrame = f; } }
int BitmaskOccupancyCache::speculativeVisible(int cx, int sy, int cz, uint64_t f, int ttl) const {
  auto it = mMap.find(key(cx, sy, cz)); if (it == mMap.end() || !it->second.hasVis || f > it->second.visFrame + uint64_t(ttl)) return -1; return it->second.vis ? 1 : 0;
}

std::vector<uint64_t> BitmaskOccupancyCache::traverse(const Query& q) {
  struct Item { int x, y, z; int entryFace; };      // entryFace -1 = camera section
  std::vector<uint64_t> out; std::unordered_map<uint64_t, uint8_t> visited; std::queue<Item> todo;
  todo.push({q.camCx, q.camSy, q.camCz, -1}); visited[key(q.camCx, q.camSy, q.camCz)] = 0x3F;
  static const int dx[6] = {0, 0, 0, 0, -1, 1}, dy[6] = {-1, 1, 0, 0, 0, 0}, dz[6] = {0, 0, -1, 1, 0, 0};
  static const int opp[6] = {FaceUp, FaceDown, FaceSouth, FaceNorth, FaceEast, FaceWest};
  while (!todo.empty()) {
    Item it = todo.front(); todo.pop();
    out.push_back(key(it.x, it.y, it.z));
    SectionBits b; bool known = get(it.x, it.y, it.z, b);
    for (int f = 0; f < 6; ++f) {
      if (it.entryFace >= 0 && known && !b.connected(it.entryFace, f)) continue;     // light cannot go in->out here
      if (it.entryFace >= 0 && it.entryFace == f) continue;
      int nx = it.x + dx[f], ny = it.y + dy[f], nz = it.z + dz[f];
      if (std::max({std::abs(nx - q.camCx), std::abs(ny - q.camSy), std::abs(nz - q.camCz)}) > q.radiusSections) continue;
      AABB box{{float(nx * 16), float(ny * 16), float(nz * 16)}, {float(nx * 16 + 16), float(ny * 16 + 16), float(nz * 16 + 16)}};
      if (!q.frustum.intersects(box)) continue;
      uint64_t k = key(nx, ny, nz); uint8_t& seen = visited[k]; uint8_t bit = uint8_t(1u << opp[f]);
      if (seen & bit) continue; bool first = seen == 0; seen |= bit;
      if (first) todo.push({nx, ny, nz, opp[f]});
    }
  }
  return out;
}

}  // namespace fl
