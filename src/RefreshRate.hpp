#pragma once
// Detects the display refresh rate from Choreographer vsync callbacks (NDK, API 29). Falls back to 0 = unknown.
#include <atomic>
#include <cstdint>
#include <thread>

namespace fstab {
class RefreshRate {
 public:
  void start();
  void stop();
  double hz() const { return mHz.load(std::memory_order_relaxed); }   // 0 until measured
 private:
  static void onFrame(int64_t frameTimeNanos, void* self);
  void run();
  std::thread mThread; std::atomic<bool> mRun{false}; std::atomic<double> mHz{0.0};
  int64_t mLast = 0; int64_t mDiffs[32] = {0}; int mN = 0, mHead = 0;
};
}  // namespace fstab
