# Ampere Lite 1.4.2 — LeviLauncher native mod (arm64-v8a)

Ampere Lite (a fork of Fluidium) is a `preload-native` mod for LeviLauncher/Preloader: aggressive culling plus
Distant-Horizons-style LOD for mobile TBDR GPUs. One Mod Menu module per optimisation family; everything is also in `config/config.json`.

> Not to be confused with **Ampere**, the separate closed-source rendering engine (`libampere.so`). This mod uses the `amperelite.*` ids and `libamperelite.so` so the two never clash.

## Releasing (LeviMC Resources)
Follows the LeviMC Android publishing tutorial. `lip.toml` describes the listing; CI builds `AmpereLite.mcmod` (the catalog file, same name on every release)
and `AmpereLite-<version>.levipack` (manual import, identical contents) and attaches both to the GitHub Release.
1. `python3 tools/bump_version.py X.Y.Z` (updates `package/manifest.json`, `lip.toml` and the tag-pinned logo URL), commit, push.
2. Publish a release with tag `vX.Y.Z` (target = the branch with these files). CI fails early if the tag, `lip.toml` and the manifest disagree
   (`tools/verify_release.py meta`), and checks the archive layout, the ARM64 ELF and the file name after packaging (`tools/verify_release.py package`).
3. First release only: add `dip-playzzz/Ampere-Lite` to `content/mods/repos.txt` in LiteLDev/liteldev.github.io with a pull request. Later releases need no PR.
`LICENSE` (GPL-3.0) and `NOTICE.md` must be present; the release build also refuses to publish while `NOTICE.md` still carries the "MAINTAINER ACTION REQUIRED" marker (see License).

