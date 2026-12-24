// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Finds the Bedrock world folder to attach the LOD cache to (the most recently played one).
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

namespace fl {

inline std::string findLatestWorld(const std::vector<std::string>& extraRoots = {}) {
  namespace fs = std::filesystem;
  std::vector<std::string> roots = extraRoots;
  roots.push_back("/storage/emulated/0/games/com.mojang/minecraftWorlds");
  roots.push_back("/sdcard/games/com.mojang/minecraftWorlds");
  roots.push_back("/storage/emulated/0/Android/data/com.mojang.minecraftpe/files/games/com.mojang/minecraftWorlds");
  roots.push_back("/sdcard/Android/data/com.mojang.minecraftpe/files/games/com.mojang/minecraftWorlds");
  std::string best; fs::file_time_type bestT{};
  for (auto& r : roots) {
    std::error_code ec; if (!fs::is_directory(r, ec)) continue;
    try {
    for (auto& d : fs::directory_iterator(r, ec)) {   // operator++ can throw on I/O or permission errors: a missing LOD cache dir is not worth a crash
      fs::path lv = d.path() / "level.dat"; if (!fs::exists(lv, ec)) continue;
      // levelname/ db activity: newest of level.dat and db/CURRENT
      auto t = fs::last_write_time(lv, ec); auto t2 = fs::last_write_time(d.path() / "db" / "CURRENT", ec);
      if (!ec && t2 > t) t = t2;
      if (best.empty() || t > bestT) { best = d.path().string(); bestT = t; }
    }
    } catch (const std::exception&) {}
  }
  return best;
}

}  // namespace fl
