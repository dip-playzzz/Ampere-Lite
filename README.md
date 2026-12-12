# Ampere Lite 1.3.0 — LeviLauncher native mod (arm64-v8a)

Ampere Lite (a fork of Fluidium) is a `preload-native` mod for LeviLauncher/Preloader: aggressive culling plus
Distant-Horizons-style LOD for mobile TBDR GPUs. One Mod Menu module per optimisation family; everything is also in `config/config.json`.

> Not to be confused with **Ampere**, the separate closed-source rendering engine (`libampere.so`). This mod uses the `amperelite.*` ids and `libamperelite.so` so the two never clash.

## Credits
- **dip-playzzz**: AmpereLite 1.1.0 (rename, Minecraft 1.26.66 update, Dimensity 6300 / Mali profile, repo and CI)
- **Craftandoof**: original creator of Fluidium

## 1.3.0: Chunk pre-generation (ported from LeviLOD)
New Mod Menu module **Chunk Pre-generation** (off by default; config section `chunkPregen`: `enabled`, `speed` 0-5, `radiusChunks` 8-96).
It asks the game's own `MainChunkSource` to generate chunks far outside the view, waits until each chunk is fully generated, reads the top
block of every column and feeds the result to the LOD cache as **real** terrain (replacing provisional Distant Generation columns).
**The chunks are generated and saved by the game, so they become part of the world on disk.** Pause it (speed 0) or turn it off to stop.

Ported from LeviLOD's `probe.h` / `lodinject.h`, and reworked:
- **No hard-coded addresses.** The LeviLOD generator only worked on 1.26.66.1 (fixed RVAs; anything else logged "different version" and did
  nothing). Here one unique signature (`getExistingChunk`, vtable slot 4) is enough: the vtable is found in the library's data at run time and
  destructor / shutdown / `getRandomChunk` / `getOrLoadChunk` are read from the neighbouring slots; the uniform sub-chunk storage vtable is found
  by its two tiny methods. On 26.70 all of this was checked against the real library (`tools/find_chunksource_vtable.py <libminecraftpe.so>`
  repeats it offline: vtable `0x13ee8198`, uniform-storage vtable `0x13ee8a60`).
- **Struct offsets are calibrated, not trusted.** In 26.70 the `LevelChunk` sub-chunk vector moved from `+0x180` to `+0x1C8` (state `+0xB8`,
  position `+0x50` and the 11 = ready state were re-checked by disassembly). The first ready chunk is used to find the sub-chunk vector, the
  storage pointer inside a sub-chunk and the block -> name offsets; it must find the literal `minecraft:air` or the feature switches itself off
  with a log line instead of writing garbage.
- **Real coordinates, no alignment.** LeviLOD had to guess how its LOD map lined up with the world (a vote over many chunks). Ampere's LOD
  cache already uses world chunk coordinates, so that whole step is gone.
- **Overworld only.** Only chunks with min Y = -64 are delivered; Nether/End chunks can never enter the overworld cache. The engine follows the
  game when it switches chunk source (dimension change) instead of staying tied to the first source it saw.

Bugs found in LeviLOD's generator and fixed in the port:
1. Fixed RVAs: wrong on every build but 1.26.66.1 (generator silently off).
2. `LevelChunk` offsets unverified on newer builds (`+0x180` is `+0x1C8` in 26.70).
3. Every sub-chunk storage had to be readable for 0x1000 bytes. A small object (uniform air/stone, ~0x40 bytes) near the end of a mapped page
   failed that test and the whole sub-chunk was treated as unreadable. Reads now fall back down to 16 bytes (caught by the new host tests).
4. Palette read capped at 64 entries: indices >= 64 (8-bit palettes) were turned into an unknown solid block.
5. The generator stayed tied to the first `MainChunkSource` ever seen, so after a dimension change it kept feeding chunks of the wrong dimension.
6. Unbounded queue of generated chunks when the LOD thread was not draining it, and a debug dump (`levilod_gen.txt`, ~2 KB per chunk) written to the
   Download folder on every run (dropped; logging goes through the normal mod log).
