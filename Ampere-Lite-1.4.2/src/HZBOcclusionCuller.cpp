// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "HZBOcclusionCuller.hpp"

namespace fl {

// ------------------------------------------------------------------------------------ CPU reference
void HZBOcclusionCuller::buildCPU(const float* d, int w, int h, bool rz, Pyramid& p) {
  p.w = w; p.h = h; p.reverseZ = rz;
  p.levels = 1; for (int m = std::max(w, h); m > 1; m >>= 1) ++p.levels;
  p.mips.assign(size_t(p.levels), {});
  p.mips[0].assign(d, d + size_t(w) * h);
  for (int l = 1; l < p.levels; ++l) {
    int sw = p.mipW(l - 1), sh = p.mipH(l - 1), dw = p.mipW(l), dh = p.mipH(l);
    p.mips[size_t(l)].resize(size_t(dw) * dh);
    for (int y = 0; y < dh; ++y) for (int x = 0; x < dw; ++x) {
      float v = p.mips[size_t(l - 1)][size_t(std::min(y * 2, sh - 1)) * sw + std::min(x * 2, sw - 1)];
      for (int dy = 0; dy < 2; ++dy) for (int dx = 0; dx < 2; ++dx) {
        float s = p.mips[size_t(l - 1)][size_t(std::min(y * 2 + dy, sh - 1)) * sw + std::min(x * 2 + dx, sw - 1)];
        v = rz ? std::min(v, s) : std::max(v, s);      // keep the FARTHEST depth => conservative
      }
      p.mips[size_t(l)][size_t(y) * dw + x] = v;
    }
  }
}

bool HZBOcclusionCuller::occludedCPU(const Pyramid& p, const Mat4& vp, const AABB& b, float bias) {
  if (p.levels == 0) return false;
  float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f, nearest = p.reverseZ ? -1e9f : 1e9f;
  for (int i = 0; i < 8; ++i) {
    auto c = vp.transform((i & 1) ? b.mx.x : b.mn.x, (i & 2) ? b.mx.y : b.mn.y, (i & 4) ? b.mx.z : b.mn.z);
    if (c[3] <= 1e-4f) return false;                  // crosses the camera plane: cannot be tested
    float nx = c[0] / c[3] * 0.5f + 0.5f, ny = c[1] / c[3] * 0.5f + 0.5f, nz = c[2] / c[3] * 0.5f + 0.5f;
    minX = std::min(minX, nx); maxX = std::max(maxX, nx); minY = std::min(minY, ny); maxY = std::max(maxY, ny);
    nearest = p.reverseZ ? std::max(nearest, nz) : std::min(nearest, nz);
  }
  minX = std::clamp(minX, 0.f, 1.f); maxX = std::clamp(maxX, 0.f, 1.f); minY = std::clamp(minY, 0.f, 1.f); maxY = std::clamp(maxY, 0.f, 1.f);
  if (maxX <= minX || maxY <= minY) return false;
  float px = (maxX - minX) * float(p.w), py = (maxY - minY) * float(p.h);
  int mip = std::clamp(int(std::ceil(std::log2(std::max(std::max(px, py), 1.f)))), 0, p.levels - 1);
  int mw = p.mipW(mip), mh = p.mipH(mip);
  int x0 = std::clamp(int(minX * mw), 0, mw - 1), x1 = std::clamp(int(maxX * mw), 0, mw - 1);
  int y0 = std::clamp(int(minY * mh), 0, mh - 1), y1 = std::clamp(int(maxY * mh), 0, mh - 1);
  const auto& m = p.mips[size_t(mip)];
  // Farthest stored depth over every texel the box touches (<= 2x2 at the chosen mip). The box is hidden only
  // if its nearest point is still behind that value.
  float far = p.reverseZ ? 1e9f : -1e9f;
  for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
    float s = m[size_t(y) * mw + x]; far = p.reverseZ ? std::min(far, s) : std::max(far, s); }
  float limit = far;
  return p.reverseZ ? (nearest + bias < limit) : (nearest - bias > limit);
}

