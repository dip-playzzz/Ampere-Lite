// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Hierarchical-Z occlusion culling: a max-depth mip pyramid built every N frames; each AABB costs one
// conservative texel test instead of a ray cast. A CPU reference implementation (used by the entity path,
// the sleep path and unit tests) and a GLES 3.1 compute implementation share the same maths.
#include <vector>
#include "Common.hpp"
#include "GL.hpp"

namespace fl {

class HZBOcclusionCuller {
 public:
  struct Pyramid {
    int w = 0, h = 0, levels = 0; bool reverseZ = false;
    std::vector<std::vector<float>> mips;   // mips[l] has size (ceil(w/2^l) x ceil(h/2^l)); farthest depth per texel
    int mipW(int l) const { return std::max(1, (w + (1 << l) - 1) >> l); }
    int mipH(int l) const { return std::max(1, (h + (1 << l) - 1) >> l); }
  };

  // ---- CPU reference
  static void buildCPU(const float* depth01, int w, int h, bool reverseZ, Pyramid& out);
  // true => the AABB is fully hidden behind geometry already in the pyramid (conservative).
  static bool occludedCPU(const Pyramid& p, const Mat4& viewProj, const AABB& box, float bias = 1e-5f);

  // ---- GPU
  bool init();                                       // compiles compute shaders (needs GLES >= 3.1)
  void shutdown();
  bool ready() const { return mReady; }
  // Copies the game's depth (read FBO) into our depth texture. Returns false if the blit isn't allowed.
  bool captureDepth(GLuint srcFbo, int w, int h);
  void buildGPU(bool reverseZ);
  GLuint pyramidTexture() const { return mPyr; }
  int levels() const { return mLevels; }
  int width() const { return mW; }
  int height() const { return mH; }
  bool due(uint64_t frame, int interval) const { return !mBuilt || frame - mLastBuild >= uint64_t(std::max(1, interval)); }
  void markBuilt(uint64_t frame) { mLastBuild = frame; mBuilt = true; }
  const Mat4& builtViewProj() const { return mBuiltVP; }
  void setBuiltViewProj(const Mat4& m) { mBuiltVP = m; }
  // The pyramid is rebuilt only every N frames, so occlusion tests must use the camera it was built with, not the current one.
  // vpRelative = proj * rotation-only view of the build frame; cam = camera position of the build frame.
  void setBuilt(const Mat4& vpRelative, const Vec3& cam) { mBuiltVPRel = vpRelative; mBuiltCam = cam; }
  const Mat4& builtViewProjRel() const { return mBuiltVPRel; }
  const Vec3& builtCam() const { return mBuiltCam; }
  // GLSL snippet shared with the culling compute shader (declares fl_hzbOccluded()).
  static const char* glslOcclusionFunction();

 private:
  bool mReady = false, mBuilt = false; uint64_t mLastBuild = 0; int mW = 0, mH = 0, mLevels = 0;
  GLuint mDepthTex = 0, mDepthFbo = 0, mPyr = 0; gl::Program mBuild0, mDown; Mat4 mBuiltVP, mBuiltVPRel; Vec3 mBuiltCam;
  void resize(int w, int h);
};

}  // namespace fl