7. Palette-bit detection relied only on "looks like a heap pointer"; it now also checks the entry count stored after the palette.
The host tests build a fake game (chunks, storages, blocks, a chunk source with a generation state machine) and cover the decoder, both layouts
(default and shifted), the whole engine, pause, wrong dimension, dimension switch, destructor-without-shutdown and calibration failure.
**Not verified on a device**: nothing here was run inside the game. The block-name and storage offsets are found at run time, so if they differ the
log says `pregen: could not calibrate ...` and the module stays off.

## 1.2.3: Minecraft 26.70
- **Targets 1.26.70.** The `DynamicResolutionController::update` signature was scanned against `libminecraftpe` 26.70 (arm64-v8a): it matches
  **exactly once** (file offset `0x11816800`), so no pattern change was needed. The struct layout the hook uses (`obj+0x10` flag, scale at
  `obj+0x90` when set, otherwise `obj+0x00`) was re-verified by disassembling the function that follows it. No C++ logic changed.
- New `tools/sigscan.py <libminecraftpe.so> "<hex pattern with ??>"`: prints every match offset, for re-checking signatures on the next game update.
- **Bug-fix review** (host tests: 555 checks / 1 failure before, 608 / 0 after):
  - **GL state:** LOD and entity index buffers were created/uploaded while the *game's* VAO was bound, replacing the game's index buffer. They now use the mod's own VAO. One-time GL init also ran outside the state guard; it is guarded now. `StateGuard` also restores texture units 0-5, cull mode and front face.
  - **LOD colours:** the 5-6-5 colour key overlapped (green bit 10 = blue bit 0) and green was read back with 5 bits, so LOD0 colours were wrong.
  - **HZB:** the occlusion test used the *current* camera against a pyramid built up to N frames earlier (false occlusion while turning); it now uses the build-time view-projection plus the camera delta. Odd-sized depth buffers lost their last row/column in coarser mips.
  - **Hooks:** disable then enable chained a second trampoline onto our own detour (infinite recursion) and left the DRC hook off; hooks are now installed once. Disable could free the renderer while the render thread was inside it; hooks now pin it and `uninstall()` waits. An ambiguous DRC signature match is no longer hooked. `sniffGlMatrices` / `applyDynamicResolution` menu toggles now take effect without a restart.
  - **Camera sniffer:** the last rigid matrix uploaded (often a model matrix) was taken as the view; now the matrix uploaded most often per frame wins and identity is ignored. Scene size comes from the tracked FBO viewport, not whatever viewport is set at invalidate time.
  - **Smaller:** occlusion-query group hash overflowed signed ints and readiness probed group 0; prefetch velocity used a wrong dt; offline CPU cores were chosen as "little" cores; empty LOD columns were rebuilt every frame; the missing-column map grew unbounded; a GCC -O2 miscompare in the thermal cap lookup.
  - **Disable frees VRAM:** GL objects used to be deleted from the thread that disables the mod, which has no GL context, so the LOD pool leaked until the game exited. `disable()` now asks the renderer to release on the render thread (at the next swap, hooks still live), waits up to 1.5 s, then removes the hooks. If the game is not rendering (backgrounded) it logs a warning and skips the deletes instead of calling GL without a context.
- Camera and chunk-load signatures are still pending (see Roadmap); the GL matrix sniffer and Distant Generation remain the feeds.

## What's new in 1.1.0
- Renamed Fluidium → Ampere Lite (`libamperelite.so`, menu ids `amperelite.*`). Old Fluidium configs are **not** picked up.
- **Minecraft 1.26.66**: the `DynamicResolutionController::update` signature (from RenderScale-Bedrock, made on 1.26.52) matches
  `libminecraftpe.so` 1.26.66.01_RC0 **exactly once** (file offset `0x11931088`), found by a byte scan. Camera and chunk-load signatures
  are still **not** found (see below).