// ------------------------------------------------------------------------------------ GPU
static const char* kBuild0 = R"(#version 310 es
layout(local_size_x = 8, local_size_y = 8) in;
precision highp float; precision highp image2D; precision highp sampler2D;
layout(r32f, binding = 0) writeonly uniform image2D uDst;
uniform sampler2D uDepth; uniform ivec2 uSize;
void main() { ivec2 p = ivec2(gl_GlobalInvocationID.xy); if (p.x >= uSize.x || p.y >= uSize.y) return;
  imageStore(uDst, p, vec4(texelFetch(uDepth, p, 0).r)); })";

static const char* kDown = R"(#version 310 es
layout(local_size_x = 8, local_size_y = 8) in;
precision highp float; precision highp image2D;
layout(r32f, binding = 0) readonly uniform image2D uSrc;
layout(r32f, binding = 1) writeonly uniform image2D uDst;
uniform ivec2 uSrcSize; uniform ivec2 uDstSize; uniform int uReverseZ;
void main() { ivec2 p = ivec2(gl_GlobalInvocationID.xy); if (p.x >= uDstSize.x || p.y >= uDstSize.y) return;
  ivec2 b = p * 2; ivec2 mx = uSrcSize - 1;
  // GL mip sizes are floor(size / 2): with an odd source size the last destination texel must also cover the extra source row/column,
  // otherwise that strip is missing from every coarser level and could be culled wrongly.
  ivec2 n = ivec2(2) + ivec2((p.x == uDstSize.x - 1 && (uSrcSize.x & 1) == 1) ? 1 : 0, (p.y == uDstSize.y - 1 && (uSrcSize.y & 1) == 1) ? 1 : 0);
  float v = imageLoad(uSrc, min(b, mx)).r;
  for (int y = 0; y < n.y; ++y) for (int x = 0; x < n.x; ++x) { float s = imageLoad(uSrc, min(b + ivec2(x, y), mx)).r; v = uReverseZ != 0 ? min(v, s) : max(v, s); }  // farthest depth
  imageStore(uDst, p, vec4(v)); })";

const char* HZBOcclusionCuller::glslOcclusionFunction() {
  return R"(
uniform highp sampler2D uHzb; uniform int uHzbLevels; uniform ivec2 uHzbSize; uniform int uReverseZ;
// returns true when the world AABB is certainly hidden behind the depth pyramid
bool fl_hzbOccluded(vec3 mn, vec3 mx, mat4 vp) {
  vec2 lo = vec2(1e9), hi = vec2(-1e9); float nearest = uReverseZ != 0 ? -1e9 : 1e9;
  for (int i = 0; i < 8; ++i) {
    vec4 c = vp * vec4((i & 1) != 0 ? mx.x : mn.x, (i & 2) != 0 ? mx.y : mn.y, (i & 4) != 0 ? mx.z : mn.z, 1.0);
    if (c.w <= 1e-4) return false;
    vec3 n = c.xyz / c.w * 0.5 + 0.5; lo = min(lo, n.xy); hi = max(hi, n.xy);
    nearest = uReverseZ != 0 ? max(nearest, n.z) : min(nearest, n.z);
  }
  lo = clamp(lo, 0.0, 1.0); hi = clamp(hi, 0.0, 1.0);
  if (hi.x <= lo.x || hi.y <= lo.y) return false;
  vec2 px = (hi - lo) * vec2(uHzbSize);
  int mip = clamp(int(ceil(log2(max(max(px.x, px.y), 1.0)))), 0, uHzbLevels - 1);
  ivec2 ms = max(uHzbSize >> mip, ivec2(1)); ivec2 mxx = ms - 1;
  ivec2 a = clamp(ivec2(lo * vec2(ms)), ivec2(0), mxx), b = clamp(ivec2(hi * vec2(ms)), ivec2(0), mxx);
  float far = uReverseZ != 0 ? 1e9 : -1e9;
  for (int y = a.y; y <= b.y; ++y) for (int x = a.x; x <= b.x; ++x) {
    float s = texelFetch(uHzb, ivec2(x, y), mip).r; far = uReverseZ != 0 ? min(far, s) : max(far, s); }
  return uReverseZ != 0 ? (nearest + 1e-5 < far) : (nearest - 1e-5 > far);
})";
}

