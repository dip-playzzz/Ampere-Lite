#pragma once
// Async LOD generation: runs at Priority::Lowest on little cores, never on the main thread.
#include <functional>
#include "JobSystem.hpp"
#include "LODData.hpp"
#include "WorldLODCache.hpp"

namespace fl {

class LODChunkGenerator {
 public:
  using ReadyCallback = std::function<void(int cx, int cz, bool provisional)>;
  LODChunkGenerator(JobSystem& jobs, WorldLODCache& cache) : mJobs(jobs), mCache(cache) {}
  void setReadyCallback(ReadyCallback cb) { mReady = std::move(cb); }
  // Called when a full chunk is loaded: the snapshot is already a copy, so the game thread is free again.
  void submit(const ChunkSnapshot& snap);
  // Real terrain that was already reduced to a column (chunk pre-generation). Same path as submit(): cache + ready callback.
  void submitColumn(const LODColumn& col);
  static LODColumn simplify(const ChunkSnapshot& snap);
  uint64_t generated() const { return mGenerated.load(); }
 private:
  JobSystem& mJobs; WorldLODCache& mCache; ReadyCallback mReady; std::atomic<uint64_t> mGenerated{0};
};

}  // namespace fl
