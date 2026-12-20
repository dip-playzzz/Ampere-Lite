// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "DistantGeneration.hpp"
#include <cmath>

namespace fl {
namespace {
uint32_t hash2(int x, int z, uint32_t seed) {
  uint32_t h = uint32_t(x) * 0x27d4eb2dU ^ uint32_t(z) * 0x165667b1U ^ seed * 0x9E3779B1U;
  h ^= h >> 15; h *= 0x85ebca6bU; h ^= h >> 13; h *= 0xc2b2ae35U; h ^= h >> 16; return h;
}
float grad(int ix, int iz, float dx, float dz, uint32_t seed) {
  float a = float(hash2(ix, iz, seed) & 0xFFFF) * (6.2831853f / 65536.f);
  return std::cos(a) * dx + std::sin(a) * dz;
}
float perlin(float x, float z, uint32_t seed) {
  int x0 = int(std::floor(x)), z0 = int(std::floor(z)); float fx = x - x0, fz = z - z0;
  float u = fx * fx * fx * (fx * (fx * 6 - 15) + 10), v = fz * fz * fz * (fz * (fz * 6 - 15) + 10);
  float n00 = grad(x0, z0, fx, fz, seed), n10 = grad(x0 + 1, z0, fx - 1, fz, seed);
  float n01 = grad(x0, z0 + 1, fx, fz - 1, seed), n11 = grad(x0 + 1, z0 + 1, fx - 1, fz - 1, seed);
  float a = n00 + u * (n10 - n00), b = n01 + u * (n11 - n01); return (a + v * (b - a)) * 1.4142f;  // ~[-1,1]
}
float fbm(float x, float z, uint32_t seed, int oct) {
  float amp = 1, freq = 1, sum = 0, norm = 0;
  for (int i = 0; i < oct; ++i) { sum += amp * perlin(x * freq, z * freq, seed + uint32_t(i) * 101u); norm += amp; amp *= 0.5f; freq *= 2.f; }
  return sum / norm;
}
}  // namespace

float DistantGeneration::terrainHeight(float wx, float wz, int seed) {
  uint32_t s = uint32_t(seed);
  float cont = fbm(wx / 900.f, wz / 900.f, s, 3);                 // continents
  float hills = fbm(wx / 180.f, wz / 180.f, s + 7, 4);
  float mount = std::max(0.f, fbm(wx / 420.f, wz / 420.f, s + 13, 4)) ;
  float y = 66.f + cont * 28.f + hills * 14.f + mount * mount * 150.f;
  return std::clamp(y, float(kWorldMinY + 1), 318.f);
}

LODColumn DistantGeneration::generate(int cx, int cz, int seed) {
  LODColumn c; c.cx = cx; c.cz = cz; c.flags = LODColumn::kProvisional;
  const float sea = 63.f;
  for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
    float wx = float(cx * 16 + x), wz = float(cz * 16 + z);
    float y = terrainHeight(wx, wz, seed);
    float top = std::max(y, sea);                       // water surface
    c.height[z * 16 + x] = uint16_t(std::clamp(top - kWorldMinY, 1.f, float(kWorldHeight)));
    float tint = fbm(wx / 140.f, wz / 140.f, uint32_t(seed) + 31u, 2) * 0.5f + 0.5f;
    uint8_t r, g, b;
    if (y < sea) { r = 38; g = 72; b = uint8_t(150 + 40 * (y / sea > 0 ? 0 : 0)); }                // water
    else if (y < sea + 2.5f) { r = 214; g = 200; b = 150; }                                       // beach
    else if (y < 150) { r = uint8_t(70 + 40 * tint); g = uint8_t(130 + 40 * tint); b = uint8_t(55 + 25 * tint); }   // grass
    else if (y < 215) { r = g = b = uint8_t(105 + 40 * tint); }                                   // rock
    else { r = g = b = 240; }                                                                      // snow
    c.color[z * 16 + x] = packRGB565(r, g, b);
  }
  c.deriveOccupancyFromHeight(); c.computeBiomeColor();
  return c;
}

int DistantGeneration::update(int ccx, int ccz, int vanilla, int maxEnqueue) {
  if (!active() || vanilla <= 0 || !mCache.isOpen()) return 0;
  const int maxR = int(std::ceil(maxRadius(vanilla)));
  int queued = 0;
  for (int ring = vanilla + 1; ring <= maxR && queued < maxEnqueue; ++ring) {          // nearest ring first
    for (int dz = -ring; dz <= ring && queued < maxEnqueue; ++dz) for (int dx = -ring; dx <= ring && queued < maxEnqueue; ++dx) {
      if (std::max(std::abs(dx), std::abs(dz)) != ring) continue;
      if (mInFlight.load() > 64) return queued;
      int cx = ccx + dx, cz = ccz + dz;
      if (mCache.has(cx, cz)) continue;
      mInFlight++;
      int seed = mCfg.worldSeed;
      mJobs.submit([this, cx, cz, seed] {
        if (active() && !mCache.has(cx, cz)) { LODColumn c = generate(cx, cz, seed); if (mCache.put(c) && mReady) mReady(cx, cz, true); }
        mInFlight--;
      }, JobPriority::Lowest);
      ++queued;
    }
  }
  return queued;
}

}  // namespace fl
