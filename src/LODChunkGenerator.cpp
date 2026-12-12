#include "LODChunkGenerator.hpp"

namespace fl {

LODColumn LODChunkGenerator::simplify(const ChunkSnapshot& s) {
  LODColumn c; c.cx = s.cx; c.cz = s.cz; c.flags = 0;
  for (int i = 0; i < 256; ++i) { c.height[i] = uint16_t(std::min<int>(s.height[i], kWorldHeight)); c.color[i] = s.color[i]; }
  if (s.hasOcc) std::memcpy(c.occ, s.occ, sizeof(c.occ)); else c.deriveOccupancyFromHeight();
  c.computeBiomeColor();
  return c;
}

void LODChunkGenerator::submit(const ChunkSnapshot& snap) {
  mJobs.submit([this, snap] {
    LODColumn c = simplify(snap);
    mCache.put(c);                    // real data always wins over provisional
    ++mGenerated;
    if (mReady) mReady(c.cx, c.cz, false);
  }, JobPriority::Lowest);
}

void LODChunkGenerator::submitColumn(const LODColumn& col) {
  mJobs.submit([this, col] {
    mCache.put(col);
    ++mGenerated;
    if (mReady) mReady(col.cx, col.cz, false);
  }, JobPriority::Lowest);
}

}  // namespace fl
