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
  { // static overlay over a moving picture: must become a mask only after several frames
    MotionEstimator e; int inside = 0, outside = 0; std::vector<int> insideByFrame;
    for (int f = 0; f < 7; ++f) { auto fr = frame(4.f * f, 0, true); e.push(fr.data()); if (e.ready()) {
      auto r = e.estimate(true); CHECK(r.valid); const auto& m = e.overlayMask(); inside = outside = 0;
      for (int y = 0; y < kTH; ++y) for (int x = 0; x < kTW; ++x) { bool in = x >= 30 && x < 46 && y >= 14 && y < 26; if (m[y * kTW + x] > 128) (in ? inside : outside)++; }
      insideByFrame.push_back(inside); } }
    std::printf("stable mask: inside the box per frame:"); for (int v : insideByFrame) std::printf(" %d", v); std::printf(" | outside at end: %d\n", outside);
    CHECK(insideByFrame.front() == 0);            // one frame of evidence is not enough
    CHECK(inside > 100); CHECK(outside < 40); }
  { // no overlay at all: the mask must stay (almost) empty while the picture moves
    MotionEstimator e; int lit = 0;
    for (int f = 0; f < 7; ++f) { auto fr = frame(4.f * f, 0, false); e.push(fr.data()); if (e.ready()) e.estimate(true); }
    for (auto v : e.overlayMask()) if (v > 128) ++lit;
    std::printf("no overlay: %d cells lit\n", lit); CHECK(lit < 25); }
  { // MotionGate
    MotionGate g; float vx, vy; MotionResult r; r.valid = true; r.dx = 3.f; r.dy = 0.f;
    CHECK(!g.accept(r, 1, true, vx, vy));         // first estimate: nothing to compare against
    CHECK(g.accept(r, 1, true, vx, vy) && std::fabs(vx - 3.f) < 1e-4f);
    r.dx = 3.4f; CHECK(g.accept(r, 1, true, vx, vy));                    // steady pan
    r.dx = -3.f; CHECK(!g.accept(r, 1, true, vx, vy));                   // reversal: reject
    r.dx = 6.5f; CHECK(!g.accept(r, 1, true, vx, vy)); r.dx = 6.6f; CHECK(!g.accept(r, 1, true, vx, vy));   // too fast
    r.dx = 4.0f; CHECK(!g.accept(r, 1, true, vx, vy)); r.dx = 4.2f; CHECK(g.accept(r, 1, true, vx, vy));    // recovers when steady
    r.dx = 8.f; CHECK(g.accept(r, 2, true, vx, vy) == false || std::fabs(vx - 4.f) < 1e-4f);                  // gap 2 halves the velocity
    CHECK(!g.accept(r, 3, true, vx, vy));                                // gap too large
    MotionResult bad; CHECK(!g.accept(bad, 1, true, vx, vy));            // invalid resets the history
    r.dx = 3.f; CHECK(!g.accept(r, 1, true, vx, vy));
    MotionGate loose; r.dx = 3.f; CHECK(loose.accept(r, 1, false, vx, vy)); }
  { MotionEstimator e; auto a = frame(0, 0), b = frame(3, -2); e.push(a.data()); e.push(b.data());
    auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < 200; ++i) e.estimate();
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 200;
    std::printf("estimate() on this host: %.3f ms (a phone's A76 core is roughly 2-4x slower)\n", ms); }
  std::printf(fails ? "FAILED\n" : "motion ok\n"); return fails;
}
