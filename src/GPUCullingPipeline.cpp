// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "GPUCullingPipeline.hpp"
#include "HZBOcclusionCuller.hpp"
#include <algorithm>

namespace fl {

uint32_t TemporalReuse::flagsFor(uint32_t id) {
  auto it = mSeen.find(id);
  bool known = it != mSeen.end() && it->second + 1 == mFrame;   // submitted in the previous frame too
  mSeen[id] = mFrame;
  if (!known) return 2u;                                         // fresh: must be tested
  if (!mEnabled || mFar || mMax == 0) return 0u;                 // camera moved: revalidate everything
  // Round-robin: each candidate is re-tested every (mMax+1) frames and reuses its result in between.
  return ((id + mFrame) % uint64_t(mMax + 1) == 0) ? 0u : 1u;
}

// ------------------------------------------------------------------ compute shader
static std::string cullShader() {
  std::string s = R"(#version 310 es
layout(local_size_x = 64) in;
precision highp float; precision highp int; precision highp sampler2D;
struct Cand { vec4 mn; vec4 mx; uvec4 draw; };
struct Cmd { uint count; uint instanceCount; uint firstIndex; int baseVertex; uint baseInstance; };
layout(std430, binding = 0) readonly buffer Cands { Cand c[]; };
layout(std430, binding = 1) writeonly buffer Cmds { Cmd cmd[]; };
layout(std430, binding = 2) buffer Vis { uint vis[]; };        // by stable id: 0 hidden, 1 visible, >=2 unknown
layout(std430, binding = 3) readonly buffer Ids { uint ids[]; };
uniform mat4 uViewProj; uniform mat4 uHzbVP; uniform vec3 uHzbShift; uniform vec4 uPlanes[6]; uniform uint uCount; uniform int uFrustum; uniform int uUseHzb; uniform float uMaxDist2;
)";
  s += HZBOcclusionCuller::glslOcclusionFunction();
  s += R"(
bool inFrustum(vec3 mn, vec3 mx) {
  for (int i = 0; i < 6; ++i) { vec4 p = uPlanes[i];
    vec3 v = vec3(p.x >= 0.0 ? mx.x : mn.x, p.y >= 0.0 ? mx.y : mn.y, p.z >= 0.0 ? mx.z : mn.z);
    if (dot(p.xyz, v) + p.w < 0.0) return false; }
  return true;
}
void main() {
  uint i = gl_GlobalInvocationID.x; if (i >= uCount) return;
  Cand k = c[i]; uint id = ids[i]; bool visible;
  if ((k.draw.w & 1u) != 0u && (k.draw.w & 2u) == 0u && vis[id] < 2u) { visible = vis[id] == 1u; }
  else {
    visible = true;
    if (uMaxDist2 > 0.0) { vec3 d = max(max(k.mn.xyz, -k.mx.xyz), vec3(0.0)); visible = dot(d, d) <= uMaxDist2; }
    if (visible && uFrustum != 0) visible = inFrustum(k.mn.xyz, k.mx.xyz);
    if (visible && uUseHzb != 0) visible = !fl_hzbOccluded(k.mn.xyz + uHzbShift, k.mx.xyz + uHzbShift, uHzbVP);
    vis[id] = visible ? 1u : 0u;
  }
  cmd[i] = Cmd(k.draw.x, visible ? 1u : 0u, k.draw.y, int(k.draw.z), 0u);
})";
  return s;
}

bool GPUCullingPipeline::init() {
  auto& g = gl::api();
  if (!g.hasCompute) return false;
  mReady = mProg.compileCompute(cullShader().c_str());
  if (mReady) { mCmds.id = 0; }
  return mReady;
}
void GPUCullingPipeline::shutdown() { mProg.destroy(); mCand.destroy(); mCmds.destroy(); mVis.destroy(); mIds.destroy(); mQueries.shutdown(); mReady = false; }

