// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Instanced entity batches: same mesh + a buffer of transforms = ONE draw call for N entities.
// Complex meshes (>= 2 meshlets) are drawn cluster-by-cluster after meshlet culling instead.
#include <unordered_map>
#include <vector>
#include "Config.hpp"
#include "EntityVisibilityTester.hpp"
#include "GL.hpp"
#include "MeshletCuller.hpp"

namespace fl {

class InstancedEntityRenderer {
 public:
  struct Instance { float model[16]; uint32_t tint; uint32_t pad[3]; };   // 80 bytes
  struct Stats { uint32_t submitted = 0, culled = 0, drawCalls = 0, instancesDrawn = 0, clustersDrawn = 0; };

  bool init();
  void shutdown();
  void configure(const EntityConfig& c) { mCfg = c; mTester.configure(c); }
  // vertices: interleaved pos(3) normal(3) uv(2) floats. Returns mesh id (0 = failure).
  uint32_t registerMesh(const float* vertices, size_t vertexCount, const uint32_t* indices, size_t indexCount, const AABB& localBounds);
  void begin() { mStats = {}; for (auto& [id, m] : mMeshes) m.instances.clear(); }
  // false = rejected (culled, out of range, or inside an LOD-only chunk)
  bool submit(uint32_t mesh, const Mat4& model, uint32_t tintRGBA, const EntityVisibilityTester::Context& ctx);
  void flush(const Mat4& viewProj, const Vec3& cam, const EntityVisibilityTester::Context& ctx, bool depthOnly);
  const Stats& stats() const { return mStats; }
  // CPU-side batching result for tests: instances queued for a mesh.
  size_t queued(uint32_t mesh) const { auto it = mMeshes.find(mesh); return it == mMeshes.end() ? 0 : it->second.instances.size(); }
  size_t drawCallsFor(uint32_t mesh) const { auto it = mMeshes.find(mesh); return it == mMeshes.end() ? 0 : (it->second.instances.empty() ? 0 : (it->second.complex ? it->second.instances.size() : 1)); }

 private:
  struct Mesh { GLuint vao = 0; gl::Buffer vbo, ibo; uint32_t indexCount = 0; AABB bounds; MeshletMesh meshlets; bool complex = false; std::vector<Instance> instances; };
  EntityConfig mCfg; EntityVisibilityTester mTester; std::unordered_map<uint32_t, Mesh> mMeshes; uint32_t mNext = 1;
  gl::Program mProg; gl::Buffer mInstBuf; Stats mStats; bool mReady = false;
};

}  // namespace fl
