// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "LODMeshBuilder.hpp"
#include <bit>
#include <cstring>

namespace fl {
namespace {

struct Quant { int rb, gb, bb; };
constexpr Quant kQuant[4] = {{5, 6, 5}, {4, 4, 4}, {3, 3, 3}, {2, 3, 2}};  // coarser colour => bigger merged quads

uint8_t expandBits(uint32_t v, int bits) {   // replicate to 8 bits
  uint32_t r = v << (8 - bits);
  for (int s = bits; s < 8; s *= 2) r |= r >> s;
  return uint8_t(r);
}

struct Grid {
  int n = 0, slabs = 0, ycells = 0, s = 1, level = 0;
  std::vector<uint64_t> cols;        // [(z*n+x)*slabs + k]
  std::vector<uint16_t> key;         // quantised colour key per column
  std::vector<int> topBit;           // highest set bit per column or -1
  uint64_t& col(int x, int z, int k) { return cols[size_t((z * n + x) * slabs + k)]; }
  uint64_t col(int x, int z, int k) const { return cols[size_t((z * n + x) * slabs + k)]; }
};

uint16_t makeKey(int level, uint32_t r, uint32_t g, uint32_t b) {
  const Quant q = kQuant[level];
  return uint16_t((r >> (8 - q.rb)) | ((g >> (8 - q.gb)) << 5) | ((b >> (8 - q.bb)) << 11));   // r: 0-4, g: 5-10, b: 11-15
}
void keyToRGB(int level, uint16_t k, uint8_t& r, uint8_t& g, uint8_t& b) {
  const Quant q = kQuant[level];
  r = expandBits(k & 31u, q.rb); g = expandBits((k >> 5) & 63u, q.gb); b = expandBits((k >> 11) & 31u, q.bb);
}

void setBits(Grid& g, int x, int z, int cells) {   // bits [0, cells)
  for (int k = 0; k < g.slabs; ++k) {
    int lo = k * 64, hi = std::min(cells, lo + 64);
    if (hi <= lo) { g.col(x, z, k) = 0; continue; }
    int c = hi - lo; g.col(x, z, k) = c == 64 ? ~0ull : ((1ull << c) - 1);
  }
}

void avgColor(const LODColumn& c, int x0, int z0, int w, uint32_t& r, uint32_t& g, uint32_t& b) {
  uint32_t sr = 0, sg = 0, sb = 0, n = 0;
  for (int z = z0; z < z0 + w; ++z) for (int x = x0; x < x0 + w; ++x) {
    uint8_t rr, gg, bb; unpackRGB565(c.color[z * 16 + x], rr, gg, bb); sr += rr; sg += gg; sb += bb; ++n; }
  r = sr / n; g = sg / n; b = sb / n;
}

Grid buildGrid(const LODColumn& c, int level) {
  Grid g; g.level = level; g.s = 1 << level; g.n = 16 >> level; g.ycells = kWorldHeight / g.s;
  g.slabs = (g.ycells + 63) / 64;
  g.cols.assign(size_t(g.n * g.n * g.slabs), 0); g.key.assign(size_t(g.n * g.n), 0); g.topBit.assign(size_t(g.n * g.n), -1);
  for (int z = 0; z < g.n; ++z) for (int x = 0; x < g.n; ++x) {
    uint32_t r, gg, b; avgColor(c, x * g.s, z * g.s, g.s, r, gg, b);
    g.key[size_t(z * g.n + x)] = makeKey(level, r, gg, b);
    if (level <= 1) {                                   // heightfield mode
      int h = 0; for (int dz = 0; dz < g.s; ++dz) for (int dx = 0; dx < g.s; ++dx) h = std::max<int>(h, c.height[(z*g.s+dz)*16 + x*g.s+dx]);
      setBits(g, x, z, (h + g.s - 1) / g.s);
    } else if (level == 2) {                            // occupancy volume, 1 sample == 1 coarse cell
      const uint32_t(&o)[3] = c.occ[z * 4 + x];
      for (int cell = 0; cell < kOccCellsY; ++cell) if (LODColumn::getOcc(o, cell)) g.col(x, z, cell >> 6) |= 1ull << (cell & 63);
    } else {                                            // level 3: OR 2x2 samples x 2 vertical cells
      for (int dz = 0; dz < 2; ++dz) for (int dx = 0; dx < 2; ++dx) {
        const uint32_t(&o)[3] = c.occ[(z * 2 + dz) * 4 + x * 2 + dx];
        for (int cell = 0; cell < kOccCellsY; ++cell) if (LODColumn::getOcc(o, cell)) { int y = cell >> 1; g.col(x, z, y >> 6) |= 1ull << (y & 63); }
      }
    }
    for (int k = g.slabs - 1; k >= 0; --k) if (g.col(x, z, k)) { g.topBit[size_t(z * g.n + x)] = k * 64 + 63 - std::countl_zero(g.col(x, z, k)); break; }
  }
  return g;
}

// word of a "virtual" neighbour outside the chunk: solid up to (topBit - skirt), giving a short skirt.
uint64_t virtualWord(int topBit, int skirtCells, int k) {
  if (topBit < 0) return 0;
  int lim = topBit - skirtCells;
  if (lim < 0) return 0;
  if (lim >= k * 64 + 63) return ~0ull;
  if (lim < k * 64) return 0;
  int c = lim - k * 64 + 1; return c == 64 ? ~0ull : ((1ull << c) - 1);
}

struct Emitter {
  LODMesh& m; const Grid& g; int level; bool prov; int ys;
  float minY = 1e9f, maxY = -1e9f;
  void quad(const float (&p)[4][3], uint16_t key, float shade, int u1, int v1) {
    if (m.vertices.size() + 4 > 65535) { m.truncated = true; return; }
    uint8_t r, gg, b; keyToRGB(level, key, r, gg, b);
    uint8_t rgba[4] = {unorm8(r / 255.f * shade), unorm8(gg / 255.f * shade), unorm8(b / 255.f * shade), 255};
    static const uint8_t uvs[4][2] = {{0, 0}, {255, 0}, {255, 255}, {0, 255}};
    (void)u1; (void)v1;
    uint16_t base = uint16_t(m.vertices.size());
    for (int i = 0; i < 4; ++i) {
      LODVertex v{}; v.pos[0] = floatToHalf(p[i][0]); v.pos[1] = floatToHalf(p[i][1]); v.pos[2] = floatToHalf(p[i][2]);
      v.pos[3] = floatToHalf(float(level)); std::memcpy(v.rgba, rgba, 4);
      v.uv[0] = level <= 1 ? uvs[i][0] : 0; v.uv[1] = level <= 1 ? uvs[i][1] : 0;   // far levels: solid colour
      v.pad[0] = prov ? 255 : 0; v.pad[1] = unorm8(shade);
      minY = std::min(minY, p[i][1]); maxY = std::max(maxY, p[i][1]);
      m.vertices.push_back(v);
    }
    const uint16_t idx[6] = {0, 1, 2, 0, 2, 3};
    for (auto i : idx) m.indices.push_back(uint16_t(base + i));
  }
};

// Greedy merge of one 2D mask. rows[r] bit b set => face present; keys[r][b] = material.
template <class F>
void greedy(uint64_t* rows, const uint16_t (*keys)[64], int nRows, int nBits, F&& emit) {
  for (int r = 0; r < nRows; ++r) {
    while (rows[r]) {
      int b = std::countr_zero(rows[r]); uint16_t key = keys[r][b];
      int w = 1; while (b + w < nBits && ((rows[r] >> (b + w)) & 1ull) && keys[r][b + w] == key) ++w;
      uint64_t mask = (w == 64 ? ~0ull : ((1ull << w) - 1)) << b;
      int h = 1;
      for (; r + h < nRows; ++h) {
        if ((rows[r + h] & mask) != mask) break;
        bool same = true; for (int i = 0; i < w; ++i) if (keys[r + h][b + i] != key) { same = false; break; }
        if (!same) break;
      }
      for (int i = 0; i < h; ++i) rows[r + i] &= ~mask;
      emit(r, b, h, w, key);
    }
  }
}

}  // namespace

LODMesh LODMeshBuilder::build(const LODColumn& c, int level, const LODMeshOptions& opt) {
  level = std::clamp(level, 0, 3);
  LODMesh mesh; mesh.level = level; mesh.provisional = c.provisional();
  Grid g = buildGrid(c, level);
  const int n = g.n, S = g.slabs, s = g.s, skirt = std::max(1, opt.skirtBlocks / s);
  Emitter em{mesh, g, level, mesh.provisional, 0};
  const float fs = float(s);
  static const float kShade[6] = {1.0f, 0.5f, 0.8f, 0.8f, 0.65f, 0.65f};  // +Y -Y +X -X +Z -Z

  auto neighbour = [&](int x, int z, int ox, int oz, int k) -> uint64_t {
    int nx = x + ox, nz = z + oz;
    if (nx >= 0 && nx < n && nz >= 0 && nz < n) return g.col(nx, nz, k);
    return virtualWord(g.topBit[size_t(z * n + x)], skirt, k);
  };

  // ---------------- +Y / -Y : layer = y, rows = z, bits = x
  {
    std::vector<uint64_t> topM(size_t(n * n * S)), botM(size_t(n * n * S));
    for (int z = 0; z < n; ++z) for (int x = 0; x < n; ++x) for (int k = 0; k < S; ++k) {
      uint64_t cw = g.col(x, z, k);
      uint64_t above = (cw >> 1) | (k + 1 < S ? (g.col(x, z, k + 1) & 1ull) << 63 : 0);
      uint64_t below = (cw << 1) | (k > 0 ? g.col(x, z, k - 1) >> 63 : (1ull));   // world floor counts as solid
      topM[size_t((z * n + x) * S + k)] = cw & ~above; botM[size_t((z * n + x) * S + k)] = cw & ~below;
    }
    for (int dir = 0; dir < 2; ++dir) {
      auto& M = dir == 0 ? topM : botM;
      for (int y = 0; y < g.ycells; ++y) {
        uint64_t rows[16] = {}; uint16_t keys[16][64] = {}; bool any = false;
        for (int z = 0; z < n; ++z) for (int x = 0; x < n; ++x)
          if ((M[size_t((z * n + x) * S + (y >> 6))] >> (y & 63)) & 1ull) { rows[z] |= 1ull << x; keys[z][x] = g.key[size_t(z * n + x)]; any = true; }
        if (!any) continue;
        float fy = float((dir == 0 ? y + 1 : y)) * fs;
        greedy(rows, keys, n, n, [&](int r0, int b0, int h, int w, uint16_t key) {
          float x0 = b0 * fs, x1 = (b0 + w) * fs, z0 = r0 * fs, z1 = (r0 + h) * fs;
          float p[4][3] = {{x0, fy, z0}, {x0, fy, z1}, {x1, fy, z1}, {x1, fy, z0}};
          if (dir == 1) { std::swap(p[1], p[3]); }
          em.quad(p, key, kShade[dir], w, h);
        });
      }
    }
  }
  // ---------------- side faces
  struct Dir { int ox, oz; bool alongX; };            // alongX: layer axis = x (rows = z) else layer axis = z (rows = x)
  const Dir dirs[4] = {{1, 0, true}, {-1, 0, true}, {0, 1, false}, {0, -1, false}};
  for (int d = 0; d < 4; ++d) {
    const Dir D = dirs[d];
    for (int layer = 0; layer < n; ++layer) for (int k = 0; k < S; ++k) {
      uint64_t rows[16] = {}; uint16_t keys[16][64] = {}; bool any = false;
      for (int r = 0; r < n; ++r) {
        int x = D.alongX ? layer : r, z = D.alongX ? r : layer;
        uint64_t f = g.col(x, z, k) & ~neighbour(x, z, D.ox, D.oz, k);
        if (!f) continue;
        rows[r] = f; any = true;
        for (uint64_t t = f; t; t &= t - 1) keys[r][std::countr_zero(t)] = g.key[size_t(z * n + x)];
      }
      if (!any) continue;
      float plane = float(layer + ((D.ox > 0 || D.oz > 0) ? 1 : 0)) * fs;
      greedy(rows, keys, n, 64, [&](int r0, int b0, int h, int w, uint16_t key) {
        float y0 = float(k * 64 + b0) * fs, y1 = float(k * 64 + b0 + w) * fs, a0 = r0 * fs, a1 = (r0 + h) * fs;
        float p[4][3];
        if (D.alongX) { float q[4][3] = {{plane, y0, a0}, {plane, y1, a0}, {plane, y1, a1}, {plane, y0, a1}}; std::memcpy(p, q, sizeof(p)); }
        else { float q[4][3] = {{a0, y0, plane}, {a1, y0, plane}, {a1, y1, plane}, {a0, y1, plane}}; std::memcpy(p, q, sizeof(p)); }
        if (D.ox < 0 || D.oz < 0) std::swap(p[1], p[3]);
        em.quad(p, key, kShade[2 + d], w, h);
      });
    }
  }
  mesh.localMin = {0, em.minY < 1e8f ? em.minY : 0.f, 0};
  mesh.localMax = {16, em.maxY > -1e8f ? em.maxY : 0.f, 16};
  return mesh;
}

}  // namespace fl
