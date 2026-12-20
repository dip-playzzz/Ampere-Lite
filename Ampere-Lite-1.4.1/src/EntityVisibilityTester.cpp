// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "EntityVisibilityTester.hpp"

namespace fl {

float EntityVisibilityTester::coverage(const AABB& b, const Mat4& vp, const HZBOcclusionCuller::Pyramid& p) {
  int visible = 0, total = 0;
  for (int iz = 0; iz < 3; ++iz) for (int iy = 0; iy < 3; ++iy) for (int ix = 0; ix < 3; ++ix) {
    float x = b.mn.x + (b.mx.x - b.mn.x) * float(ix) * 0.5f, y = b.mn.y + (b.mx.y - b.mn.y) * float(iy) * 0.5f, z = b.mn.z + (b.mx.z - b.mn.z) * float(iz) * 0.5f;
    ++total;
    auto c = vp.transform(x, y, z); if (c[3] <= 1e-4f) { ++visible; continue; }
    float nx = c[0] / c[3] * 0.5f + 0.5f, ny = c[1] / c[3] * 0.5f + 0.5f, nz = c[2] / c[3] * 0.5f + 0.5f;
    if (nx < 0 || nx > 1 || ny < 0 || ny > 1) continue;                       // sample outside the screen
    int px = std::clamp(int(nx * float(p.w)), 0, p.w - 1), py = std::clamp(int(ny * float(p.h)), 0, p.h - 1);
    float d = p.mips[0][size_t(py) * size_t(p.w) + size_t(px)];
    bool hidden = p.reverseZ ? (nz + 1e-5f < d) : (nz - 1e-5f > d);
    if (!hidden) ++visible;
  }
  return float(visible) / float(total);
}

EntityVisibilityTester::Result EntityVisibilityTester::test(const AABB& box, const Context& c, uint32_t group) const {
  Result r;
  if (mCfg.skipEntitiesInLod && c.isRealChunkLoaded) {                         // spec: no entities in LOD chunks
    int cx = floorDiv(int(std::floor(box.center().x)), 16), cz = floorDiv(int(std::floor(box.center().z)), 16);
    if (!c.isRealChunkLoaded(cx, cz)) { r.verdict = Verdict::Hidden; r.visibleFraction = 0; return r; }
  }
  float maxD = mCfg.distanceBlocks * std::max(0.1f, c.distanceScale);
  if (box.distSq(c.camPos) > maxD * maxD) { r.verdict = Verdict::Hidden; r.visibleFraction = 0; r.outOfRange = true; return r; }
  if (!mCfg.visibilityTester) return r;
  if (!c.frustum.intersects(box)) { r.verdict = Verdict::Hidden; r.visibleFraction = 0; return r; }
  if (c.pyramid && c.pyramid->levels > 0) {
    if (HZBOcclusionCuller::occludedCPU(*c.pyramid, c.viewProj, box)) { r.verdict = Verdict::Hidden; r.visibleFraction = 0; return r; }
    r.visibleFraction = coverage(box, c.viewProj, *c.pyramid);
  } else if (c.queryVerdict) {
    int q = c.queryVerdict(group); if (q == 0) { r.verdict = Verdict::Hidden; r.visibleFraction = 0; return r; }
  }
  r.verdict = r.visibleFraction < 0.999f ? Verdict::Partial : Verdict::Visible;
  if (r.visibleFraction < 0.04f) r.verdict = Verdict::Hidden;
  return r;
}

}  // namespace fl