- **Dimensity 6300 / Mali-G57 profile** (`general.deviceProfile`, on by default). The GPU is read from `GL_RENDERER`; for Mali-G-series up to G68
  the mod applies *clamp-only* caps (it never raises a value you lowered):

| Setting | Cap |
|---|---|
| `lod.vramPoolMB` / `lod.cacheMemoryMB` | 192 / 48 MB |
| `lod.distanceChunks` / `lod.levelCount` | 32 / 3 |
| `speculative.cacheMemoryMB` / `textures.svtPoolMB` | 16 / 16 MB |
| `culling.hzbIntervalFrames`, `temporalMaxReuseFrames` | at least 3 |
| depth prepass, predictive Early-Z, meshlet culling | off |
| `entities.distanceBlocks`, `prefetch.maxChunksPerFrame` | 64, 4 |
| `adaptive.minResolutionScale` / `minLodScale` | 0.5 / 0.35 |
| thermal curve (`power.strictThermal`) | backs off one step earlier; pauses LOD jobs at MODERATE |

  Turn the profile off with `general.deviceProfile = false`.

## 1.1.2: do-no-harm optimisation
- **Work gate.** Previously the mod initialised its GPU resources (a pool of up to 192 MB, compute programs) and ran a GL state save, a depth copy and queries on every frame even when it had nothing to draw. Now it does nothing until it has LOD data: either Distant Generation is on, or the chunk hook has delivered chunks. The idle path costs a few CPU instructions and allocates nothing.
- **Mali profile:** HZB depth copy and occlusion queries are off (a depth copy forces the tile depth buffer to memory on a tile-based GPU).
- **Diagnostics:** with `general.debugOverlay` on, the log line shows `ACTIVE` or `idle`, `work` (CPU ms per frame spent in the mod's scene-end pass) and `chunkEvents`. A one-time "idle: no LOD data" message appears after 600 frames.
- **What really changes the game's frame rate:** only dynamic resolution (needs Video > Upscaling on). The mod does not intercept the game's own draw calls, so it cannot make vanilla rendering cheaper.

## Honest status
- **Not built or tested on a device by this revision.** The release binary must be built by CI (or locally with the NDK). Nothing here was run on a phone.
- 26.70: the resolution signature is verified (unique match) and its struct layout (`obj+0x10`, `obj+0x90`) was re-checked by disassembly. Nothing was run on a device.
- `cameraSignatures`, `chunkLoadedSignatures` and their offsets are still pending: they need a disassembler on the stripped `libminecraftpe.so`.
  Until then, the signature-free GL matrix sniffer provides the camera and Distant Generation feeds the LOD.
- The Dimensity 6300 caps are conservative estimates for a 2-core Mali-G57, not measured numbers. Tune them from your own frame-time logs.
- Rendering uses OpenGL ES 3.1 (compute + `glDrawElementsIndirect`). No Vulkan backend.

## Build
CI (`.github/workflows/build.yml`) builds with NDK r28c and packages `AmpereLite-<version>.levipack` as a workflow artifact.
Before the first run, set the repository variable `PRELOADER_REPO` (the Preloader SDK repo, `owner/name`) and, if private, the secret `PRELOADER_TOKEN`.

Local:
```
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_shared -DPRELOADER_ANDROID_ROOT=/path/to/preloader-android
cmake --build build && tools/package.sh build/libamperelite.so
```
Host test (no dependencies): `g++ -std=c++20 -I src tests/device_profile_test.cpp -o /tmp/dp && /tmp/dp`

## Roadmap
1. Find the 26.70 camera and chunk-load functions; fill `GameBridgeDefaults.hpp`.
2. Measure on a Dimensity 6300 and tune the Mali caps.
3. Port self-contained modules to Rust behind a C ABI (cache, LOD mesh builder, job system), keeping a thin C++ shim for the Preloader hooks.
