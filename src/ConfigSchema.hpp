#pragma once
#include <pl/Config.hpp>
#include "Config.hpp"

namespace pl::config {
template <> struct Schema<fstab::FrameStabilizerConfig> {
  static constexpr std::string_view title = "Frame Stabilizer";
  static constexpr std::string_view description =
      "Frame Stabilizer: experimental frame generation. Presents one extra, motion-warped frame between real frames when the real frame rate is low enough.";
  static constexpr FieldSchema field(std::string_view name) {
    if (name == "version") return {"Version", "Config schema version managed by the mod.", std::nullopt, std::nullopt, true};
    if (name == "general") return {"General", "Master switch and diagnostics.", std::nullopt, std::nullopt, false};
    if (name == "gen") return {"Frame generation", "Motion warp strength, smoothing, timing and the frame-rate window.", std::nullopt, std::nullopt, false};
    if (name == "advanced") return {"Advanced fixes", "Independent switches for each artefact fix; turn one off to compare.", std::nullopt, std::nullopt, false};
    return {};
  }
};
}  // namespace pl::config
