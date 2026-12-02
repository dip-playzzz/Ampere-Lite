#pragma once
// Finds the Bedrock world folder to attach the LOD cache to (the most recently played one).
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
    for (auto& d : fs::directory_iterator(r, ec)) {
      fs::path lv = d.path() / "level.dat"; if (!fs::exists(lv, ec)) continue;
      // levelname/ db activity: newest of level.dat and db/CURRENT
      auto t = fs::last_write_time(lv, ec); auto t2 = fs::last_write_time(d.path() / "db" / "CURRENT", ec);
      if (!ec && t2 > t) t = t2;
      if (best.empty() || t > bestT) { best = d.path().string(); bestT = t; }
    }
  }
  return best;
}

}  // namespace fl
