// Host test: g++ -O2 -std=c++20 -I src src/Motion.cpp tests/motion_test.cpp -o /tmp/motion_test && /tmp/motion_test
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>
#include "Motion.hpp"
using namespace fstab;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

static float tex(float x, float y) {   // smooth, non-periodic test pattern
  return 128.f + 50.f * std::sin(x * 0.31f + 1.3f) * std::cos(y * 0.27f) + 40.f * std::sin(x * 0.11f + y * 0.13f + 2.f)
       + 25.f * std::sin(x * 0.83f - y * 0.57f);
}
static std::vector<uint8_t> frame(float ox, float oy, bool overlay = false) {
  std::vector<uint8_t> f(kCells * 4);
  for (int y = 0; y < kTH; ++y) for (int x = 0; x < kTW; ++x) {
    float v = tex(float(x) - ox, float(y) - oy);
    if (overlay && x >= 30 && x < 46 && y >= 14 && y < 26) v = float((unsigned(x * 73856093u) ^ unsigned(y * 19349663u)) * 2654435761u >> 24);   // static, non-repeating overlay box
    uint8_t b = uint8_t(std::clamp(v, 0.f, 255.f)); uint8_t* p = &f[(y * kTW + x) * 4]; p[0] = p[1] = p[2] = b; p[3] = 255;
  }
  return f;
}
int main() {
  { MotionEstimator e; auto a = frame(0, 0), b = frame(3, -2); e.push(a.data()); e.push(b.data()); auto r = e.estimate();
    CHECK(r.valid); CHECK(std::fabs(r.dx - 3.f) < 0.3f); CHECK(std::fabs(r.dy + 2.f) < 0.3f); CHECK(!r.staticScene);
    std::printf("shift (3,-2) -> (%.2f, %.2f) contrast %.2f\n", r.dx, r.dy, r.contrast); }
  { MotionEstimator e; auto a = frame(0, 0), b = frame(2.5f, 1.5f); e.push(a.data()); e.push(b.data()); auto r = e.estimate();
    CHECK(r.valid); CHECK(std::fabs(r.dx - 2.5f) < 0.3f); CHECK(std::fabs(r.dy - 1.5f) < 0.3f);
    std::printf("shift (2.5,1.5) -> (%.2f, %.2f)\n", r.dx, r.dy); }
  { MotionEstimator e; auto a = frame(0, 0); e.push(a.data()); e.push(a.data()); auto r = e.estimate(); CHECK(r.valid && r.staticScene); }
  { MotionEstimator e; std::vector<uint8_t> flat(kCells * 4, 120); e.push(flat.data()); e.push(flat.data()); auto r = e.estimate();
    CHECK(!r.valid || r.staticScene); }
  { MotionEstimator e; auto a = frame(0, 0), b = frame(14, 0); e.push(a.data()); e.push(b.data()); auto r = e.estimate();
    CHECK(!r.valid || std::fabs(r.dx) < kRadius); std::printf("out-of-window shift valid=%d\n", int(r.valid)); }
  { MotionEstimator e; auto a = frame(0, 0, true), b = frame(4, 0, true); e.push(a.data()); e.push(b.data()); auto r = e.estimate();
    CHECK(r.valid); const auto& m = e.overlayMask(); int inside = 0, outside = 0;
    for (int y = 0; y < kTH; ++y) for (int x = 0; x < kTW; ++x) { bool in = x >= 30 && x < 46 && y >= 14 && y < 26; if (m[y * kTW + x] > 128) (in ? inside : outside)++; }
    std::printf("overlay mask: %d cells inside the box, %d outside\n", inside, outside); CHECK(inside > 100); CHECK(outside < 80); }
  { MotionEstimator e; auto a = frame(0, 0), b = frame(3, -2); e.push(a.data()); e.push(b.data());
    auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < 200; ++i) e.estimate();
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 200;
    std::printf("estimate() on this host: %.3f ms (a phone's A76 core is roughly 2-4x slower)\n", ms); }
  std::printf(fails ? "FAILED\n" : "motion ok\n"); return fails;
}
