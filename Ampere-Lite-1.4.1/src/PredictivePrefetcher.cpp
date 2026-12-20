// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "PredictivePrefetcher.hpp"

namespace fl {

Vec3 PredictivePrefetcher::observe(const Vec3& pos, double dt) {
  if (mHave && dt > 1e-4) {
    Vec3 inst = (pos - mLast) * float(1.0 / dt);
    if (inst.length() < 200.f) mVel = mVel * 0.8f + inst * 0.2f;      // exponential smoothing; ignore teleports
    else mVel = {};
  }
  mLast = pos; mHave = true; return mVel;
}

std::vector<uint64_t> PredictivePrefetcher::predict(const Vec3& pos, int vanillaR, int lodR, const std::function<bool(int, int)>& have) const {
  std::vector<uint64_t> out;
  if (!mCfg.enabled) return out;
  Vec3 hv{mVel.x, 0, mVel.z}; float sp = hv.length();
  if (sp < 4.f) return out;                                            // walking pace: the normal scan is enough
  Vec3 dir = hv * (1.f / sp);
  float ahead = std::min(float(lodR), (sp * mCfg.lookAheadSeconds) / 16.f + float(vanillaR));
  std::vector<std::pair<float, uint64_t>> cand;
  int ccx = floorDiv(int(std::floor(pos.x)), 16), ccz = floorDiv(int(std::floor(pos.z)), 16);
  int R = int(std::ceil(ahead)) + 2;
  for (int dz = -R; dz <= R; ++dz) for (int dx = -R; dx <= R; ++dx) {
    float d = std::sqrt(float(dx * dx + dz * dz)); if (d < float(vanillaR) || d > ahead) continue;
    float along = (float(dx) * dir.x + float(dz) * dir.z) / std::max(d, 1e-3f);
    if (along < 0.82f) continue;                                       // ~35 degree cone around the heading
    if (have(ccx + dx, ccz + dz)) continue;
    cand.push_back({d, chunkKey(ccx + dx, ccz + dz)});
  }
  std::sort(cand.begin(), cand.end());
  for (auto& c : cand) { if (int(out.size()) >= mCfg.maxChunksPerFrame) break; out.push_back(c.second); }
  return out;
}

}  // namespace fl
