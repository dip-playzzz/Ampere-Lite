#pragma once
// CPU-side global-motion estimation on tiny luma thumbnails. No GL/Android dependency: unit-tested on the host.
#include <array>
#include <cstdint>

namespace fstab {

constexpr int kTW = 80, kTH = 45;       // thumbnail size (GL row order: row 0 = bottom of the screen)
constexpr int kRadius = 7;              // search radius in thumbnail pixels
constexpr int kCells = kTW * kTH;

struct MotionResult {
  bool valid = false;        // trustworthy estimate (distinct best match, inside the search window)
  bool staticScene = false;  // nothing moved at all
  float dx = 0, dy = 0;      // content displacement previous -> current, thumbnail pixels (y up)
  float contrast = 0;        // 0..1: how much better the best match is than the average one
  float meanDiff = 0;        // mean absolute luma difference at the best shift
};

class MotionEstimator {
 public:
  void reset();
  void push(const uint8_t* rgba);           // kTW*kTH RGBA pixels, GL row order
  bool ready() const { return mCount >= 2; }
  // previous -> current; also updates the overlay (HUD) mask. stableMask: a cell must look static for several moving frames
  // in a row and have static neighbours before it is treated as HUD (isolated / flickering cells caused visible seams).
  MotionResult estimate(bool stableMask = true);
  const std::array<uint8_t, kCells>& overlayMask() const { return mMask; }   // 255 = static overlay, do not warp
  const std::array<uint8_t, kCells>& currentLuma() const { return mCur; }
 private:
  std::array<uint8_t, kCells> mPrev{}, mCur{}, mMask{};
  std::array<float, kCells> mMaskF{};
  std::array<uint8_t, kCells> mStaticCount{};
  int mCount = 0;
};


// Decides whether an estimate may drive an extra frame. Velocities are per real frame (thumbnail pixels, y up).
class MotionGate {
 public:
  void reset() { mHave = false; mPx = mPy = 0; }
  // gapFrames: real frames between the two thumbnails the estimate was made from.
  bool accept(const MotionResult& r, int gapFrames, bool strict, float& vx, float& vy);
  static constexpr float kMaxVelocity = 5.0f;   // faster turns are not a translation any more: do not generate
 private:
  bool mHave = false; float mPx = 0, mPy = 0;
};

}  // namespace fstab
