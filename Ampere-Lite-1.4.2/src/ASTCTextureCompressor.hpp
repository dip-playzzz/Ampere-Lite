// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// ASTC LDR encoder for LOD textures. LOD ground colour is piecewise-constant by construction, so each
// block is written as an ASTC "void-extent" block holding the block's mean colour (valid ASTC, bit-exact
// with the spec, 128 bits per 4x4 (8 bpp) or 6x6 (3.56 bpp) block). No GPU or external tool required.
#include <cstdint>
#include <vector>
#include "GL.hpp"

namespace fl {

class ASTCTextureCompressor {
 public:
  static constexpr GLenum kFormat4x4 = 0x93B0, kFormat6x6 = 0x93B4;   // GL_COMPRESSED_RGBA_ASTC_{4x4,6x6}_KHR
  static int normalizeBlock(int b) { return b >= 6 ? 6 : 4; }
  static GLenum glFormat(int block) { return normalizeBlock(block) == 6 ? kFormat6x6 : kFormat4x4; }
  static size_t compressedSize(int w, int h, int block) {
    int b = normalizeBlock(block); return size_t((w + b - 1) / b) * size_t((h + b - 1) / b) * 16;
  }
  // rgba: w*h*4 bytes. Output size == compressedSize(). Edge blocks average only the covered texels.
  static void encodeRGBA8(const uint8_t* rgba, int w, int h, int block, std::vector<uint8_t>& out);
  // Reference decoder for void-extent blocks (tests / debugging). Returns false for any other block kind.
  static bool decodeVoidExtent(const uint8_t blk[16], uint8_t rgba8[4]);
};

}  // namespace fl