bool HZBOcclusionCuller::init() {
  auto& g = gl::api();
  if (!g.hasCompute) return false;
  mReady = mBuild0.compileCompute(kBuild0) && mDown.compileCompute(kDown);
  if (!mReady) FL_LOGW("HZB: compute shaders failed, HZB disabled");
  return mReady;
}

void HZBOcclusionCuller::shutdown() {
  auto& g = gl::api(); if (!gl::ok()) return;
  if (mDepthFbo) g.glDeleteFramebuffers(1, &mDepthFbo);
  if (mDepthTex) g.glDeleteTextures(1, &mDepthTex);
  if (mPyr) g.glDeleteTextures(1, &mPyr);
  mDepthFbo = mDepthTex = mPyr = 0; mBuild0.destroy(); mDown.destroy(); mReady = false;
}

void HZBOcclusionCuller::resize(int w, int h) {
  auto& g = gl::api();
  if (w == mW && h == mH && mPyr) return;
  if (mDepthFbo) g.glDeleteFramebuffers(1, &mDepthFbo);
  if (mDepthTex) g.glDeleteTextures(1, &mDepthTex);
  if (mPyr) g.glDeleteTextures(1, &mPyr);
  mW = w; mH = h; mLevels = 1; for (int m = std::max(w, h); m > 1; m >>= 1) ++mLevels;
  g.glGenTextures(1, &mDepthTex); g.glBindTexture(GL_TEXTURE_2D, mDepthTex);
  g.glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, w, h);
  g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  g.glGenFramebuffers(1, &mDepthFbo); g.glBindFramebuffer(GL_FRAMEBUFFER, mDepthFbo);
  g.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, mDepthTex, 0);
  g.glGenTextures(1, &mPyr); g.glBindTexture(GL_TEXTURE_2D, mPyr);
  g.glTexStorage2D(GL_TEXTURE_2D, mLevels, GL_R32F, w, h);
  g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST); g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  mBuilt = false;
}

bool HZBOcclusionCuller::captureDepth(GLuint srcFbo, int w, int h) {
  auto& g = gl::api(); if (!mReady) return false;
  resize(w, h);
  while (g.glGetError() != GL_NO_ERROR) {}
  g.glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo); g.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mDepthFbo);
  g.glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
  GLenum e = g.glGetError();
  g.glBindFramebuffer(GL_FRAMEBUFFER, srcFbo);
  if (e != GL_NO_ERROR) { static bool warned = false; if (!warned) { warned = true; FL_LOGW("HZB: depth blit failed (0x{:x}); depth buffer not blittable on this device", e); } return false; }
  return true;
}

void HZBOcclusionCuller::buildGPU(bool rz) {
  auto& g = gl::api(); if (!mReady || !mPyr) return;
  g.glUseProgram(mBuild0.id);
  g.glActiveTexture(GL_TEXTURE0); g.glBindTexture(GL_TEXTURE_2D, mDepthTex);
  g.glUniform1i(mBuild0.u("uDepth"), 0); g.glUniform2i(mBuild0.u("uSize"), mW, mH);
  g.glBindImageTexture(0, mPyr, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
  g.glDispatchCompute(GLuint((mW + 7) / 8), GLuint((mH + 7) / 8), 1);
  g.glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
  g.glUseProgram(mDown.id); g.glUniform1i(mDown.u("uReverseZ"), rz ? 1 : 0);
  for (int l = 1; l < mLevels; ++l) {
    int sw = std::max(1, mW >> (l - 1)), sh = std::max(1, mH >> (l - 1));      // GL mip sizes: floor(size / 2^l), at least 1
    int dw = std::max(1, mW >> l), dh = std::max(1, mH >> l);
    g.glBindImageTexture(0, mPyr, l - 1, GL_FALSE, 0, GL_READ_ONLY, GL_R32F);
    g.glBindImageTexture(1, mPyr, l, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
    g.glUniform2i(mDown.u("uSrcSize"), sw, sh); g.glUniform2i(mDown.u("uDstSize"), dw, dh);
    g.glDispatchCompute(GLuint((dw + 7) / 8), GLuint((dh + 7) / 8), 1);
    g.glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
  }
  g.glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

}  // namespace fl
