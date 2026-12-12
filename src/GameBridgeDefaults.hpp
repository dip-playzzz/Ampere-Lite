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


// ---- MainChunkSource::getExistingChunk (vtable slot 4), used by the chunk pre-generator ---------------------------------------
// Source: LeviLOD probe.h (kSigSlot4, 96 instructions, derived on 1.26.66.1 where the function was at RVA 0x10b68264).
// 26.70 (arm64-v8a): matches EXACTLY ONCE at file offset 0x1049e874 (tools/sigscan.py). The function is byte-identical in size to the
// 66.1 one (slot4 - destructor = 0xe8, slot5 - slot4 = 0x204 in both builds), so this is the same code.
// The pre-generator does NOT use fixed addresses: from this one hit it finds the class vtable at run time (the only 8-byte slot in the
// library's data that points to it) and reads destructor/shutdown/getRandomChunk/getOrLoadChunk from the neighbouring slots
// (26.70: vtable 0x13ee8198, slots 0x1049e78c / 0x10521400 / 0x1049ea78 / 0x105215b0). tools/find_chunksource_vtable.py repeats that
// analysis offline for a new library.
inline std::vector<std::string> chunkSourceSlot4Signatures() {
  return {
      "FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 09 3C 40 F9 ?? ?? ?? ?? 20 01 67 9E "
      "2B 37 8F 52 2A 30 40 69 EB C6 B3 72 00 58 20 0E 4A 01 0B 8B 8C 19 0A 8B "
      "00 38 30 2E 8C 09 4A 8B 8B 01 0B 8B 6A 01 0A CA 0D 00 26 1E BF 05 00 F1 "
      "?? ?? ?? ?? 2B 05 00 D1 4B 01 0B 8A ?? ?? ?? ?? 5F 01 09 EB EB 03 0A AA "
      "?? ?? ?? ?? 4B 09 C9 9A 6B A9 09 9B 0C 38 40 F9 8C 79 6B F8 ?? ?? ?? ?? "
      "93 01 40 F9 ?? ?? ?? ?? 2C 00 40 F9 BF 09 00 F1 ?? ?? ?? ?? 29 05 00 D1 "
      "?? ?? ?? ?? 6D 0A 40 F9 BF 01 0C EB ?? ?? ?? ?? 73 02 40 F9 ?? ?? ?? ?? "
      "6D 06 40 F9 BF 01 0A EB ?? ?? ?? ?? AD 01 09 8A BF 01 0B EB ?? ?? ?? ?? "
      "?? ?? ?? ?? 6D 0A 40 F9 BF 01 0C EB ?? ?? ?? ?? 73 02 40 F9 ?? ?? ?? ?? "
      "6D 06 40 F9 BF 01 0A EB ?? ?? ?? ?? BF 01 09 EB ?? ?? ?? ?? AE 09 C9 9A "
      "CD B5 09 9B BF 01 0B EB ?? ?? ?? ?? 1F 7D 00 A9 F4 4F 41 A9 FD 7B C2 A8 "
      "C0 03 5F D6 1F 7D 00 A9 60 12 40 F9 ?? ?? ?? ?? F4 03 08 AA ?? ?? ?? ?? "
      "80 06 00 F9 ?? ?? ?? ?? 69 0E 40 F9 E8 03 14 AA 89 02 00 F9 F4 4F 41 A9 "
      "FD 7B C2 A8 C0 03 5F D6 FF 83 01 D1 FD 7B 02 A9 F7 1B 00 F9 F6 57 04 A9 "
      "F4 4F 05 A9 FD 83 00 91 56 D0 3B D5 F4 03 00 AA F3 03 01 AA C8 16 40 F9 "
      "A8 83 1F F8 08 00 40 F9 09 11 40 F9 E8 23 00 91 20 01 3F D6 F7 D7 40 A9",
  };
}

}  // namespace fl::defaults
