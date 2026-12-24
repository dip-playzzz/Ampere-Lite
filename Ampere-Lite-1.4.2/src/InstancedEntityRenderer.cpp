// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "InstancedEntityRenderer.hpp"

namespace fl {

static const char* kVS = R"(#version 310 es
precision highp float;
layout(location = 0) in vec3 aPos; layout(location = 1) in vec3 aNrm; layout(location = 2) in vec2 aUv;
layout(location = 4) in vec4 iM0; layout(location = 5) in vec4 iM1; layout(location = 6) in vec4 iM2; layout(location = 7) in vec4 iM3;
layout(location = 8) in vec4 iTint;
uniform mat4 uViewProj; uniform vec3 uCam;
out vec4 vTint; out float vLight;
void main() {
  mat4 m = mat4(iM0, iM1, iM2, iM3);
  vec4 w = m * vec4(aPos, 1.0);
  vec3 n = normalize(mat3(m) * aNrm);
  vLight = 0.55 + 0.45 * max(dot(n, normalize(vec3(0.3, 1.0, 0.4))), 0.0);
  vTint = iTint; gl_Position = uViewProj * vec4(w.xyz - uCam, 1.0);
})";
static const char* kFS = R"(#version 310 es
precision mediump float; in vec4 vTint; in float vLight; out vec4 o;
void main() { o = vec4(vTint.rgb * vLight, vTint.a); })";

bool InstancedEntityRenderer::init() {
  if (!gl::ok() || !gl::api().hasIndirect) return false;
  mReady = mProg.compile(kVS, kFS); mInstBuf.create(GL_ARRAY_BUFFER, 1 << 16, nullptr, GL_STREAM_DRAW); return mReady;
}
void InstancedEntityRenderer::shutdown() {
  auto& g = gl::api();
  for (auto& [id, m] : mMeshes) { if (m.vao && gl::ok()) g.glDeleteVertexArrays(1, &m.vao); }
  mMeshes.clear(); mProg.destroy(); mInstBuf.destroy(); mReady = false;
}

uint32_t InstancedEntityRenderer::registerMesh(const float* v, size_t vc, const uint32_t* idx, size_t ic, const AABB& b) {
  Mesh m; m.bounds = b; m.indexCount = uint32_t(ic);
  std::vector<float> pos(vc * 3); for (size_t i = 0; i < vc; ++i) { pos[i * 3] = v[i * 8]; pos[i * 3 + 1] = v[i * 8 + 1]; pos[i * 3 + 2] = v[i * 8 + 2]; }
  m.meshlets = MeshletCuller::build(pos.data(), vc, idx, ic, mCfg.meshletTriangles);
  m.complex = mCfg.meshletCulling && m.meshlets.meshlets.size() >= 2;
  std::vector<uint32_t> plain; if (!m.complex) plain.assign(idx, idx + ic);
  const std::vector<uint32_t>& use = m.complex ? m.meshlets.indices : plain;
  if (gl::ok() && mReady) {
    auto& g = gl::api();
    GLint prevVao = 0; g.glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    g.glGenVertexArrays(1, &m.vao); g.glBindVertexArray(m.vao);        // before the index buffer is created (it binds to the current VAO)
    m.vbo.create(GL_ARRAY_BUFFER, vc * 32, v, GL_STATIC_DRAW); m.ibo.create(GL_ELEMENT_ARRAY_BUFFER, use.size() * 4, use.data(), GL_STATIC_DRAW);
    g.glBindBuffer(GL_ARRAY_BUFFER, m.vbo.id); g.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo.id);
    g.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<void*>(0)); g.glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<void*>(12));
    g.glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<void*>(24));
    for (int i : {0, 1, 2}) g.glEnableVertexAttribArray(GLuint(i));
    g.glBindVertexArray(GLuint(prevVao));
  }
  uint32_t id = mNext++; mMeshes.emplace(id, std::move(m)); return id;
}