void GPUCullingPipeline::submit(const std::vector<CullCandidate>& list, const std::vector<uint32_t>& ids, const CullFrameParams& p) {
  auto& g = gl::api(); mCount = list.size();
  if (!mReady || list.empty()) return;
  size_t cb = list.size() * sizeof(CullCandidate), ob = list.size() * sizeof(DrawElementsIndirectCmd), ib = ids.size() * 4;
  if (mCand.size < cb) mCand.create(GL_SHADER_STORAGE_BUFFER, cb * 2, nullptr, GL_DYNAMIC_DRAW);
  if (mCmds.size < ob) mCmds.create(GL_DRAW_INDIRECT_BUFFER, ob * 2, nullptr, GL_DYNAMIC_DRAW);
  if (mIds.size < ib) mIds.create(GL_SHADER_STORAGE_BUFFER, ib * 2, nullptr, GL_DYNAMIC_DRAW);
  uint32_t maxId = 0; for (auto id : ids) maxId = std::max(maxId, id);
  if (mVisCapacity <= maxId) {   // grow; new entries are "unknown" (0xFFFFFFFF) so they're always tested once
    size_t cap = std::max<size_t>(size_t(maxId) + 1, mVisCapacity * 2 + 1024); std::vector<uint32_t> init(cap, 0xFFFFFFFFu);
    mVis.create(GL_SHADER_STORAGE_BUFFER, cap * 4, init.data(), GL_DYNAMIC_DRAW); mVisCapacity = cap;
  }
  mCand.update(0, list.data(), cb); mIds.update(0, ids.data(), ib);
  Frustum f = Frustum::fromViewProj(p.viewProj);
  g.glUseProgram(mProg.id);
  g.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, mCand.id); g.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, mIds.id);
  g.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, mCmds.id); g.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, mVis.id);
  g.glUniformMatrix4fv(mProg.u("uViewProj"), 1, GL_FALSE, p.viewProj.data());
  float planes[24]; for (int i = 0; i < 6; ++i) for (int j = 0; j < 4; ++j) planes[i * 4 + j] = f.p[size_t(i)][size_t(j)];
  g.glUniform4fv(mProg.u("uPlanes"), 6, planes);
  g.glUniform1ui(mProg.u("uCount"), GLuint(list.size())); g.glUniform1i(mProg.u("uFrustum"), p.frustum ? 1 : 0);
  bool hzb = p.useHZB && p.hzbTex; g.glUniform1i(mProg.u("uUseHzb"), hzb ? 1 : 0);
  g.glUniform1f(mProg.u("uMaxDist2"), p.maxDistance > 0 ? p.maxDistance * p.maxDistance : 0.f);
  if (hzb) {
    g.glActiveTexture(GL_TEXTURE5); g.glBindTexture(GL_TEXTURE_2D, p.hzbTex); g.glUniform1i(mProg.u("uHzb"), 5);
    g.glUniformMatrix4fv(mProg.u("uHzbVP"), 1, GL_FALSE, p.hzbViewProj.data()); g.glUniform3f(mProg.u("uHzbShift"), p.hzbShift[0], p.hzbShift[1], p.hzbShift[2]);
    g.glUniform1i(mProg.u("uHzbLevels"), p.hzbLevels); g.glUniform2i(mProg.u("uHzbSize"), p.hzbW, p.hzbH); g.glUniform1i(mProg.u("uReverseZ"), p.reverseZ ? 1 : 0);
  }
  g.glDispatchCompute(GLuint((list.size() + 63) / 64), 1, 1);
  g.glMemoryBarrier(GL_COMMAND_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT);
}

void GPUCullingPipeline::cullCPU(const std::vector<CullCandidate>& list, const Frustum& f, std::vector<DrawElementsIndirectCmd>& out) {
  out.resize(list.size());
  for (size_t i = 0; i < list.size(); ++i) {
    const auto& c = list[i]; AABB b{{c.mn[0], c.mn[1], c.mn[2]}, {c.mx[0], c.mx[1], c.mx[2]}};
    out[i] = {c.indexCount, f.intersects(b) ? 1u : 0u, c.firstIndex, c.baseVertex, 0};
  }
}

std::vector<uint32_t> GPUCullingPipeline::sortFrontToBack(const std::vector<CullCandidate>& list) {
  std::vector<uint64_t> keys(list.size());
  for (size_t i = 0; i < list.size(); ++i) {
    const auto& c = list[i];   // camera-relative boxes: nearest-point distance to origin
    float dx = std::max({c.mn[0], 0.f, -c.mx[0]}), dy = std::max({c.mn[1], 0.f, -c.mx[1]}), dz = std::max({c.mn[2], 0.f, -c.mx[2]});
    float d2 = dx * dx + dy * dy + dz * dz; uint32_t q; std::memcpy(&q, &d2, 4);   // positive floats order like uints
    keys[i] = (uint64_t(q) << 32) | uint32_t(i);
  }
  std::sort(keys.begin(), keys.end());
  std::vector<uint32_t> perm(list.size()); for (size_t i = 0; i < keys.size(); ++i) perm[i] = uint32_t(keys[i] & 0xFFFFFFFFu);
  return perm;
}

