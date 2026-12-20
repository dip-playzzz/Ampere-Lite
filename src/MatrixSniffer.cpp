// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "MatrixSniffer.hpp"
#include <cmath>
#include <cstring>

namespace fl {
namespace {
inline bool nz(float v, float eps = 1e-4f) { return std::fabs(v) <= eps; }
inline bool isIdentity(const Mat4& m) { static const Mat4 id; for (int i = 0; i < 16; ++i) if (std::fabs(m.m[size_t(i)] - id.m[size_t(i)]) > 1e-6f) return false; return true; }
inline bool fin(const float* m) { for (int i = 0; i < 16; ++i) if (!std::isfinite(m[i])) return false; return true; }
}

bool looksPerspective(const float* m, float* aspect, float* fovY) {
  if (!fin(m)) return false;
  // column-major perspective: m[0]=f/a, m[5]=f, m[11]=+-1, m[15]=0, everything else of the first three columns' off-diagonals ~0
  if (!nz(m[1]) || !nz(m[2]) || !nz(m[3]) || !nz(m[4]) || !nz(m[6]) || !nz(m[7])) return false;
  if (!nz(m[12]) || !nz(m[13]) || !nz(m[15])) return false;
  if (std::fabs(std::fabs(m[11]) - 1.f) > 1e-3f) return false;
  float sx = std::fabs(m[0]), sy = std::fabs(m[5]);
  if (sx < 0.2f || sx > 30.f || sy < 0.2f || sy > 30.f) return false;
  float a = sy / sx; if (a < 0.3f || a > 4.5f) return false;
  if (std::fabs(m[8]) > 0.5f || std::fabs(m[9]) > 0.5f) return false;       // mild off-centre allowed (jitter / TAA)
  if (aspect) *aspect = a; if (fovY) *fovY = 2.f * std::atan(1.f / sy);
  return true;
}

bool looksRigidView(const float* m) {
  if (!fin(m)) return false;
  if (!nz(m[3]) || !nz(m[7]) || !nz(m[11]) || std::fabs(m[15] - 1.f) > 1e-4f) return false;
  const float* c0 = m; const float* c1 = m + 4; const float* c2 = m + 8;
  auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  if (std::fabs(dot(c0, c0) - 1.f) > 2e-3f || std::fabs(dot(c1, c1) - 1.f) > 2e-3f || std::fabs(dot(c2, c2) - 1.f) > 2e-3f) return false;
  if (std::fabs(dot(c0, c1)) > 2e-3f || std::fabs(dot(c0, c2)) > 2e-3f || std::fabs(dot(c1, c2)) > 2e-3f) return false;
  // right-handed rotation (det +1): c0 x c1 == c2
  float cx = c0[1] * c1[2] - c0[2] * c1[1], cy = c0[2] * c1[0] - c0[0] * c1[2], cz = c0[0] * c1[1] - c0[1] * c1[0];
  if (cx * c2[0] + cy * c2[1] + cz * c2[2] < 0.99f) return false;
  if (std::fabs(m[12]) > 1e7f || std::fabs(m[13]) > 1e7f || std::fabs(m[14]) > 1e7f) return false;
  return true;
}

void toColumnMajor(const float* in, bool rowMajor, float* out) {
  if (!rowMajor) { std::memcpy(out, in, 64); return; }
  for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) out[c * 4 + r] = in[r * 4 + c];
}

MatrixKind classify(const float* m) {
  MatrixKind k; k.projection = looksPerspective(m); k.view = !k.projection && looksRigidView(m);
  if (k.projection || k.view) return k;
  float t[16]; toColumnMajor(m, true, t);
  k.projection = looksPerspective(t); k.view = !k.projection && looksRigidView(t);
  return k;
}

