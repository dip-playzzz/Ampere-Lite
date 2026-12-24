# Ampere Lite actor-culling reusable patch

## What is included

This package changes only:

- `src/EntityVisibilityTester.hpp`
- `src/EntityVisibilityTester.cpp`
- `tests/host_tests.cpp`

It adds opt-in LeviBoost-style actor preprocessing to the existing entity tester:

- distance-only culling still works when `visibilityTester` is false;
- behind-camera culling is conservative: the complete AABB bounding sphere must be behind the camera plane;
- player protection requires an opaque actor handle, a classifier, **and** `playerClassifierValidated=true`;
- missing/unvalidated classifiers, C++ classifier exceptions, and invalid AABB/camera data fail open (the entity is kept);
- the existing frustum, HZB, query, partial-visibility, LOD, and instancing paths remain in place.

**Important:** Ampere Lite 1.4.2 has no production entity-submit caller or native actor-render hook in this source tree. These reusable changes do not, by themselves, cull vanilla game actors. No native actor hook, VSync change, unrelated GL hook, or chunk-culling change is included.

The exact 26.71 library inspection strengthened the `ActorIsPlayer` signature evidence: `0xf5909e0` contains the `PlayerComponent` 32-bit FNV-1a hash `0xf95d258f` and returns a component-presence boolean. This is not enough to enable a native call: render ABI, caller contract, safe memory reads, and structure offsets still need device/build validation.

## Verification already performed

- Full host suite with ASan/UBSan: **773 checks, 0 failures**.
- The new tests exercise distance-only mode, conservative behind-camera rejection, plane-straddling boxes, missing/unvalidated classifiers, classifier failure, invalid data, and `InstancedEntityRenderer::submit`.
- `src/EntityVisibilityTester.cpp` passes a separate `-Wall -Wextra -Wpedantic` syntax check.
- The existing exact-library checker still passes for the unrelated dynamic-resolution structure check.
- **No Android NDK build and no physical-device runtime test has been performed.**

## Termux verification and patch application

Run these on the phone only after copying `actor-culling.patch` and the exact library into Termux storage. Do not download the full library directly through the Drive connector; the workspace reconstruction used three parts instead.

```sh
pkg update
pkg install coreutils patch git

# Expected SHA-256 for the reconstructed 26.71 library:
sha256sum ~/storage/downloads/libminecraftpe26.71.so
# Expected: 09179300af57e4948b505d7402b7ea0a07cc54b1af6b2911c039db7619f76b78

# If you have the gzip instead:
gzip -dc ~/storage/downloads/libminecraftpe.so.gz | sha256sum
# Expected: 09179300af57e4948b505d7402b7ea0a07cc54b1af6b2911c039db7619f76b78

# From the Ampere-Lite-1.4.2 source root:
patch -p1 < ~/storage/downloads/actor-culling.patch
```

To undo the patch:

```sh
patch -R -p1 < ~/storage/downloads/actor-culling.patch
```

The patch can also be applied on a computer from the source root with `patch -p1 < actor-culling.patch`.

## Android build and phone checklist

1. Confirm the library is exactly `1.26.71.01_RC0`, size `340,430,632` bytes, with GNU build ID `fe42af0577971740c92ff18cd32978ef4287d824` before doing any per-build native work.
2. Build the ARM64 mod with the Android NDK r28c or newer and the matching LeviLauncher/preloader headers. The host test command is not an Android build.
3. Do not publish while `NOTICE.md` still contains its `MAINTAINER ACTION REQUIRED` provenance marker.
4. For a local device test, first verify that existing LOD, frustum/HZB, queries, partial visibility, and instancing still behave as before.
5. Exercise the new path only through a caller that supplies the optional context fields. A behind-camera AABB that crosses the camera plane must be kept by the new conservative test; a wholly behind AABB may be rejected in distance-only mode.
6. Do not enable native actor culling until the exact-build function identity, ABI, safe reads, and offsets are validated on the device. A signature match alone is not authorization to call game functions.
7. If a native hook is added later, check logcat for crashes and hook-resolution failures and keep the fail-open path available.
