// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "WorldLODCache.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
extern "C" {
#include "../third_party/lz4.h"
#include "../third_party/lz4hc.h"
}

namespace fl {
namespace fs = std::filesystem;

namespace {
constexpr size_t kRawSize = 1 + 2 + 512 * 2 + 192;  // flags + biome + (hi/lo planes of height & color) + occ
void put16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(uint8_t(x)); v.push_back(uint8_t(x >> 8)); }
}  // namespace

void WorldLODCache::encode(const LODColumn& c, std::vector<uint8_t>& out) {
  // Planar layout (all low bytes, then all high bytes) compresses far better with LZ4 on smooth terrain.
  std::vector<uint8_t> raw; raw.reserve(kRawSize);
  raw.push_back(c.flags); put16(raw, c.biomeColor);
  for (int i = 0; i < 256; ++i) raw.push_back(uint8_t(c.height[i]));
  for (int i = 0; i < 256; ++i) raw.push_back(uint8_t(c.height[i] >> 8));
  for (int i = 0; i < 256; ++i) raw.push_back(uint8_t(c.color[i]));
  for (int i = 0; i < 256; ++i) raw.push_back(uint8_t(c.color[i] >> 8));
  for (int s = 0; s < 16; ++s) for (int w = 0; w < 3; ++w) { uint32_t v = c.occ[s][w]; for (int b = 0; b < 4; ++b) raw.push_back(uint8_t(v >> (8 * b))); }
  out.resize(size_t(LZ4_compressBound(int(raw.size()))));
  int n = LZ4_compress_HC(reinterpret_cast<const char*>(raw.data()), reinterpret_cast<char*>(out.data()), int(raw.size()), int(out.size()), 9);
  out.resize(n > 0 ? size_t(n) : 0);
}

bool WorldLODCache::decode(const uint8_t* data, size_t n, LODColumn& c) {
  uint8_t raw[kRawSize];
  int r = LZ4_decompress_safe(reinterpret_cast<const char*>(data), reinterpret_cast<char*>(raw), int(n), int(kRawSize));
  if (r != int(kRawSize)) return false;
  const uint8_t* p = raw;
  c.flags = *p++; c.biomeColor = uint16_t(p[0] | (p[1] << 8)); p += 2;
  for (int i = 0; i < 256; ++i) c.height[i] = p[i];
  for (int i = 0; i < 256; ++i) c.height[i] |= uint16_t(p[256 + i] << 8);
  p += 512;
  for (int i = 0; i < 256; ++i) c.color[i] = p[i];
  for (int i = 0; i < 256; ++i) c.color[i] |= uint16_t(p[256 + i] << 8);
  p += 512;
  for (int s = 0; s < 16; ++s) for (int w = 0; w < 3; ++w) { uint32_t v = 0; for (int b = 0; b < 4; ++b) v |= uint32_t(*p++) << (8 * b); c.occ[s][w] = v; }
  return true;
}

bool WorldLODCache::open(const std::string& worldDir, size_t budget, bool persist) {
  std::lock_guard<std::mutex> l(mMutex);
  mRegions.clear(); mLru.clear();
  mBudget = budget; mPersist = persist; mDir = (fs::path(worldDir) / "amperelite_lod").string();
  if (persist) { std::error_code ec; fs::create_directories(mDir, ec); if (ec) { FL_LOGE("LOD cache: cannot create {}", mDir); mPersist = false; } }
  mOpen = true;
  return true;
}

void WorldLODCache::close() { if (!mOpen) return; flush(); std::lock_guard<std::mutex> l(mMutex); mRegions.clear(); mLru.clear(); mOpen = false; }

std::string WorldLODCache::pathFor(int rx, int rz) const { return mDir + "/r." + std::to_string(rx) + "." + std::to_string(rz) + ".fllod"; }

WorldLODCache::Region& WorldLODCache::regionFor(int rx, int rz) {
  uint64_t k = chunkKey(rx, rz);
  auto it = mRegions.find(k);
  if (it != mRegions.end()) { mLru.splice(mLru.begin(), mLru, it->second->lru); return *it->second; }
  auto r = std::make_unique<Region>(); r->rx = rx; r->rz = rz; r->blobs.resize(kRegionSize * kRegionSize);
  if (mPersist) loadRegionFile(*r);
  mLru.push_front(k); r->lru = mLru.begin();
  auto& ref = *r; mRegions[k] = std::move(r); return ref;
}

bool WorldLODCache::loadRegionFile(Region& r) {
  std::ifstream f(pathFor(r.rx, r.rz), std::ios::binary);
  if (!f) return false;
  uint32_t hdr[2]; f.read(reinterpret_cast<char*>(hdr), 8);
  if (!f || hdr[0] != kMagic || hdr[1] != kVersion) return false;
  struct E { uint32_t off, size; } idx[kRegionSize * kRegionSize];
  f.read(reinterpret_cast<char*>(idx), sizeof(idx));
  if (!f) return false;
  for (int i = 0; i < kRegionSize * kRegionSize; ++i) {
    if (!idx[i].size || idx[i].size > 4096) continue;
    f.seekg(idx[i].off); r.blobs[i].resize(idx[i].size);
    f.read(reinterpret_cast<char*>(r.blobs[i].data()), idx[i].size);
    if (!f) { r.blobs[i].clear(); continue; }
    r.bytes += idx[i].size;
  }
  r.loadedFromDisk = true; ++mDiskLoads; return true;
}

