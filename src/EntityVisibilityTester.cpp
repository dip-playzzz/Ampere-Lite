// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "EntityVisibilityTester.hpp"

namespace fl {
namespace {

bool finiteVec3(const Vec3& v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool validBox(const AABB& b) {
  if (!finiteVec3(b.mn) || !finiteVec3(b.mx) || b.mn.x > b.mx.x || b.mn.y > b.mx.y || b.mn.z > b.mx.z) return false;
  const Vec3 center = b.center(), extent = b.extent();
  // Keep the later chunk-index conversion and bounding-sphere math in a
  // representable range; invalid/overflowed actor data must fail open.
  return finiteVec3(center) && finiteVec3(extent) && std::fabs(center.x) <= 3.2e7f &&
         std::fabs(center.y) <= 1.0e6f && std::fabs(center.z) <= 3.2e7f;
}

EntityVisibilityTester::Result failOpen(EntityVisibilityTester::Result r) {
  r.verdict = EntityVisibilityTester::Verdict::Visible;
  r.visibleFraction = 1.f;
  r.outOfRange = false;
  r.behindCamera = false;
  r.playerProtected = false;
  r.failOpen = true;
  return r;
}

}  // namespace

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
  const bool actorPolicy = c.actor != nullptr || c.cullBehind || c.protectPlayers;

  // A bad actor handle or coordinate must never turn into a blind cull. The
  // legacy path is unchanged unless one of the new opt-in fields is in use.
  if (actorPolicy && (!validBox(box) || !finiteVec3(c.camPos) || !std::isfinite(c.distanceScale))) return failOpen(r);

  if (c.protectPlayers) {
    // Presence of a callback alone is not validation. Require both the exact-
    // build validation flag and a callable classifier, and fail open if either
    // is missing or the classifier throws a C++ exception.
    if (!c.actor || !c.isPlayer || !c.playerClassifierValidated) return failOpen(r);
    bool isPlayer = false;
    try { isPlayer = c.isPlayer(c.actor); }
    catch (...) { return failOpen(r); }
    if (isPlayer) { r.playerProtected = true; return r; }
  }

  if (mCfg.skipEntitiesInLod && c.isRealChunkLoaded) {                         // spec: no entities in LOD chunks
    int cx = floorDiv(int(std::floor(box.center().x)), 16), cz = floorDiv(int(std::floor(box.center().z)), 16);
    if (!c.isRealChunkLoaded(cx, cz)) { r.verdict = Verdict::Hidden; r.visibleFraction = 0; return r; }
  }
  float maxD = mCfg.distanceBlocks * std::max(0.1f, c.distanceScale);
  float distanceSq = box.distSq(c.camPos);
  if (actorPolicy && (!std::isfinite(maxD) || maxD < 0.f || !std::isfinite(distanceSq))) return failOpen(r);
  if (distanceSq > maxD * maxD) { r.verdict = Verdict::Hidden; r.visibleFraction = 0; r.outOfRange = true; return r; }

  // LeviBoost-style backface culling is deliberately conservative: use the
  // AABB's bounding-sphere radius and reject only when every point is behind
  // the camera plane. A box straddling the plane is kept for the normal
  // frustum/HZB/query tests (or kept outright in distance-only mode).
  if (c.cullBehind && c.hasForward) {
    float forwardLengthSq = c.forward.dot(c.forward);
    if (std::isfinite(forwardLengthSq) && forwardLengthSq > 1e-12f) {
      Vec3 forward = c.forward * (1.f / std::sqrt(forwardLengthSq));
      float radius = box.extent().length();
      float dot = (box.center() - c.camPos).dot(forward);
      if (std::isfinite(radius) && std::isfinite(dot) && dot < -radius) {
        r.verdict = Verdict::Hidden; r.visibleFraction = 0; r.behindCamera = true; return r;
      }
    }
  }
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
