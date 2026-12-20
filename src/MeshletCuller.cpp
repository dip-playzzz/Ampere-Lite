// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "MeshletCuller.hpp"
#include <numeric>

namespace fl {
namespace {
uint32_t expand10(uint32_t v) { v = (v | (v << 16)) & 0x030000FFu; v = (v | (v << 8)) & 0x0300F00Fu; v = (v | (v << 4)) & 0x030C30C3u; v = (v | (v << 2)) & 0x09249249u; return v; }
uint32_t morton(float x, float y, float z) { return (expand10(uint32_t(std::clamp(x, 0.f, 1.f) * 1023.f)) << 2) | (expand10(uint32_t(std::clamp(y, 0.f, 1.f) * 1023.f)) << 1) | expand10(uint32_t(std::clamp(z, 0.f, 1.f) * 1023.f)); }
Vec3 P(const float* p, uint32_t i) { return {p[i * 3], p[i * 3 + 1], p[i * 3 + 2]}; }
AABB transformBox(const AABB& b, const Mat4& m) {
  AABB o{{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
  for (int i = 0; i < 8; ++i) { auto c = m.transform((i & 1) ? b.mx.x : b.mn.x, (i & 2) ? b.mx.y : b.mn.y, (i & 4) ? b.mx.z : b.mn.z);
    o.mn = {std::min(o.mn.x, c[0]), std::min(o.mn.y, c[1]), std::min(o.mn.z, c[2])}; o.mx = {std::max(o.mx.x, c[0]), std::max(o.mx.y, c[1]), std::max(o.mx.z, c[2])}; }
  return o;
}
}  // namespace

MeshletMesh MeshletCuller::build(const float* pos, size_t vc, const uint32_t* idx, size_t ic, int maxTris) {
  MeshletMesh out; maxTris = std::clamp(maxTris, 64, 128);
  size_t tc = ic / 3; if (!tc || !vc) return out;
  Vec3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
  for (size_t i = 0; i < vc; ++i) { Vec3 p = P(pos, uint32_t(i)); mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)}; mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)}; }
  Vec3 ext = mx - mn; ext = {std::max(ext.x, 1e-6f), std::max(ext.y, 1e-6f), std::max(ext.z, 1e-6f)};
  std::vector<std::pair<uint32_t, uint32_t>> order(tc);
  for (size_t t = 0; t < tc; ++t) {
    Vec3 c = (P(pos, idx[t * 3]) + P(pos, idx[t * 3 + 1]) + P(pos, idx[t * 3 + 2])) * (1.f / 3.f);
    order[t] = {morton((c.x - mn.x) / ext.x, (c.y - mn.y) / ext.y, (c.z - mn.z) / ext.z), uint32_t(t)};
  }
  std::sort(order.begin(), order.end());
  out.indices.reserve(ic);
  for (size_t s = 0; s < tc; s += size_t(maxTris)) {
    size_t e = std::min(tc, s + size_t(maxTris)); Meshlet m; m.firstIndex = uint32_t(out.indices.size());
    AABB b{{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}}; Vec3 axis{}; std::vector<Vec3> normals;
    for (size_t k = s; k < e; ++k) {
      uint32_t t = order[k].second; uint32_t a = idx[t * 3], bb = idx[t * 3 + 1], c = idx[t * 3 + 2];
      out.indices.push_back(a); out.indices.push_back(bb); out.indices.push_back(c);
      for (uint32_t v : {a, bb, c}) { Vec3 p = P(pos, v); b.mn = {std::min(b.mn.x, p.x), std::min(b.mn.y, p.y), std::min(b.mn.z, p.z)}; b.mx = {std::max(b.mx.x, p.x), std::max(b.mx.y, p.y), std::max(b.mx.z, p.z)}; }
      Vec3 e1 = P(pos, bb) - P(pos, a), e2 = P(pos, c) - P(pos, a);
      Vec3 n{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x}; n = n.normalized();
      if (n.length() > 0.5f) { normals.push_back(n); axis = axis + n; }
    }
    m.indexCount = uint32_t(out.indices.size()) - m.firstIndex; m.bounds = b;
    axis = axis.normalized();
    if (axis.length() > 0.5f && !normals.empty()) {                    // cone: the widest deviation from the mean normal
      float mind = 1.f; for (auto& n : normals) mind = std::min(mind, n.dot(axis));
      if (mind > 0.1f) { m.hasCone = true; m.coneAxis = axis; m.coneCutoff = mind; }   // all normals within acos(mind) of axis
    }
    out.meshlets.push_back(m);
  }
  return out;
}

void MeshletCuller::cull(const MeshletMesh& mm, const Mat4& model, const Vec3& cam, const Frustum& f, const Mat4& vp,
                         const HZBOcclusionCuller::Pyramid* pyr, std::vector<uint32_t>& vis) {
  vis.clear();
  // model rotation only (assumes uniform scale) for the normal cone
  for (uint32_t i = 0; i < mm.meshlets.size(); ++i) {
    const Meshlet& m = mm.meshlets[i]; AABB wb = transformBox(m.bounds, model);
    if (!f.intersects(wb)) continue;
    if (m.hasCone) {                                                    // back-facing cluster: every triangle faces away
      auto a = model.transform(m.coneAxis.x, m.coneAxis.y, m.coneAxis.z, 0.f); Vec3 axis = Vec3{a[0], a[1], a[2]}.normalized();
      Vec3 toCam = (cam - wb.center()).normalized();
      float sinHalf = std::sqrt(std::max(0.f, 1.f - m.coneCutoff * m.coneCutoff));   // sin of the cone half-angle
      // visible if some normal could point toward the camera: dot(axis,toCam) > -sinHalf (+ box-size slack)
      float slack = wb.extent().length() / std::max((cam - wb.center()).length(), 1e-3f);
      if (axis.dot(toCam) < -sinHalf - slack) continue;
    }
    if (pyr && HZBOcclusionCuller::occludedCPU(*pyr, vp, wb)) continue;
    vis.push_back(i);
  }
}

void MeshletCuller::appendCandidates(const MeshletMesh& mm, const Mat4& model, const Vec3& cam, uint32_t baseVertex, uint32_t firstIndexOffset, std::vector<CullCandidate>& out) {
  for (auto& m : mm.meshlets) {
    AABB wb = transformBox(m.bounds, model); CullCandidate c{};
    c.mn[0] = wb.mn.x - cam.x; c.mn[1] = wb.mn.y - cam.y; c.mn[2] = wb.mn.z - cam.z; c.mx[0] = wb.mx.x - cam.x; c.mx[1] = wb.mx.y - cam.y; c.mx[2] = wb.mx.z - cam.z;
    c.indexCount = m.indexCount; c.firstIndex = firstIndexOffset + m.firstIndex; c.baseVertex = int32_t(baseVertex); c.flags = 2u;   // fresh: always tested
    out.push_back(c);
  }
}

}  // namespace fl
