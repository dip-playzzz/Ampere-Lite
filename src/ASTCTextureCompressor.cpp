// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "ASTCTextureCompressor.hpp"
#include <cstring>

namespace fl {

void ASTCTextureCompressor::encodeRGBA8(const uint8_t* px, int w, int h, int block, std::vector<uint8_t>& out) {
  const int b = normalizeBlock(block), bw = (w + b - 1) / b, bh = (h + b - 1) / b;
  out.assign(size_t(bw) * bh * 16, 0);
  for (int by = 0; by < bh; ++by) for (int bx = 0; bx < bw; ++bx) {
    uint32_t sum[4] = {}, n = 0;
    for (int y = by * b; y < std::min(h, by * b + b); ++y) for (int x = bx * b; x < std::min(w, bx * b + b); ++x) {
      const uint8_t* p = px + (size_t(y) * w + x) * 4; for (int c = 0; c < 4; ++c) sum[c] += p[c]; ++n; }
    uint8_t* o = out.data() + (size_t(by) * bw + bx) * 16;
    o[0] = 0xFC; o[1] = 0xFD;                       // bits[11:0] = 0xDFC: void-extent, LDR, 2D
    std::memset(o + 2, 0xFF, 6);                    // extent coordinates all ones = "no extent"
    for (int c = 0; c < 4; ++c) {                   // 16-bit UNORM R,G,B,A (little endian)
      uint16_t v = uint16_t((sum[c] / std::max(1u, n)) * 257u); o[8 + c * 2] = uint8_t(v); o[9 + c * 2] = uint8_t(v >> 8); }
  }
}

bool ASTCTextureCompressor::decodeVoidExtent(const uint8_t blk[16], uint8_t rgba8[4]) {
  if (blk[0] != 0xFC || (blk[1] & 0x0F) != 0x0D) return false;    // low 12 bits must be 0xDFC (bit 9 = 0 => LDR)
  for (int c = 0; c < 4; ++c) { uint16_t v = uint16_t(blk[8 + c * 2] | (blk[9 + c * 2] << 8)); rgba8[c] = uint8_t((v + 128) / 257); }
  return true;
}

}  // namespace fl
