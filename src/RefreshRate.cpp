#include "RefreshRate.hpp"
#include <android/choreographer.h>
#include <android/looper.h>
#include <algorithm>
#include "Common.hpp"

namespace fstab {

void RefreshRate::onFrame(int64_t t, void* selfPtr) {
  auto* self = static_cast<RefreshRate*>(selfPtr);
  if (!self->mRun.load(std::memory_order_relaxed)) return;
  if (self->mLast > 0) {
    const int64_t d = t - self->mLast;
    if (d > 4'000'000 && d < 50'000'000) {                     // 20..250 Hz
      self->mDiffs[self->mHead] = d; self->mHead = (self->mHead + 1) % 32; self->mN = std::min(self->mN + 1, 32);
      if (self->mN >= 16) {
        int64_t s[32]; std::copy(self->mDiffs, self->mDiffs + self->mN, s); std::sort(s, s + self->mN);
        self->mHz.store(1e9 / double(s[self->mN / 2]), std::memory_order_relaxed);
      }
    }
  }
  self->mLast = t;
  AChoreographer_postFrameCallback64(AChoreographer_getInstance(), &RefreshRate::onFrame, self);
}

void RefreshRate::run() {
  ALooper_prepare(0);
  AChoreographer* ch = AChoreographer_getInstance();
  if (!ch) { FSTAB_LOGW("Choreographer unavailable: set the display Hz manually"); return; }
  AChoreographer_postFrameCallback64(ch, &RefreshRate::onFrame, this);
  while (mRun.load(std::memory_order_relaxed)) ALooper_pollOnce(250, nullptr, nullptr, nullptr);
}

void RefreshRate::start() {
  if (mRun.exchange(true)) return;
  mLast = 0; mN = 0; mHead = 0; mHz.store(0.0);
  mThread = std::thread([this] { run(); });
}
void RefreshRate::stop() {
  if (!mRun.exchange(false)) return;
  if (mThread.joinable()) mThread.join();
}

}  // namespace fstab
