#pragma once
// Signature-free camera discovery. The renderer must upload its projection and view matrices to the GPU, so we recognise them
// by STRUCTURE (perspective-projection pattern, rigid-transform pattern) in glUniformMatrix4fv / UBO uploads, or inside the
// struct handed to a camera hook when its offsets are unknown. Pure logic (host-testable); the GL hooks live in GameBridge.cpp.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include "Common.hpp"

namespace fl {

struct MatrixKind { bool projection = false, view = false; };

// m = 16 floats in column-major order (OpenGL upload order). Transposed (row-major) data is handled by the *Rm variants.
bool looksPerspective(const float* m, float* aspect = nullptr, float* fovYRad = nullptr);
bool looksRigidView(const float* m);
MatrixKind classify(const float* m16);   // tries column-major, then row-major
void toColumnMajor(const float* m16, bool wasRowMajor, float* out);

struct FoundMatrix { int offset; bool projection; };
// Scans a memory block at 4-byte alignment; writes up to maxOut hits.
size_t scanBlock(const void* data, size_t bytes, FoundMatrix* out, size_t maxOut);

class MatrixSniffer {
 public:
  void feed(const void* data, size_t bytes);          // any upload; cheap rejection of non-matching data
  void feedMatrix(const float* m16, bool transposeFlag);
  bool latest(Mat4& view, Mat4& proj, uint64_t& generation) const;   // true once both a projection and a view were seen
  bool positionPlausible() const;                      // false when the view translation is ~0 (camera-relative rendering)
  uint64_t projSeen() const { return mProjSeen.load(); }
  uint64_t viewSeen() const { return mViewSeen.load(); }
 private:
  mutable std::mutex mMutex; Mat4 mView, mProj; bool mHaveV = false, mHaveP = false; uint64_t mGen = 0;
  std::atomic<uint64_t> mProjSeen{0}, mViewSeen{0};
};

}  // namespace fl