bool InstancedEntityRenderer::submit(uint32_t mesh, const Mat4& model, uint32_t tint, const EntityVisibilityTester::Context& ctx) {
  ++mStats.submitted;
  auto it = mMeshes.find(mesh); if (it == mMeshes.end()) return false;
  AABB wb{{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}}; const AABB& b = it->second.bounds;
  for (int i = 0; i < 8; ++i) { auto c = model.transform((i & 1) ? b.mx.x : b.mn.x, (i & 2) ? b.mx.y : b.mn.y, (i & 4) ? b.mx.z : b.mn.z);
    wb.mn = {std::min(wb.mn.x, c[0]), std::min(wb.mn.y, c[1]), std::min(wb.mn.z, c[2])}; wb.mx = {std::max(wb.mx.x, c[0]), std::max(wb.mx.y, c[1]), std::max(wb.mx.z, c[2])}; }
  auto r = mTester.test(wb, ctx, mesh);
  if (r.verdict == EntityVisibilityTester::Verdict::Hidden) { ++mStats.culled; return false; }
  Instance in{}; std::memcpy(in.model, model.data(), 64); in.tint = tint; it->second.instances.push_back(in); return true;
}

void InstancedEntityRenderer::flush(const Mat4& vp, const Vec3& cam, const EntityVisibilityTester::Context& ctx, bool) {
  if (!mReady) return; auto& g = gl::api();
  g.glUseProgram(mProg.id); g.glUniformMatrix4fv(mProg.u("uViewProj"), 1, GL_FALSE, vp.data()); g.glUniform3f(mProg.u("uCam"), cam.x, cam.y, cam.z);
  for (auto& [id, m] : mMeshes) {
    if (m.instances.empty()) continue;
    size_t bytes = m.instances.size() * sizeof(Instance);
    if (mInstBuf.size < bytes) mInstBuf.create(GL_ARRAY_BUFFER, bytes * 2, nullptr, GL_STREAM_DRAW);
    mInstBuf.update(0, m.instances.data(), bytes);
    g.glBindVertexArray(m.vao); g.glBindBuffer(GL_ARRAY_BUFFER, mInstBuf.id);
    for (int i = 0; i < 4; ++i) { g.glVertexAttribPointer(GLuint(4 + i), 4, GL_FLOAT, GL_FALSE, sizeof(Instance), reinterpret_cast<void*>(size_t(i) * 16)); g.glEnableVertexAttribArray(GLuint(4 + i)); g.glVertexAttribDivisor(GLuint(4 + i), 1); }
    g.glVertexAttribPointer(8, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Instance), reinterpret_cast<void*>(64)); g.glEnableVertexAttribArray(8); g.glVertexAttribDivisor(8, 1);
    if (!m.complex) {
      g.glDrawElementsInstanced(GL_TRIANGLES, GLsizei(m.indexCount), GL_UNSIGNED_INT, nullptr, GLsizei(m.instances.size()));
      ++mStats.drawCalls; mStats.instancesDrawn += uint32_t(m.instances.size());
    } else {   // complex mesh: per-instance cluster culling; instance k is selected by offsetting the attribute pointers
      std::vector<uint32_t> vis;
      for (size_t k = 0; k < m.instances.size(); ++k) {
        Mat4 model; std::memcpy(model.m.data(), m.instances[k].model, 64);
        MeshletCuller::cull(m.meshlets, model, cam, ctx.frustum, ctx.viewProj, ctx.pyramid, vis);
        if (vis.empty()) continue;
        size_t base = k * sizeof(Instance);
        for (int i = 0; i < 4; ++i) g.glVertexAttribPointer(GLuint(4 + i), 4, GL_FLOAT, GL_FALSE, sizeof(Instance), reinterpret_cast<void*>(base + size_t(i) * 16));
        g.glVertexAttribPointer(8, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Instance), reinterpret_cast<void*>(base + 64));
        for (int i : {4, 5, 6, 7, 8}) g.glVertexAttribDivisor(GLuint(i), 1);   // 1 instance drawn => reads element 0 at `base`
        for (uint32_t c : vis) {
          const Meshlet& ml = m.meshlets.meshlets[c];
          g.glDrawElementsInstanced(GL_TRIANGLES, GLsizei(ml.indexCount), GL_UNSIGNED_INT, reinterpret_cast<void*>(size_t(ml.firstIndex) * 4), 1);
          ++mStats.drawCalls; ++mStats.clustersDrawn;
        }
        ++mStats.instancesDrawn;
      }
    }
    for (int i : {4, 5, 6, 7, 8}) { g.glVertexAttribDivisor(GLuint(i), 0); g.glDisableVertexAttribArray(GLuint(i)); }
  }
  g.glBindVertexArray(0);
}

}  // namespace fl
