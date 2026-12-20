// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "JobSystem.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#if defined(__linux__) || defined(__ANDROID__)
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace fl {

std::vector<int> JobSystem::detectLittleCores() {
  std::vector<std::pair<long, int>> caps;
  int n = int(std::thread::hardware_concurrency());
  for (int i = 0; i < n; ++i) {
    std::ifstream f("/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpu_capacity");
    long cap = 0;
    if (!(f >> cap)) {  // fallback: max frequency
      std::ifstream g("/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpufreq/cpuinfo_max_freq");
      g >> cap;
    }
    if (cap <= 0) continue;            // offline core or unreadable sysfs: not a candidate
    caps.push_back({cap, i});
  }
  std::vector<int> out;
  if (caps.empty()) return out;
  long mn = caps[0].first, mx = caps[0].first;
  for (auto& c : caps) { mn = std::min(mn, c.first); mx = std::max(mx, c.first); }
  if (mn == mx) return out;  // homogeneous CPU: no pinning
  for (auto& c : caps) if (c.first == mn) out.push_back(c.second);
  return out;
}

JobSystem::JobSystem(int workers, bool little) : mLittle(little) {
  if (little) mCores = detectLittleCores();
  if (workers <= 0) {
    int hc = int(std::thread::hardware_concurrency());
    workers = mCores.empty() ? std::max(1, hc / 4) : std::min<int>(int(mCores.size()), 3);
    workers = std::max(1, workers);
  }
  for (int i = 0; i < workers; ++i) mThreads.emplace_back([this, i] { workerMain(i); });
}

JobSystem::~JobSystem() {
  { std::lock_guard<std::mutex> l(mMutex); mStop = true; }
  mCv.notify_all();
  for (auto& t : mThreads) if (t.joinable()) t.join();
}

JobSystem::Ticket JobSystem::submit(Job job, JobPriority prio) {
  auto t = std::make_shared<std::atomic<bool>>(false);
  { std::lock_guard<std::mutex> l(mMutex); mQueues[int(prio)].push_back({std::move(job), t}); }
  mCv.notify_one();
  return t;
}

void JobSystem::setPaused(bool p) { { std::lock_guard<std::mutex> l(mMutex); mPaused = p; } mCv.notify_all(); }
void JobSystem::setLowPriorityPaused(bool p) { { std::lock_guard<std::mutex> l(mMutex); mLowPaused = p; } mCv.notify_all(); }

size_t JobSystem::pending() const {
  std::lock_guard<std::mutex> l(mMutex);
  size_t n = 0; for (auto& q : mQueues) n += q.size(); return n;
}

void JobSystem::waitIdle() {
  std::unique_lock<std::mutex> l(mMutex);
  mIdleCv.wait(l, [this] {
    size_t n = 0; for (auto& q : mQueues) n += q.size();
    return mStop || (n == 0 && mRunning == 0);
  });
}

void JobSystem::workerMain(int index) {
#if defined(__linux__) || defined(__ANDROID__)
  if (mLittle && !mCores.empty()) {
    cpu_set_t set; CPU_ZERO(&set);
    for (int c : mCores) CPU_SET(c, &set);
    sched_setaffinity(0, sizeof(set), &set);  // 0 = calling thread
  }
  setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#endif
  (void)index;
  for (;;) {
    Entry e;
    {
      std::unique_lock<std::mutex> l(mMutex);
      for (;;) {
        if (mStop) return;
        bool found = false;
        if (!mPaused) {
          for (int p = 0; p < 4 && !found; ++p) {
            if (p >= int(JobPriority::Low) && mLowPaused) break;
            if (!mQueues[p].empty()) { e = std::move(mQueues[p].front()); mQueues[p].pop_front(); found = true; }
          }
        }
        if (found) break;
        mIdleCv.notify_all();
        mCv.wait(l);
      }
      ++mRunning;
    }
    if (!e.cancelled->load()) { try { e.job(); } catch (...) {} }
    { std::lock_guard<std::mutex> l(mMutex); --mRunning; }
    mIdleCv.notify_all();
  }
}

}  // namespace fl
