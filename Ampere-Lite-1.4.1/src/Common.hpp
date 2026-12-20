// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// AmpereLite - shared math/utility types. Header-only, no Android/Preloader dependency
// so every algorithmic module can be unit-tested on the host.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <fmt/format.h>

namespace fl {

// ---------------------------------------------------------------- logging
enum class LogLevel { Debug, Info, Warn, Error };
using LogSink = void (*)(LogLevel, const char*);
inline LogSink& logSink() { static LogSink s = nullptr; return s; }
template <typename... A> void logf(LogLevel lv, fmt::format_string<A...> f, A&&... a) {
  std::string m = fmt::format(f, std::forward<A>(a)...);
  if (logSink()) logSink()(lv, m.c_str()); else std::fprintf(stderr, "[amperelite] %s\n", m.c_str());
}
#define FL_LOGI(...) ::fl::logf(::fl::LogLevel::Info, __VA_ARGS__)
#define FL_LOGW(...) ::fl::logf(::fl::LogLevel::Warn, __VA_ARGS__)
#define FL_LOGE(...) ::fl::logf(::fl::LogLevel::Error, __VA_ARGS__)
#define FL_LOGD(...) ::fl::logf(::fl::LogLevel::Debug, __VA_ARGS__)

// ---------------------------------------------------------------- math
struct Vec3 {
  float x = 0, y = 0, z = 0;
  Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
  Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
  float dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
  float length() const { return std::sqrt(dot(*this)); }
  Vec3 normalized() const { float l = length(); return l > 1e-12f ? *this * (1.f / l) : Vec3{}; }
};

// Column-major 4x4 (OpenGL convention): m[col*4+row].
struct Mat4 {
  std::array<float, 16> m{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
  static Mat4 identity() { return {}; }
  const float* data() const { return m.data(); }
  float& at(int r, int c) { return m[c * 4 + r]; }
  float at(int r, int c) const { return m[c * 4 + r]; }
  Mat4 operator*(const Mat4& o) const {
    Mat4 r; for (int c = 0; c < 4; ++c) for (int rr = 0; rr < 4; ++rr) {
      float s = 0; for (int k = 0; k < 4; ++k) s += at(rr, k) * o.at(k, c); r.at(rr, c) = s; }
    return r;
  }
  // returns clip-space xyzw
  std::array<float, 4> transform(float x, float y, float z, float w = 1.f) const {
    return {at(0,0)*x+at(0,1)*y+at(0,2)*z+at(0,3)*w, at(1,0)*x+at(1,1)*y+at(1,2)*z+at(1,3)*w,
            at(2,0)*x+at(2,1)*y+at(2,2)*z+at(2,3)*w, at(3,0)*x+at(3,1)*y+at(3,2)*z+at(3,3)*w};
  }
  static Mat4 perspective(float fovyRad, float aspect, float zn, float zf) {
    Mat4 r; r.m.fill(0); float f = 1.f / std::tan(fovyRad * 0.5f);
    r.at(0,0) = f / aspect; r.at(1,1) = f; r.at(2,2) = (zf + zn) / (zn - zf);
    r.at(2,3) = 2 * zf * zn / (zn - zf); r.at(3,2) = -1; return r;
  }
  static Mat4 lookAt(Vec3 eye, Vec3 fwd, Vec3 up = {0,1,0}) {
    Vec3 f = fwd.normalized();
    Vec3 s{f.y*up.z - f.z*up.y, f.z*up.x - f.x*up.z, f.x*up.y - f.y*up.x}; s = s.normalized();
    Vec3 u{s.y*f.z - s.z*f.y, s.z*f.x - s.x*f.z, s.x*f.y - s.y*f.x};
    Mat4 r; r.at(0,0)=s.x; r.at(0,1)=s.y; r.at(0,2)=s.z; r.at(1,0)=u.x; r.at(1,1)=u.y; r.at(1,2)=u.z;
    r.at(2,0)=-f.x; r.at(2,1)=-f.y; r.at(2,2)=-f.z;
    r.at(0,3) = -s.dot(eye); r.at(1,3) = -u.dot(eye); r.at(2,3) = f.dot(eye); return r;
  }
};

struct AABB {
  Vec3 mn, mx;
  Vec3 center() const { return (mn + mx) * 0.5f; }
  Vec3 extent() const { return (mx - mn) * 0.5f; }
  float distSq(const Vec3& p) const {
    float dx = std::max({mn.x - p.x, 0.f, p.x - mx.x}), dy = std::max({mn.y - p.y, 0.f, p.y - mx.y});
    float dz = std::max({mn.z - p.z, 0.f, p.z - mx.z}); return dx*dx + dy*dy + dz*dz;
  }
};

struct Frustum {
  std::array<std::array<float, 4>, 6> p{};  // normalized planes (nx,ny,nz,d), inside: dot+d >= 0
  static Frustum fromViewProj(const Mat4& vp) {
    Frustum f; auto row = [&](int r) { return std::array<float,4>{vp.at(r,0),vp.at(r,1),vp.at(r,2),vp.at(r,3)}; };
    auto r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
    for (int i = 0; i < 4; ++i) { f.p[0][i] = r3[i] + r0[i]; f.p[1][i] = r3[i] - r0[i];
      f.p[2][i] = r3[i] + r1[i]; f.p[3][i] = r3[i] - r1[i]; f.p[4][i] = r3[i] + r2[i]; f.p[5][i] = r3[i] - r2[i]; }
    for (auto& pl : f.p) { float l = std::sqrt(pl[0]*pl[0] + pl[1]*pl[1] + pl[2]*pl[2]);
      if (l > 1e-12f) for (auto& v : pl) v /= l; }
    return f;
  }
  bool intersects(const AABB& b) const {
    for (auto& pl : p) {
      float px = pl[0] >= 0 ? b.mx.x : b.mn.x, py = pl[1] >= 0 ? b.mx.y : b.mn.y, pz = pl[2] >= 0 ? b.mx.z : b.mn.z;
      if (pl[0]*px + pl[1]*py + pl[2]*pz + pl[3] < 0) return false;
    }
    return true;
  }
};

// ---------------------------------------------------------------- half float / packing
inline uint16_t floatToHalf(float f) {
  uint32_t x; std::memcpy(&x, &f, 4);
  uint32_t sign = (x >> 16) & 0x8000u; int32_t exp = int32_t((x >> 23) & 0xFF) - 127 + 15; uint32_t man = x & 0x7FFFFFu;
  if (((x >> 23) & 0xFF) == 0xFF) return uint16_t(sign | 0x7C00u | (man ? 0x200u : 0));
  if (exp >= 31) return uint16_t(sign | 0x7C00u);
  if (exp <= 0) { if (exp < -10) return uint16_t(sign); man |= 0x800000u; uint32_t sh = uint32_t(14 - exp);
    uint32_t h = man >> sh; if ((man >> (sh - 1)) & 1u) ++h; return uint16_t(sign | h); }
  uint32_t h = sign | (uint32_t(exp) << 10) | (man >> 13); if (man & 0x1000u) ++h; return uint16_t(h);
}
inline float halfToFloat(uint16_t h) {
  uint32_t sign = (h & 0x8000u) << 16, exp = (h >> 10) & 0x1F, man = h & 0x3FFu, r;
  if (exp == 0) { if (!man) r = sign; else { exp = 1; while (!(man & 0x400u)) { man <<= 1; --exp; } man &= 0x3FFu;
      r = sign | ((exp + 127 - 15) << 23) | (man << 13); } }
  else if (exp == 31) r = sign | 0x7F800000u | (man << 13);
  else r = sign | ((exp + 127 - 15) << 23) | (man << 13);
  float f; std::memcpy(&f, &r, 4); return f;
}
inline uint8_t unorm8(float v) { return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); }
inline uint16_t packRGB565(uint8_t r, uint8_t g, uint8_t b) { return uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }
inline void unpackRGB565(uint16_t c, uint8_t& r, uint8_t& g, uint8_t& b) {
  r = uint8_t(((c >> 11) & 31) * 255 / 31); g = uint8_t(((c >> 5) & 63) * 255 / 63); b = uint8_t((c & 31) * 255 / 31);
}

// ---------------------------------------------------------------- time
inline double nowMs() {
  using namespace std::chrono; return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// ---------------------------------------------------------------- chunk keys
inline uint64_t chunkKey(int32_t cx, int32_t cz) { return (uint64_t(uint32_t(cx)) << 32) | uint32_t(cz); }
inline int32_t keyX(uint64_t k) { return int32_t(k >> 32); }
inline int32_t keyZ(uint64_t k) { return int32_t(k & 0xFFFFFFFFu); }
// Coarse 4x4-chunk region id used by the occlusion-query ring. Unsigned arithmetic: the signed product overflowed (undefined behaviour) far from the origin.
inline uint32_t queryGroup(int cx, int cz) { return (uint32_t(cx >> 2) * 73856093u) ^ (uint32_t(cz >> 2) * 19349663u); }
inline int floorDiv(int a, int b) { int q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }

constexpr int kChunkSize = 16;
constexpr int kWorldMinY = -64;
constexpr int kWorldHeight = 384;          // -64 .. 320
constexpr int kOccCellsY = kWorldHeight / 4;  // 96 vertical coarse cells (4 blocks each)

// Shared, thread-safe quality knobs written by AdaptiveQualityManager / thermal / memory pressure
// and read by the renderers every frame.
struct QualityState {
  std::atomic<float> lodDistanceScale{1.f};
  std::atomic<float> entityDistanceScale{1.f};
  std::atomic<float> resolutionScale{1.f};
  std::atomic<float> speculativeDistanceScale{1.f};
  std::atomic<bool> distantGenAllowed{true};
  std::atomic<int> vramPoolMB{512};
  std::atomic<int> aggressiveEviction{0};
};

}  // namespace fl
