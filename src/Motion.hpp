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
  MotionResult estimate();                  // previous -> current; also updates the overlay (HUD) mask
  const std::array<uint8_t, kCells>& overlayMask() const { return mMask; }   // 255 = static overlay, do not warp
  const std::array<uint8_t, kCells>& currentLuma() const { return mCur; }
 private:
  std::array<uint8_t, kCells> mPrev{}, mCur{}, mMask{};
  std::array<float, kCells> mMaskF{};
  int mCount = 0;
};

}  // namespace fstab
