// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "SparseVirtualTextureManager.hpp"
#include "ASTCTextureCompressor.hpp"
#include <algorithm>

namespace fl {

bool SparseVirtualTextureManager::init(const TextureConfig& cfg) {
  auto& g = gl::api();
  mEnabled = false;
  if (!cfg.sparseVirtualTextures || !gl::ok() || !g.hasASTC) { if (cfg.sparseVirtualTextures) FL_LOGW("SVT: ASTC not supported, virtual texture disabled"); return false; }
  mBlock = ASTCTextureCompressor::normalizeBlock(cfg.astcBlock);
  mTilePx = ((kTileTexels + mBlock - 1) / mBlock) * mBlock;
  size_t tileBytes = ASTCTextureCompressor::compressedSize(mTilePx, mTilePx, mBlock);
  mCapacity = int(std::clamp<size_t>(size_t(cfg.svtPoolMB) * 1024 * 1024 / tileBytes, 16, 4096));
  mPerRow = int(std::ceil(std::sqrt(double(mCapacity)))); mAtlasW = mPerRow * mTilePx;
  GLint maxTex = 0; g.glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
  while (mAtlasW > maxTex && mPerRow > 1) { --mPerRow; mCapacity = mPerRow * mPerRow; mAtlasW = mPerRow * mTilePx; }
  mFreeSlots.clear(); for (int i = mCapacity - 1; i >= 0; --i) mFreeSlots.push_back(i);
  g.glGenTextures(1, &mAtlas); g.glBindTexture(GL_TEXTURE_2D, mAtlas);
  g.glTexStorage2D(GL_TEXTURE_2D, 1, ASTCTextureCompressor::glFormat(mBlock), mAtlasW, mAtlasW);
  g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  mEnabled = true;
  FL_LOGI("SVT: ASTC {}x{}, {} tiles ({}px atlas)", mBlock, mBlock, mCapacity, mAtlasW);
  return true;
}

void SparseVirtualTextureManager::shutdown() {
  if (mAtlas && gl::ok()) gl::api().glDeleteTextures(1, &mAtlas);
  mAtlas = 0; mEnabled = false; mResident.clear(); mPending.clear(); mReady.clear();
}

void SparseVirtualTextureManager::buildTileRGBA(WorldLODCache& cache, int tx, int tz, std::vector<uint8_t>& rgba, bool* any) {
  rgba.assign(size_t(kTileTexels) * kTileTexels * 4, 0); bool got = false;
  for (int dz = 0; dz < kTileChunks; ++dz) for (int dx = 0; dx < kTileChunks; ++dx) {
    LODColumn c; if (!cache.get(tx * kTileChunks + dx, tz * kTileChunks + dz, c)) continue;
    got = true;
    for (int z = 0; z < 4; ++z) for (int x = 0; x < 4; ++x) {        // 4x4 texels per chunk, each = mean of 4x4 blocks
      uint32_t r = 0, g = 0, b = 0;
      for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) { uint8_t rr, gg, bb; unpackRGB565(c.color[(z * 4 + j) * 16 + x * 4 + i], rr, gg, bb); r += rr; g += gg; b += bb; }
      uint8_t* p = rgba.data() + (size_t((dz * 4 + z)) * kTileTexels + size_t(dx * 4 + x)) * 4;
      p[0] = uint8_t(r / 16); p[1] = uint8_t(g / 16); p[2] = uint8_t(b / 16); p[3] = 255;
    }
  }
  if (any) *any = got;
}

