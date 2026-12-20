// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Cluster ("meshlet") culling for complex entities / block entities (chest, furnace, beacon, dragon).
// Triangles are sorted along a Morton curve and cut into clusters of 64..128 triangles; each cluster gets a
// bounding box and a normal cone, then is culled per frame by frustum + cone + HZB.
#include <vector>
#include "Common.hpp"
#include "GPUCullingPipeline.hpp"
#include "HZBOcclusionCuller.hpp"

namespace fl {

struct Meshlet {
  uint32_t firstIndex = 0, indexCount = 0;       // into the REORDERED index buffer
  AABB bounds;                                   // model space
  Vec3 coneAxis; float coneCutoff = -1.f;        // cos(half-angle + 90deg) style: cull if dot(axis, dirToCamera) < -cutoff... see cull()
  bool hasCone = false;
};

struct MeshletMesh {
  std::vector<uint32_t> indices;                 // reordered (cluster-contiguous)
  std::vector<Meshlet> meshlets;
};

class MeshletCuller {
 public:
  // positions: xyz floats; indices: triangle list. maxTriangles in [64,128].
  static MeshletMesh build(const float* positions, size_t vertexCount, const uint32_t* indices, size_t indexCount, int maxTriangles = 96);
  // Returns indices of visible meshlets for one instance (modelToWorld) seen from camPos.
  static void cull(const MeshletMesh& m, const Mat4& model, const Vec3& camPos, const Frustum& f, const Mat4& viewProj,
                   const HZBOcclusionCuller::Pyramid* pyramid, std::vector<uint32_t>& visible);
  // Builds GPU cull candidates (one per meshlet) for the compute pipeline (camera-relative AABBs).
  static void appendCandidates(const MeshletMesh& m, const Mat4& model, const Vec3& camPos, uint32_t baseVertex, uint32_t firstIndexOffset, std::vector<CullCandidate>& out);
};

}  // namespace fl
