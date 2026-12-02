# Ampere Lite 1.1.2 — LeviLauncher native mod (arm64-v8a)

Ampere Lite (a fork of Fluidium) is a `preload-native` mod for LeviLauncher/Preloader: aggressive culling plus
Distant-Horizons-style LOD for mobile TBDR GPUs. One Mod Menu module per optimisation family; everything is also in `config/config.json`.

> Not to be confused with **Ampere**, the separate closed-source rendering engine (`libampere.so`). This mod uses the `amperelite.*` ids and `libamperelite.so` so the two never clash.

## Credits
- **dip-playzzz**: AmpereLite 1.1.0 (rename, Minecraft 1.26.66 update, Dimensity 6300 / Mali profile, repo and CI)
- **Craftandoof**: original creator of Fluidium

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
- 26.66: only the resolution signature is verified (unique match). Its struct layout (`obj+0x10`, `obj+0x90`) is not re-checked on 26.66.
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
1. Find the 26.66 camera and chunk-load functions; fill `GameBridgeDefaults.hpp`.
2. Measure on a Dimensity 6300 and tune the Mali caps.
3. Port self-contained modules to Rust behind a C ABI (cache, LOD mesh builder, job system), keeping a thin C++ shim for the Preloader hooks.
