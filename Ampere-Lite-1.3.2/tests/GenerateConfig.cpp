// Host tool: writes config/config.json + config.schema.json for the package (same mechanism as the SDK example).
#include <filesystem>
#include <iostream>
#define PL_CONFIG_NO_RUNTIME
#include "../src/ConfigSchema.hpp"
int main(int argc, char** argv) {
  if (argc != 2) { std::cerr << "usage: gen <package-dir>\n"; return 2; }
  auto dir = std::filesystem::path(argv[1]) / "config";
  pl::config::ConfigFile<fl::AmpereLiteConfig> cfg(fl::AmpereLiteConfig{}, dir / "config.json", dir / "config.schema.json");
  if (!cfg.save() || !cfg.writeSchema()) { std::cerr << "write failed\n"; return 1; }
  return 0;
}
