#include "Motion.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace fstab {

void MotionEstimator::reset() { mCount = 0; mMaskF.fill(0.f); mMask.fill(0); mStaticCount.fill(0); }

void MotionEstimator::push(const uint8_t* rgba) {
  mPrev = mCur;
  for (int i = 0; i < kCells; ++i) {
    const uint8_t* p = rgba + i * 4;
    mCur[i] = uint8_t((p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8);
  }
  // [1 2 1] blur in both directions: keeps the cost function smooth so the sub-pixel refinement is accurate.
  std::array<uint8_t, kCells> tmp = mCur;
  for (int y = 0; y < kTH; ++y) for (int x = 1; x < kTW - 1; ++x) tmp[y * kTW + x] = uint8_t((mCur[y * kTW + x - 1] + 2 * mCur[y * kTW + x] + mCur[y * kTW + x + 1] + 2) >> 2);
  for (int y = 1; y < kTH - 1; ++y) for (int x = 0; x < kTW; ++x) mCur[y * kTW + x] = uint8_t((tmp[(y - 1) * kTW + x] + 2 * tmp[y * kTW + x] + tmp[(y + 1) * kTW + x] + 2) >> 2);
  if (mCount < 2) ++mCount;
}

MotionResult MotionEstimator::estimate(bool stableMask) {
  MotionResult r;
  if (!ready()) return r;
  // Region of interest: stay clear of the borders (search window) and of the bottom rows (hotbar / touch controls).
  const int x0 = kRadius + 1, x1 = kTW - kRadius - 1;
  const int y0 = 10, y1 = kTH - kRadius - 1;
  const int n = (x1 - x0) * (y1 - y0);
  constexpr int S = 2 * kRadius + 1;
  float best = 1e30f, sum = 0; int bx = 0, by = 0;
  for (int sy = -kRadius; sy <= kRadius; ++sy)
    for (int sx = -kRadius; sx <= kRadius; ++sx) {
      int acc = 0;
      for (int y = y0; y < y1; ++y) {
        const uint8_t* c = &mCur[y * kTW];
        const uint8_t* p = &mPrev[(y - sy) * kTW - sx];
        for (int x = x0; x < x1; ++x) acc += std::abs(int(c[x]) - int(p[x]));
      }
      float v = float(acc) / float(n);
      sum += v;
      if (v < best) { best = v; bx = sx; by = sy; }
    }
  const float mean = sum / float(S * S);
  r.meanDiff = best; r.contrast = mean > 1e-3f ? std::clamp((mean - best) / mean, 0.f, 1.f) : 0.f;
  const bool interior = std::abs(bx) < kRadius && std::abs(by) < kRadius;
  if (interior) {
    // Sub-pixel refinement: squared difference against the previous thumbnail sampled bilinearly at fractional shifts
    // (line search in 1/4 pixel steps, x then y then x again, which also copes with coupled x/y motion).
    auto ssdF = [&](float sx, float sy) {
      float acc = 0;
      for (int y = y0; y < y1; ++y) {
        const float py = float(y) - sy; const int iy = int(std::floor(py)); const float ay = py - float(iy);
        const uint8_t* r0 = &mPrev[iy * kTW]; const uint8_t* r1 = r0 + kTW;
        for (int x = x0; x < x1; ++x) {
          const float px = float(x) - sx; const int ix = int(std::floor(px)); const float ax = px - float(ix);
          const float top = float(r0[ix]) + ax * float(int(r0[ix + 1]) - int(r0[ix]));
          const float bot = float(r1[ix]) + ax * float(int(r1[ix + 1]) - int(r1[ix]));
          const float d = float(mCur[y * kTW + x]) - (top + ay * (bot - top));
          acc += d * d;
        }
      }
      return acc / float(n);
    };
    float fx = float(bx), fy = float(by);
    auto lineX = [&]() { float bv = 1e30f, bxx = fx; for (int i = -4; i <= 4; ++i) { float c = float(bx) + 0.25f * float(i); float v = ssdF(c, fy); if (v < bv) { bv = v; bxx = c; } } fx = bxx; };
    auto lineY = [&]() { float bv = 1e30f, byy = fy; for (int i = -4; i <= 4; ++i) { float c = float(by) + 0.25f * float(i); float v = ssdF(fx, c); if (v < bv) { bv = v; byy = c; } } fy = byy; };
    lineX(); lineY(); lineX();
    r.dx = fx; r.dy = fy;
  }
  const bool flat = mean < 1.5f;                       // nothing to lock onto (sky, fog, black screen)
  r.staticScene = interior && bx == 0 && by == 0 && best < 1.0f;
  r.valid = interior && best < 28.f && (r.staticScene || (!flat && r.contrast >= 0.25f));
  if (!r.valid) r.dx = r.dy = 0;

  // Overlay (HUD) mask: cells that did not change although the scene moved are static overlays.
  const float mag = std::sqrt(r.dx * r.dx + r.dy * r.dy);
  const int rx = int(std::lround(r.dx)), ry = int(std::lround(r.dy));
  const bool moving = r.valid && mag >= 0.6f;
  if (!stableMask) {
    for (int i = 0; i < kCells; ++i) mMaskF[i] *= 0.85f;
    if (moving) {
      for (int y = 0; y < kTH; ++y) for (int x = 0; x < kTW; ++x) {
        int px = std::clamp(x - rx, 0, kTW - 1), py = std::clamp(y - ry, 0, kTH - 1);
        int cur = mCur[y * kTW + x];
        int still = std::abs(cur - int(mPrev[y * kTW + x]));
        int comp = std::abs(cur - int(mPrev[py * kTW + px]));
        if (still < 6 && comp > 14) mMaskF[y * kTW + x] = 1.f;
      }
    }
  } else {
    // A cell must look static (unchanged although the picture moved) in 3 moving frames, and at least 3 cells of its 3x3
    // neighbourhood must agree; otherwise a flickering patch next to shifted pixels shows up as a tear.
    if (moving) {
      for (int y = 0; y < kTH; ++y) for (int x = 0; x < kTW; ++x) {
        int px = std::clamp(x - rx, 0, kTW - 1), py = std::clamp(y - ry, 0, kTH - 1);
        int cur = mCur[y * kTW + x];
        int still = std::abs(cur - int(mPrev[y * kTW + x]));
        int comp = std::abs(cur - int(mPrev[py * kTW + px]));
        uint8_t& c = mStaticCount[y * kTW + x];
        if (still < 6 && comp > 14) { if (c < 8) ++c; } else if (c > 0) --c;
      }
    }
    for (int i = 0; i < kCells; ++i) mMaskF[i] *= 0.92f;
    for (int y = 0; y < kTH; ++y) for (int x = 0; x < kTW; ++x) {
      if (mStaticCount[y * kTW + x] < 3) continue;
      int agree = 0;
      for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx)
        if (mStaticCount[std::clamp(y + dy, 0, kTH - 1) * kTW + std::clamp(x + dx, 0, kTW - 1)] >= 3) ++agree;
      if (agree >= 4) mMaskF[y * kTW + x] = 1.f;
    }
  }
  for (int i = 0; i < kCells; ++i) mMask[i] = uint8_t(std::clamp(mMaskF[i], 0.f, 1.f) * 255.f + 0.5f);
  return r;
}

bool MotionGate::accept(const MotionResult& r, int gapFrames, bool strict, float& vx, float& vy) {
  vx = vy = 0;
  if (!r.valid || r.staticScene || gapFrames < 1 || gapFrames > 2) { mHave = false; return false; }
  vx = r.dx / float(gapFrames); vy = r.dy / float(gapFrames);
  if (!strict) { mHave = true; mPx = vx; mPy = vy; return true; }
  const float mag = std::sqrt(vx * vx + vy * vy);
  bool ok = mag <= kMaxVelocity && mHave;                 // two consecutive estimates are needed to compare
  if (ok) {
    const float pm = std::sqrt(mPx * mPx + mPy * mPy), dv = std::sqrt((vx - mPx) * (vx - mPx) + (vy - mPy) * (vy - mPy));
    ok = dv <= std::max(0.8f, 0.35f * std::max(mag, pm));   // a sudden change means acceleration: extrapolating it would overshoot
  }
  mHave = true; mPx = vx; mPy = vy;                        // remembered even when rejected, so the next frame can be compared
  return ok;
}

}  // namespace fstab
