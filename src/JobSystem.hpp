// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Priority job system. LOD work uses Priority::Lowest and runs on the little cores
// (lowest cpu_capacity) with a nice value bump so it never steals time from the render thread.
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include "Common.hpp"

namespace fl {

enum class JobPriority : int { High = 0, Normal = 1, Low = 2, Lowest = 3 };

class JobSystem {
 public:
  using Job = std::function<void()>;
  using Ticket = std::shared_ptr<std::atomic<bool>>;  // set to true to cancel before it runs

  explicit JobSystem(int workers = 0, bool preferLittleCores = true);
  ~JobSystem();
  JobSystem(const JobSystem&) = delete;
  JobSystem& operator=(const JobSystem&) = delete;

  Ticket submit(Job job, JobPriority prio = JobPriority::Normal);
  void setPaused(bool paused);                 // thermal/battery: stop dequeuing Low/Lowest jobs
  void setLowPriorityPaused(bool paused);
  void waitIdle();
  size_t pending() const;
  int workerCount() const { return int(mThreads.size()); }
  // Cores chosen for background work (exposed for logs/tests).
  const std::vector<int>& cores() const { return mCores; }
  static std::vector<int> detectLittleCores();

 private:
  struct Entry { Job job; Ticket cancelled; };
  void workerMain(int index);
  mutable std::mutex mMutex;
  std::condition_variable mCv, mIdleCv;
  std::deque<Entry> mQueues[4];
  std::vector<std::thread> mThreads;
  std::vector<int> mCores;
  bool mStop = false, mPaused = false, mLowPaused = false;
  size_t mRunning = 0;
  bool mLittle;
};

}  // namespace fl
