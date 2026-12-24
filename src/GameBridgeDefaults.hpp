// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Default signature lists for GameBridge. NOTHING here is a silent placeholder: every entry is either a real pattern with its
// provenance, or a commented-out entry that names the symbol and says why it is missing.
#include <string>
#include <vector>

namespace fl::defaults {

// ---- DynamicResolutionController::update(this, double, double) -------------------------------------------------------------
// Source: RenderScale-Bedrock 0.6.1 (src/main.cpp, kSigDrcUpdate) - generated there with mksig.py from libminecraftpe.so 1.26.52
// (function at +0x10fcdfec, 192 bytes, unique in .text, already wildcarded for relocated ADRP/BL operands).
// Layout used by RenderScale (1.26.52): obj+0x10 (u8) == 1 -> scale lives at obj+0x90, otherwise at obj+0x00 (double, 1.0 = 100%).
// 1.26.66.01_RC0 (arm64-v8a): this exact pattern matches EXACTLY ONCE in the whole libminecraftpe.so (file offset 0x11931088, 192 bytes).
// 1.26.70 (arm64-v8a, libminecraftpe 26.70, 343,574,896 bytes): the pattern still matches EXACTLY ONCE (file offset 0x11816800, 192 bytes),
// checked with tools/sigscan.py. The layout WAS re-verified by disassembly on 26.70: the function that follows the matched one in .text
// reads u8 obj+0x10; when it is 1 it computes the smoothed scale into double obj+0x90 (with obj+0x80/0x88 history and a flag at obj+0x98),
// otherwise it clamps the scale to [.., 1.0] and stores it at double obj+0x00. That is exactly what hkDrc reads. Not run on a device.
// 1.26.71.01_RC0 (arm64-v8a, libminecraftpe 26.71, 340,430,632 bytes, sha256 09179300...f76b78): still EXACTLY ONCE (file offset 0x1183cab4). In the 384-byte
// window around the match 378 bytes equal 26.66's, and the instructions hkDrc depends on sit at the same positions in the function that follows
// (ldrb [obj+0x10], str d [obj+0x90] x2, str d [obj+0x00] x2), checked with tools/check_game_update.py. Static check only; not run on a device.
// Only verified by its authors on 1.26.52. Other builds need a new pattern (add it to gameBridge.dynamicResolutionSignatures;
// the resolver tries the list in order, like mtbinloader2's RPMC_PATTERNS).
inline std::vector<std::string> dynamicResolutionSignatures() {
  return {
      "09 00 66 9E ?? ?? ?? ?? ?? ?? ?? ?? 3F 01 08 EB ?? ?? ?? ?? 18 20 60 1E"
      " ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 00 38 62 1E 60 08 60 1E"
      " 40 28 60 1E ?? ?? ?? ?? 29 00 66 9E ?? ?? ?? ?? 3F 01 08 EB ?? ?? ?? ??"
      " 38 20 60 1E ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 21 38 60 1E"
      " 41 08 61 1E 00 28 61 1E ?? ?? ?? ?? C0 03 5F D6 ?? ?? ?? ?? ?? ?? ?? ??"
      " ?? ?? ?? ?? 29 00 66 9E ?? ?? ?? ?? 3F 01 08 EB ?? ?? ?? ?? C0 03 5F D6"
      " ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? C0 03 5F D6 ?? ?? ?? ?? ?? ?? ?? ??"
      " ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 42 C0 22 1E 41 38 61 1E 21 18 62 1E",
  };
}

// ---- Camera (view/projection) ---------------------------------------------------------------------------------------------
// NOT FOUND: no camera function signature exists in LeviLaunchroid (its preloader_signature_rules_source.json only has
// pauseMenu/hudScreen/isShowingMenu), in mtbinloader2 (only ResourcePackManager ctor + AAsset PLT hooks) or in RenderScale
// (only DynamicResolutionController::update). Deriving one needs libminecraftpe.so of the exact game version, which this build
// environment does not have. Signature-free fallback in use instead: gameBridge.sniffGlMatrices (structural recognition of the
// projection/view matrices in glUniformMatrix4fv and UBO uploads) -> AmpereLiteRenderer::setCamera.
// inline std::vector<std::string> cameraSignatures() { return { /* "<pattern>" */ }; }   // symbol: unknown (camera/LevelRenderer matrices)

// ---- Chunk loaded ---------------------------------------------------------------------------------------------------------
// NOT FOUND (same reason). Candidates to locate with a disassembler: LevelChunk "finished loading" / ChunkSource::postProcess ->
// LevelChunk::setLoaded/changeState, and the offsets of LevelChunk::mPosition, the heightmap array and the biome colour data.
// Left for the next round (Distant Generation feeds the LOD meanwhile).
// inline std::vector<std::string> chunkLoadedSignatures() { return { /* "<pattern>" */ }; } // symbol: LevelChunk loaded callback

}  // namespace fl::defaults
