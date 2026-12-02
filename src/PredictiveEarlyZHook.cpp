#include "PredictiveEarlyZHook.hpp"

namespace fl {

void PredictiveEarlyZHook::onViewport(int, int, int w, int h) {
  for (auto& v : mViewports) if (v.fbo == mCurrent) { v.w = std::max(v.w, w); v.h = std::max(v.h, h); return; }
  mViewports.push_back({mCurrent, w, h});
}

bool PredictiveEarlyZHook::onInvalidate(GLenum, int n, const GLenum* att) {
  if (!mEnabled || !hasDepth(n, att)) return false;
  int w = 0, h = 0; for (auto& v : mViewports) if (v.fbo == mCurrent) { w = v.w; h = v.h; }
  Scene s{mCurrent, w, h};
  if (s.valid() && int64_t(s.w) * s.h > int64_t(mFrameBest.w) * mFrameBest.h) mFrameBest = s;   // largest depth FBO wins
  // Only the predicted scene FBO (or, in the first frames, any big one) triggers the scene-end event.
  bool match = mPredicted.valid() ? (mCurrent == mPredicted.fbo && !mEndedThisFrame) : (s.valid() && !mEndedThisFrame && s.w >= 640);
  if (match) { mEndedThisFrame = true; return true; }
  return false;
}

}  // namespace fl
