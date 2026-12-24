// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Binary Greedy Meshing over the LOD sample grid + aggressive vertex quantisation.
#include <vector>
#include "LODData.hpp"

namespace fl {

#pragma pack(push, 1)
// 16 bytes/vertex: half4 position (xyz chunk-local integers -> exact in fp16, w = lod level), RGBA8
// (rgb = flat-lit colour), UNORM8 uv, pad[0] = provisional flag, pad[1] = flat shade. Normals are discarded; lighting is baked flat.
struct LODVertex {
  uint16_t pos[4];
  uint8_t rgba[4];
  uint8_t uv[2];
  uint8_t pad[2];
};
#pragma pack(pop)
static_assert(sizeof(LODVertex) == 16, "LODVertex layout");

struct LODMesh {
  std::vector<LODVertex> vertices;
  std::vector<uint16_t> indices;
  Vec3 localMin{}, localMax{};   // chunk-local AABB in blocks (y relative to kWorldMinY)
  int level = 0;
  bool provisional = false;
  bool truncated = false;
  uint32_t triangles() const { return uint32_t(indices.size() / 3); }
  uint32_t quads() const { return uint32_t(indices.size() / 6); }
  size_t bytes() const { return vertices.size() * sizeof(LODVertex) + indices.size() * 2; }
  bool empty() const { return indices.empty(); }
};

struct LODMeshOptions {
  int skirtBlocks = 8;           // virtual neighbour depth so chunk borders have no visible cracks
  bool smoothShade = true;
};

class LODMeshBuilder {
 public:
  // level: 0..3 -> 1,2,4,8 blocks per sample.
  static LODMesh build(const LODColumn& col, int level, const LODMeshOptions& opt = {});
  static int blocksPerSample(int level) { return 1 << level; }
  // Dimension of the sample grid along X/Z for a level.
  static int gridSize(int level) { return kChunkSize >> level; }
};

}  // namespace fl