// ------------------------------------------------------------------ occlusion query ring
bool OcclusionQueryRing::init(int latency) {
  auto& g = gl::api(); if (!gl::ok() || !g.hasConservativeQuery) return false;
  mLatency = std::clamp(latency, 2, 3); mSlots.assign(size_t(mLatency) * 256, {});
  for (auto& s : mSlots) g.glGenQueries(1, &s.q);
  const char* vs = R"(#version 300 es
precision highp float; uniform mat4 uVP; uniform vec3 uMn; uniform vec3 uMx;
const vec3 V[8] = vec3[8](vec3(0,0,0),vec3(1,0,0),vec3(1,1,0),vec3(0,1,0),vec3(0,0,1),vec3(1,0,1),vec3(1,1,1),vec3(0,1,1));
const int I[36] = int[36](0,2,1,0,3,2, 4,5,6,4,6,7, 0,1,5,0,5,4, 3,7,6,3,6,2, 0,4,7,0,7,3, 1,2,6,1,6,5);
void main() { vec3 p = mix(uMn, uMx, V[I[gl_VertexID]]); gl_Position = uVP * vec4(p, 1.0); })";
  const char* fs = "#version 300 es\nprecision lowp float; out vec4 o; void main() { o = vec4(0.0); }";
  mReady = mProg.compile(vs, fs);
  if (mReady) g.glGenVertexArrays(1, &mVao);
  return mReady;
}
void OcclusionQueryRing::shutdown() {
  auto& g = gl::api(); if (!gl::ok()) return;
  for (auto& s : mSlots) if (s.q) g.glDeleteQueries(1, &s.q);
  mSlots.clear(); if (mVao) g.glDeleteVertexArrays(1, &mVao); mVao = 0; mProg.destroy(); mReady = false;
}
void OcclusionQueryRing::beginFrame(uint64_t frame) {
  auto& g = gl::api(); mFrame = frame; if (!mReady) return;
  for (auto& s : mSlots) {
    if (!s.pending || frame < s.frame + uint64_t(mLatency)) continue;   // give the GPU its 2-3 frames
    GLuint avail = 0; g.glGetQueryObjectuiv(s.q, GL_QUERY_RESULT_AVAILABLE, &avail);
    if (!avail) continue;                                             // never block: try again next frame
    GLuint samples = 0; g.glGetQueryObjectuiv(s.q, GL_QUERY_RESULT, &samples);
    auto& st = mState[s.group]; st.hiddenFrames = samples ? 0 : st.hiddenFrames + 1; s.pending = false;
  }
}
void OcclusionQueryRing::test(uint32_t group, const float mn[3], const float mx[3], const float (&vp)[16]) {
  auto& g = gl::api(); if (!mReady) return;
  Slot* slot = nullptr;
  for (size_t n = 0; n < mSlots.size(); ++n) { Slot& s = mSlots[(mNext + n) % mSlots.size()]; if (!s.pending) { slot = &s; mNext = (mNext + n + 1) % mSlots.size(); break; } }
  if (!slot) return;                                                   // ring full: skip this frame (stay speculative)
  g.glUseProgram(mProg.id); g.glBindVertexArray(mVao);
  g.glUniformMatrix4fv(mProg.u("uVP"), 1, GL_FALSE, vp); g.glUniform3f(mProg.u("uMn"), mn[0], mn[1], mn[2]); g.glUniform3f(mProg.u("uMx"), mx[0], mx[1], mx[2]);
  g.glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE); g.glDepthMask(GL_FALSE);
  g.glBeginQuery(GL_ANY_SAMPLES_PASSED_CONSERVATIVE, slot->q);
  g.glDrawArrays(GL_TRIANGLES, 0, 36);
  g.glEndQuery(GL_ANY_SAMPLES_PASSED_CONSERVATIVE);
  g.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); g.glDepthMask(GL_TRUE);
  slot->group = group; slot->frame = mFrame; slot->pending = true;
}
bool OcclusionQueryRing::likelyVisible(uint32_t group) const {
  auto it = mState.find(group); return it == mState.end() || it->second.hiddenFrames < 2;   // hidden for 2 consecutive results
}

}  // namespace fl