size_t scanBlock(const void* data, size_t bytes, FoundMatrix* out, size_t maxOut) {
  const auto* p = static_cast<const uint8_t*>(data); size_t n = 0;
  for (size_t off = 0; off + 64 <= bytes && n < maxOut; off += 4) {
    // quick reject: a projection has |m[11]|==1; a view has m[15]==1; row-major forms have |m[14]|==1. Read just those three floats in
    // place: copying 64 bytes at every 4-byte step of a 64 KB buffer upload cost ~1 MB of memcpy per upload on the render thread.
    float f11, f14, f15; std::memcpy(&f11, p + off + 44, 4); std::memcpy(&f14, p + off + 56, 4); std::memcpy(&f15, p + off + 60, 4);
    bool cheap = (std::fabs(f11) > 0.99f && std::fabs(f11) < 1.01f) || std::fabs(f15 - 1.f) < 1e-3f || std::fabs(f14) > 0.99f;
    if (!cheap) continue;
    float m[16]; std::memcpy(m, p + off, 64);
    MatrixKind k = classify(m);
    if (k.projection || k.view) { out[n++] = {int(off), k.projection}; off += 60; }
  }
  return n;
}

void MatrixSniffer::feedMatrix(const float* in, bool transposeFlag) {
  float m[16]; toColumnMajor(in, transposeFlag, m);
  MatrixKind k = classify(m);
  if (!k.projection && !k.view) return;
  float cm[16];
  // classify() may have matched the row-major interpretation; re-derive the column-major form to store
  if (looksPerspective(m) || looksRigidView(m)) std::memcpy(cm, m, 64); else toColumnMajor(m, true, cm);
  std::lock_guard<std::mutex> l(mMutex);
  Mat4 mat; std::memcpy(mat.m.data(), cm, 64);
  if (k.projection) { mProj = mat; mHaveP = true; ++mProjSeen; vote(mVoteP, mNumP, mat); }
  else { mView = mat; mHaveV = true; ++mViewSeen; if (!isIdentity(mat)) vote(mVoteV, mNumV, mat); }   // identity = UI / unset transform, never the camera
  ++mGen;
}

void MatrixSniffer::vote(Vote* v, int& n, const Mat4& m) {
  for (int i = 0; i < n; ++i) if (std::memcmp(v[i].m.m.data(), m.m.data(), 64) == 0) { ++v[i].count; return; }
  if (n < kVotes) { v[n].m = m; v[n].count = 1; ++n; }
}

void MatrixSniffer::commitFrame() {
  std::lock_guard<std::mutex> l(mMutex);
  auto best = [](const Vote* v, int n) { int b = -1; for (int i = 0; i < n; ++i) if (b < 0 || v[i].count > v[b].count) b = i; return b; };
  bool changed = false;
  if (int b = best(mVoteP, mNumP); b >= 0) { mProj = mVoteP[b].m; mHaveP = true; changed = true; }
  if (int b = best(mVoteV, mNumV); b >= 0) { mView = mVoteV[b].m; mHaveV = true; changed = true; }
  mNumP = mNumV = 0;
  if (changed) ++mGen;
}

void MatrixSniffer::feed(const void* data, size_t bytes) {
  if (!data || bytes < 64 || bytes > 65536) return;
  FoundMatrix f[8]; size_t n = scanBlock(data, bytes, f, 8);
  for (size_t i = 0; i < n; ++i) { float m[16]; std::memcpy(m, static_cast<const uint8_t*>(data) + f[i].offset, 64); feedMatrix(m, false); }
}

bool MatrixSniffer::latest(Mat4& v, Mat4& p, uint64_t& gen) const {
  std::lock_guard<std::mutex> l(mMutex); if (!mHaveV || !mHaveP) return false; v = mView; p = mProj; gen = mGen; return true;
}
bool MatrixSniffer::positionPlausible() const {
  std::lock_guard<std::mutex> l(mMutex); if (!mHaveV) return false;
  return std::fabs(mView.m[12]) + std::fabs(mView.m[13]) + std::fabs(mView.m[14]) > 1e-3f;
}

}  // namespace fl
