// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// GL-level observer used by the hook layer. It tracks which framebuffer carries the 3D scene, PREDICTS it for
// the next frame from the previous one (largest depth-attached FBO) and tells the renderer exactly when the
// scene pass ends - the last moment its depth is still valid, right before the driver is told to discard it.
// That is where the HZB is captured and the LOD is drawn (depth test already rejects LOD behind real terrain).
#include <vector>
#include "Common.hpp"
#include "GL.hpp"

namespace fl {

class PredictiveEarlyZHook {
 public:
  struct Scene { GLuint fbo = 0; int w = 0, h = 0; bool valid() const { return w > 0 && h > 0; } };
  void setEnabled(bool e) { mEnabled = e; }
  void onBindFramebuffer(GLenum target, GLuint fbo) { if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER) mCurrent = fbo; }
  void onViewport(int x, int y, int w, int h);
  // Called for glInvalidateFramebuffer / glDiscardFramebufferEXT. Returns true if this call ends the scene pass.
  bool onInvalidate(GLenum target, int n, const GLenum* attachments);
  void onSwap() { if (mFrameBest.valid()) mPredicted = mFrameBest; mFrameBest = {}; mEndedThisFrame = false; mViewports.clear(); }
  const Scene& predicted() const { return mPredicted; }
  // Largest viewport seen on `fbo` this frame (the scene size); invalid if none.
  Scene sceneOf(GLuint fbo) const { Scene s; s.fbo = fbo; for (auto& v : mViewports) if (v.fbo == fbo) { s.w = v.w; s.h = v.h; } return s; }
  bool sceneEndedThisFrame() const { return mEndedThisFrame; }
  GLuint currentFbo() const { return mCurrent; }
  static bool hasDepth(int n, const GLenum* a) {
    for (int i = 0; i < n; ++i) if (a[i] == GL_DEPTH_ATTACHMENT || a[i] == GL_DEPTH_STENCIL_ATTACHMENT || a[i] == 0x1801 /*GL_DEPTH_EXT*/) return true;
    return false;
  }
 private:
  bool mEnabled = true, mEndedThisFrame = false; GLuint mCurrent = 0; Scene mPredicted, mFrameBest;
  struct VP { GLuint fbo; int w, h; }; std::vector<VP> mViewports;
};

}  // namespace fl