bool WorldLODCache::writeRegionFile(Region& r) {
  struct E { uint32_t off, size; } idx[kRegionSize * kRegionSize] = {};
  uint32_t off = 8 + sizeof(idx);
  for (int i = 0; i < kRegionSize * kRegionSize; ++i) if (!r.blobs[i].empty()) { idx[i] = {off, uint32_t(r.blobs[i].size())}; off += idx[i].size; }
  std::string tmp = pathFor(r.rx, r.rz) + ".tmp";
  { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); if (!f) return false;
    uint32_t hdr[2] = {kMagic, kVersion}; f.write(reinterpret_cast<char*>(hdr), 8); f.write(reinterpret_cast<char*>(idx), sizeof(idx));
    for (auto& b : r.blobs) if (!b.empty()) f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    if (!f.good()) return false; }
  std::error_code ec; fs::rename(tmp, pathFor(r.rx, r.rz), ec);
  if (ec) { fs::remove(pathFor(r.rx, r.rz), ec); ec.clear(); fs::rename(tmp, pathFor(r.rx, r.rz), ec); if (ec) return false; }
  ++mDiskWrites; return true;
}

bool WorldLODCache::get(int cx, int cz, LODColumn& out) {
  std::lock_guard<std::mutex> l(mMutex);
  if (!mOpen) return false;
  Region& r = regionFor(floorDiv(cx, kRegionSize), floorDiv(cz, kRegionSize));
  int i = (cz - r.rz * kRegionSize) * kRegionSize + (cx - r.rx * kRegionSize);
  if (r.blobs[i].empty()) return false;
  if (!decode(r.blobs[i].data(), r.blobs[i].size(), out)) return false;
  out.cx = cx; out.cz = cz; return true;
}

bool WorldLODCache::has(int cx, int cz) {
  std::lock_guard<std::mutex> l(mMutex);
  if (!mOpen) return false;
  Region& r = regionFor(floorDiv(cx, kRegionSize), floorDiv(cz, kRegionSize));
  return !r.blobs[(cz - r.rz * kRegionSize) * kRegionSize + (cx - r.rx * kRegionSize)].empty();
}

bool WorldLODCache::put(const LODColumn& col) {
  std::vector<uint8_t> blob; encode(col, blob);
  if (blob.empty()) return false;
  std::lock_guard<std::mutex> l(mMutex);
  if (!mOpen) return false;
  Region& r = regionFor(floorDiv(col.cx, kRegionSize), floorDiv(col.cz, kRegionSize));
  auto& slot = r.blobs[(col.cz - r.rz * kRegionSize) * kRegionSize + (col.cx - r.rx * kRegionSize)];
  if (!slot.empty() && col.provisional()) {   // provisional never replaces anything already stored
    LODColumn old; if (decode(slot.data(), slot.size(), old) && !old.provisional()) return false;
  }
  r.bytes += blob.size() - slot.size(); slot = std::move(blob); r.dirty = true;
  return true;
}

void WorldLODCache::flush() {
  std::lock_guard<std::mutex> l(mMutex);
  if (!mOpen || !mPersist) return;
  for (auto& [k, r] : mRegions) if (r->dirty && writeRegionFile(*r)) r->dirty = false;
}

void WorldLODCache::setMemoryBudget(size_t b) { std::lock_guard<std::mutex> l(mMutex); mBudget = b; }

void WorldLODCache::trim() {
  std::lock_guard<std::mutex> l(mMutex);
  size_t total = 0; for (auto& [k, r] : mRegions) total += r->bytes;
  for (auto it = mLru.rbegin(); it != mLru.rend() && total > mBudget;) {
    uint64_t k = *it; auto rit = mRegions.find(k); ++it;
    if (rit == mRegions.end() || rit->second->dirty) continue;   // never drop unsaved data
    if (!mPersist) continue;                                     // without disk the RAM copy is the only copy
    total -= rit->second->bytes; mLru.remove(k); mRegions.erase(rit); it = mLru.rbegin();
  }
}

WorldLODCache::Stats WorldLODCache::stats() {
  std::lock_guard<std::mutex> l(mMutex);
  Stats s; s.regionsLoaded = mRegions.size(); s.diskLoads = mDiskLoads; s.diskWrites = mDiskWrites;
  for (auto& [k, r] : mRegions) { s.compressedBytes += r->bytes; for (auto& b : r->blobs) s.columns += !b.empty(); }
  return s;
}

}  // namespace fl