## License
Ampere Lite is licensed under the **GNU General Public License v3.0 only** (`GPL-3.0-only`): see `LICENSE`. Copyright, provenance and third-party components are listed in `NOTICE.md`.
Source files carry an SPDX header (`tools/add_spdx.py` adds it, `--check` verifies it). Contributions are accepted under the same licence.
Ampere Lite began as a fork of Fluidium 1.0.1 by Craftandoof, which was published without a licence; `NOTICE.md` has a marker that must be resolved (Craftandoof's permission recorded) before a release can be published.

## Credits
- **dip-playzzz**: AmpereLite 1.1.0 (rename, Minecraft 1.26.66 update, Dimensity 6300 / Mali profile, repo and CI)
- **Craftandoof**: original creator of Fluidium

## 1.4.2: maintenance tools
Static analysis only; nothing here runs the game. No mod code changed in this release.

- `tools/check_game_update.py [--catalog X] libminecraftpe.so` checks the resolution-hook pattern and function structure; with a function catalog of the same build (`--catalog` zip or folder) it also
  refuses a catalog for another build (GNU build ids must match) and confirms the match is a real function start. `tools/make_signature.py LIB RVA [--auto] [--also LIB2 ...]` builds a
  version-tolerant pattern from a function address (branch targets, page addresses and the like are wildcarded, struct offsets kept exact) and reports its match count in other builds.
  Check on the real builds: a 32-byte pattern generated from the 26.71 function matches exactly once in 26.71, 26.70 and 26.66, at the same three addresses as the mod's 192-byte pattern
  (`0x1183cab4`, `0x11816800`, `0x11931088`). That is evidence the same function is hooked on all three, not proof it is the right one. Tests: `tests/tools_test.py` (run in CI).

## 1.4.1: PowerVR support, and a scene-end bug in the Mali profile
- **PowerVR device profiles.** `GpuInfo.hpp` identifies the GPU from `GL_RENDERER` / `GL_VENDOR` (pure string logic, unit-tested). Classes: `powervr-low` (Rogue Series 5-9: GE8320, GE8322, GM9446, GX6250, G6430 ...),
  `powervr-mid` (B-Series BXE / BXM, or a PowerVR whose family could not be read). BXS, C-Series (CXT) and D-Series (DXT) are strong GPUs and get no caps, like Adreno and newer Mali.
  Caps are clamp-only (they never raise a value you lowered). They switch off the depth copy (HZB), occlusion queries, depth prepass and compute meshlet culling, shrink the memory pools and LOD range, and (powervr-low) use the strict thermal curve and a 1.5 ms own-CPU budget.
  The PowerVR numbers are starting points, not measurements: no PowerVR device has run this build.
- **GPU report line.** At start-up the log gets one `GPU report: ...` line: GL version, vendor, renderer, detected GPU and model, compute / ASTC / PVRTC / sparse / multi-draw support and the compute limits. Paste it when a GPU needs support.
- **Bug fixed (affected the Mali profile since 1.1.2).** The scene-end pass (LOD, HZB, culling, prepass) is triggered by the early-Z hook, which was enabled only by `prepass.predictiveEarlyZ || culling.hzb`.
  The Mali profile switched off both, so on Mali the scene-end pass never ran: LOD stayed dead even with Distant Generation on. The trigger is now on whenever LOD is enabled (`sceneEndDetectionWanted`), the profiles no longer touch `predictiveEarlyZ`, and a regression test covers every profile.
  If you noticed a big FPS gain on Mali from 1.1.2 on, part of it may have come from this pass being silently off; with the fix it runs again whenever it has LOD data (Distant Generation, or chunk events), still gated off when idle.
- Menu label is now "Auto device profile (Mali / PowerVR caps)".

## 1.3.2: new logo
Minimal monochrome mark: a solid bolt (the ampere) inside a thin outline ring (the "Lite" version). `package/icon.png` is the icon the launcher shows (256x256);
`assets/icon.png` (256x256) is the website / catalog logo and `assets/icon.svg` is the editable source (white on #0d0d0d, no gradients).

## 1.3.1: Minecraft 1.26.71
- Targets 1.26.71.01_RC0. The default resolution-hook pattern needed **no change**: it matches exactly once on 26.66, 26.70 and 26.71 (`0x11931088`, `0x11816800`, `0x1183cab4`),
  and the function that follows it keeps the layout `hkDrc` reads (u8 at obj+0x10, scale doubles at obj+0x90 / obj+0x00) at identical instruction positions.
  Static analysis only; not run on a device.
- New `tools/check_game_update.py <libminecraftpe.so> ...`: one command that prints the game version, the pattern match count and the structure check, with a PASS / CHECK / FAIL verdict.
  Run it on every new game build before changing anything.
- Still not found for any build: the camera and chunk-load signatures (the mod falls back to matrix sniffing).

## 1.3.0: review fixes and new features
Full code review of 1.2.3 (hook layer, renderer, GL glue, JNI monitors, cache, sniffer). The host suite grew from 608 to 754 checks and still runs
under AddressSanitizer + UBSan. The GL / hook / `Main.cpp` changes cannot be exercised on a host; they were syntax-checked and need a device run.

**Bugs fixed**
- **LOD disk cache was only written when the world closed, and its memory budget was never enforced.** `flush()` was called only from `close()` and `trim()` was never
  called. A phone usually kills a backgrounded game instead of closing it, so a whole session of LOD data was lost, and RAM grew without bound.
  Now one lowest-priority background job flushes dirty regions and trims clean ones over budget every ~15 s (new test).
- **The game's leftover GL state affected the mod's own drawing.** Blend, scissor, stencil, polygon offset and alpha-to-coverage were never cleared before the LOD passes,
  so LOD terrain could be blended, clipped or stencil-rejected. `StateGuard::neutralizeDrawState()` clears them (and unbinds sampler objects on the mod's texture units).
- **`StateGuard` did not restore everything the mod touches:** the READ framebuffer binding (it was reset to the draw one), sampler bindings, shader-storage buffer
  bindings 0-3, image units 0-1, the indirect-draw buffer, stencil test and alpha-to-coverage. All saved and restored now.
- **Menu callback vs `disable()` race:** the renderer was a `unique_ptr` that `disable()` destroyed while a Mod Menu callback could still be using it. Now shared and mutex-guarded.
- **Starting disabled and enabling at runtime never installed the hooks** until a restart. `commit()` now installs them (idempotent).
- **Matrix sniffer cost:** every 4-byte step of a buffer upload copied 64 bytes before the cheap rejection test (up to ~1 MB of memcpy per 64 KB upload on the render thread). The test now reads three floats in place; results are identical (new equivalence test).
- `mHaveCamera` was a plain bool shared between the game thread (camera hook) and the render thread: now atomic.
- World folder detection could throw out of `directory_iterator` on an I/O or permission error: now caught.

**New features**
- **Presets** (`general.preset`, Mod Menu slider 0-3): 1 battery saver (30 fps target, shorter LOD, no prepass/queries, Distant Generation off), 2 balanced (60 fps), 3 smooth (90 fps).
  Selecting one sets a group of tuning values once; on/off switches, hooks and paths are never touched, and you can fine-tune afterwards. 0 = custom (no change).
- **Target FPS** (`adaptive.targetFps`): set 30 / 45 / 60 / 90 instead of a frame time in ms (0 keeps `targetFrameMs`). The resolution scaler aims at this.
- **Own CPU budget** (`general.workBudgetMs`, default 2.5 ms, 0 = off): if the mod's scene-end pass keeps costing more than the budget for ~1.5 s, it lowers its own LOD /
  entity / cache work (never the game's render resolution) and raises it again slowly. Logged as "work budget ...".

Not changed / still open: camera and chunk-load signatures (no camera hook; matrix sniffing is used), `hkChunk` reads game memory without a safe-read (only active if
chunk offsets are configured), and none of the above has been run on a device.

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
