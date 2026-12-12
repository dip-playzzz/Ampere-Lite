#pragma once
// Typed-config schema metadata (titles/limits) used by the launcher's generated config UI.
#include <pl/Config.hpp>
#include "Config.hpp"

namespace pl::config {
template <> struct Schema<fl::AmpereLiteConfig> {
  static constexpr std::string_view title = "Ampere Lite";
  static constexpr std::string_view description =
      "Ampere Lite: aggressive culling, TBDR-friendly rendering and Distant-Horizons-style LOD. Every optimisation family is a separate section.";
  static constexpr FieldSchema field(std::string_view name) {
    if (name == "version") return {"Version", "Config schema version managed by the mod.", std::nullopt, std::nullopt, true};
    if (name == "general") return {"General", "Master switch and diagnostics.", std::nullopt, std::nullopt, false};
    if (name == "lod") return {"LOD terrain", "Distant terrain renderer (levels, distance, VRAM pool, disk cache).", std::nullopt, std::nullopt, false};
    if (name == "distantGeneration") return {"Distant Generation", "Provisional LOD for never-generated chunks (max 2x vanilla distance).", std::nullopt, std::nullopt, false};
    if (name == "chunkPregen") return {"Chunk pre-generation", "Generate chunks beyond the view so the LOD shows real terrain (the game saves them into the world).", std::nullopt, std::nullopt, false};
    if (name == "culling") return {"Culling", "Frustum, HZB, GPU-driven draws, temporal reuse, occlusion queries, sorting.", std::nullopt, std::nullopt, false};
    if (name == "prepass") return {"Depth prepass", "Two-phase depth/colour rendering and predictive Early-Z.", std::nullopt, std::nullopt, false};
    if (name == "entities") return {"Entities", "Visibility tester, instancing and meshlet culling.", std::nullopt, std::nullopt, false};
    if (name == "speculative") return {"Speculative cache", "Bitmask occupancy cache for real chunks.", std::nullopt, std::nullopt, false};
    if (name == "adaptive") return {"Adaptive quality", "Frame-time driven LOD/entity/resolution scaling.", std::nullopt, std::nullopt, false};
    if (name == "power") return {"Thermal & battery", "React to thermal status, power-save mode and battery level.", std::nullopt, std::nullopt, false};
    if (name == "sleep") return {"Sleep detection", "Skip culling while nothing moves.", std::nullopt, std::nullopt, false};
    if (name == "prefetch") return {"Predictive prefetch", "Load LODs ahead of fast camera movement.", std::nullopt, std::nullopt, false};
    if (name == "textures") return {"Textures", "ASTC compression and sparse virtual textures.", std::nullopt, std::nullopt, false};
    if (name == "memoryPressure") return {"Memory pressure", "Optional reaction to Android onTrimMemory (default on).", std::nullopt, std::nullopt, false};
    if (name == "gameBridge") return {"Game bridge", "Per-version signatures and struct offsets (advanced).", std::nullopt, std::nullopt, false};
    return {};
  }
};
}  // namespace pl::config
