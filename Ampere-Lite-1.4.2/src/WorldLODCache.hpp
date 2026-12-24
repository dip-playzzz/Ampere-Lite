// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Per-world persistent LOD cache: <world>/amperelite_lod/r.<rx>.<rz>.fllod (32x32 columns per region),
// each column independently LZ4-HC compressed so reopening a world never regenerates anything.
#include <list>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include "LODData.hpp"

namespace fl {

class WorldLODCache {
 public:
  static constexpr int kRegionSize = 32;
  static constexpr uint32_t kMagic = 0x444F4C46;  // 'FLOD'
  static constexpr uint32_t kVersion = 1;

  WorldLODCache() = default;
  ~WorldLODCache() { close(); }
  // worldDir is the Bedrock world folder; files go to worldDir/amperelite_lod/.
  bool open(const std::string& worldDir, size_t memoryBudgetBytes, bool persist = true);
  void close();                       // flushes
  bool isOpen() const { return mOpen; }

  bool get(int cx, int cz, LODColumn& out);
  bool has(int cx, int cz);
  // A non-provisional column always replaces a provisional one; a provisional one never replaces real data.
  bool put(const LODColumn& col);
  void flush();                       // writes dirty regions (safe to call from a worker thread)
  void setMemoryBudget(size_t bytes);
  void trim();                        // drop clean regions (LRU) beyond budget

  struct Stats { size_t regionsLoaded = 0, columns = 0, compressedBytes = 0; uint64_t diskLoads = 0, diskWrites = 0; };
  Stats stats();
  std::string directory() const { return mDir; }

 private:
  struct Region {
    int rx = 0, rz = 0;
    bool dirty = false, loadedFromDisk = false;
    std::vector<std::vector<uint8_t>> blobs;  // kRegionSize^2, empty = absent
    size_t bytes = 0;
    std::list<uint64_t>::iterator lru;
  };
  Region& regionFor(int rx, int rz);          // mutex must be held
  std::string pathFor(int rx, int rz) const;
  bool loadRegionFile(Region& r);
  bool writeRegionFile(Region& r);
  static void encode(const LODColumn& c, std::vector<uint8_t>& out);
  static bool decode(const uint8_t* data, size_t n, LODColumn& out);

  std::mutex mMutex;
  std::unordered_map<uint64_t, std::unique_ptr<Region>> mRegions;
  std::list<uint64_t> mLru;
  std::string mDir;
  size_t mBudget = 64u << 20;
  bool mOpen = false, mPersist = true;
  uint64_t mDiskLoads = 0, mDiskWrites = 0;
};

}  // namespace fl
