// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// GPU-driven culling. The CPU only uploads the candidate list and issues ONE compute dispatch; the GPU
// runs frustum + HZB tests and writes DrawElementsIndirectCommand records (instanceCount = 0 or 1).
// GLES has no core MultiDrawIndirect, so the CPU replays N tiny glDrawElementsIndirect calls from the same
// buffer (or one glMultiDrawElementsIndirectEXT when the extension exists). Occlusion queries run in a
// 2-3 frame pipeline and feed a speculative "assume visible" mask so latency never causes pop-in.
#include <unordered_map>
#include <vector>
#include "Common.hpp"
#include "GL.hpp"

namespace fl {

#pragma pack(push, 4)
struct CullCandidate {            // std430 compatible (48 bytes)
  float mn[4];                    // xyz = world AABB min (camera-relative), w unused
  float mx[4];
  uint32_t indexCount, firstIndex; int32_t baseVertex; uint32_t flags;  // flags: bit0 reuse previous result, bit1 fresh/unknown
};
struct DrawElementsIndirectCmd { uint32_t count, instanceCount, firstIndex; int32_t baseVertex; uint32_t reservedMustBeZero; };
#pragma pack(pop)
static_assert(sizeof(CullCandidate) == 48 && sizeof(DrawElementsIndirectCmd) == 20, "layout");

struct CullFrameParams {
  Mat4 viewProj;                  // camera-relative (translation removed) to match candidate coordinates
  int width = 0, height = 0;
  bool reverseZ = false;
  bool frustum = true, useHZB = false;
  GLuint hzbTex = 0; int hzbLevels = 0, hzbW = 0, hzbH = 0;
  Mat4 hzbViewProj;               // camera-relative view-projection the pyramid was BUILT with (may be a few frames old)
  float hzbShift[3] = {0, 0, 0};  // current camera - build camera: moves current camera-relative boxes into the build frame's space
  float maxDistance = 0;          // 0 = unlimited
};

// Decides which candidates may reuse last frame's GPU result (temporal occlusion reuse).
class TemporalReuse {
 public:
  void configure(bool enabled, int maxReuseFrames) { mEnabled = enabled; mMax = std::max(0, maxReuseFrames); }
  // cameraMoved: result of SleepDetector-like thresholds (large motion => revalidate everything).
  void beginFrame(uint64_t frame, bool cameraMovedFar) { mFrame = frame; mFar = cameraMovedFar; }
  uint32_t flagsFor(uint32_t id);   // call once per candidate
 private:
  bool mEnabled = true, mFar = false; int mMax = 2; uint64_t mFrame = 0;
  std::unordered_map<uint32_t, uint64_t> mSeen;   // id -> last frame submitted
};

class OcclusionQueryRing {
 public:
  bool init(int latencyFrames);
  void shutdown();
  void beginFrame(uint64_t frame);                                   // collects finished queries (never blocks)
  void test(uint32_t groupId, const float mn[3], const float mx[3], const float (&viewProj)[16]);   // issue proxy-box query
  bool likelyVisible(uint32_t groupId) const;                       // speculative: true until proven hidden
  void forget(uint32_t groupId) { mState.erase(groupId); }
  bool ready() const { return mReady; }
 private:
  struct Slot { GLuint q = 0; uint32_t group = 0; uint64_t frame = 0; bool pending = false; };
  struct State { int hiddenFrames = 0; };
  std::vector<Slot> mSlots; size_t mNext = 0; int mLatency = 3; uint64_t mFrame = 0;
  std::unordered_map<uint32_t, State> mState;
  gl::Program mProg; GLuint mVao = 0; bool mReady = false;
};

class GPUCullingPipeline {
 public:
  bool init();
  void shutdown();
  bool ready() const { return mReady; }
  // Uploads `list` (already front-to-back sorted) and dispatches the culling compute shader.
  void submit(const std::vector<CullCandidate>& list, const std::vector<uint32_t>& ids, const CullFrameParams& p);
  GLuint commandBuffer() const { return mCmds.id; }
  size_t commandCount() const { return mCount; }
  // CPU fallback so culling still works without GLES 3.1 (frustum only).
  static void cullCPU(const std::vector<CullCandidate>& list, const Frustum& f, std::vector<DrawElementsIndirectCmd>& out);
  static std::vector<uint32_t> sortFrontToBack(const std::vector<CullCandidate>& list);   // returns permutation
  TemporalReuse& temporal() { return mTemporal; }
  OcclusionQueryRing& queries() { return mQueries; }
 private:
  bool mReady = false; size_t mCount = 0, mVisCapacity = 0;
  gl::Program mProg; gl::Buffer mCand, mCmds, mVis, mIds;
  TemporalReuse mTemporal; OcclusionQueryRing mQueries;
};

}  // namespace fl