void SparseVirtualTextureManager::request(const std::vector<uint64_t>& chunks, int ccx, int ccz, uint64_t frame) {
  if (!mEnabled) return;
  std::unordered_set<uint64_t> needed;
  for (auto k : chunks) needed.insert(tileKey(floorDiv(keyX(k), kTileChunks), floorDiv(keyZ(k), kTileChunks)));
  std::vector<std::pair<int64_t, uint64_t>> missing;
  { std::lock_guard<std::mutex> l(mMutex);
    for (auto t : needed) {
      auto it = mResident.find(t); if (it != mResident.end()) { it->second.lastUsed = frame; continue; }
      if (mPending.count(t)) continue;
      int64_t dx = keyX(t) * kTileChunks + kTileChunks / 2 - ccx, dz = keyZ(t) * kTileChunks + kTileChunks / 2 - ccz;
      missing.push_back({dx * dx + dz * dz, t});
    }
    mNeeded = std::move(needed); }
  std::sort(missing.begin(), missing.end());
  size_t budget = 4;                                                       // new tile builds started per frame
  for (auto& [d, t] : missing) {
    if (budget-- == 0) break;
    { std::lock_guard<std::mutex> l(mMutex); mPending.insert(t); }
    mJobs.submit([this, t] {
      std::vector<uint8_t> rgba, tile, padded; bool any = false;
      buildTileRGBA(mCache, keyX(t), keyZ(t), rgba, &any);
      Ready r; r.key = t;
      if (any) {
        padded.assign(size_t(mTilePx) * mTilePx * 4, 0);                   // replicate edges into the block padding
        for (int y = 0; y < mTilePx; ++y) for (int x = 0; x < mTilePx; ++x)
          std::memcpy(&padded[(size_t(y) * mTilePx + x) * 4], &rgba[(size_t(std::min(y, kTileTexels - 1)) * kTileTexels + std::min(x, kTileTexels - 1)) * 4], 4);
        ASTCTextureCompressor::encodeRGBA8(padded.data(), mTilePx, mTilePx, mBlock, r.data);
      }
      std::lock_guard<std::mutex> l(mMutex); mReady.push_back(std::move(r));
    }, JobPriority::Lowest);
  }
}

void SparseVirtualTextureManager::update(uint64_t frame, int maxUploads) {
  if (!mEnabled) return;
  auto& g = gl::api(); std::vector<Ready> ready;
  { std::lock_guard<std::mutex> l(mMutex); size_t n = std::min<size_t>(size_t(maxUploads), mReady.size());
    ready.assign(std::make_move_iterator(mReady.begin()), std::make_move_iterator(mReady.begin() + long(n))); mReady.erase(mReady.begin(), mReady.begin() + long(n)); }
  for (auto& r : ready) {
    std::lock_guard<std::mutex> l(mMutex); mPending.erase(r.key);
    if (r.data.empty()) continue;                                          // nothing cached there yet; will be requested again
    if (mFreeSlots.empty()) {                                               // evict the LRU tile that is not needed now
      uint64_t victim = 0; uint64_t oldest = ~0ull; bool found = false;
      for (auto& [k, v] : mResident) if (!mNeeded.count(k) && v.lastUsed < oldest) { oldest = v.lastUsed; victim = k; found = true; }
      if (!found) continue;
      mFreeSlots.push_back(mResident[victim].slot); mResident.erase(victim);
    }
    int slot = mFreeSlots.back(); mFreeSlots.pop_back();
    int sx = (slot % mPerRow) * mTilePx, sy = (slot / mPerRow) * mTilePx;
    g.glBindTexture(GL_TEXTURE_2D, mAtlas);
    g.glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, sx, sy, mTilePx, mTilePx, ASTCTextureCompressor::glFormat(mBlock), GLsizei(r.data.size()), r.data.data());
    mResident[r.key] = {slot, frame};
  }
}

SparseVirtualTextureManager::Binding SparseVirtualTextureManager::lookup(int cx, int cz) const {
  Binding b; int tx = floorDiv(cx, kTileChunks), tz = floorDiv(cz, kTileChunks);
  auto it = mResident.find(tileKey(tx, tz)); if (it == mResident.end()) return b;
  b.resident = true; int slot = it->second.slot;
  b.originPx[0] = float((slot % mPerRow) * mTilePx); b.originPx[1] = float((slot / mPerRow) * mTilePx);
  b.chunkOffsetBlocks[0] = float((cx - tx * kTileChunks) * 16); b.chunkOffsetBlocks[1] = float((cz - tz * kTileChunks) * 16);
  return b;
}

}  // namespace fl
