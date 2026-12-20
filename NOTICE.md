# Notice

**Ampere Lite** — Copyright (C) 2026 dip-playzzz and contributors.

This program is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License,
version 3 only (SPDX: `GPL-3.0-only`), as published by the Free Software Foundation. It is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the file `LICENSE`.

## Provenance
Ampere Lite began as a fork of **Fluidium 1.0.1** by **Craftandoof**. Fluidium was published without a licence file.

> **[MAINTAINER ACTION REQUIRED]** Record here Craftandoof's written permission to distribute the Fluidium-derived parts under GPL-3.0-only
> (who agreed, when, and where it can be checked), then delete this whole block. `tools/verify_release.py` makes the release build fail while this marker is present.

Everything added after the fork (device profile, work gate, presets, work-budget governor, GL state handling, cache maintenance, release tooling and the logo)
is by dip-playzzz.

## Third-party components
| Component | Licence | How it is used |
|---|---|---|
| LZ4 (Yann Collet) | BSD-2-Clause | `third_party/lz4*.c`, compiled into the mod |
| fmt | MIT | fetched by CMake, statically linked |
| nlohmann/json | MIT | fetched by CMake, statically linked |
| Boost.PFR | BSL-1.0 | fetched by CMake, header-only |
| magic_enum | MIT | fetched by CMake, header-only |
| Khronos OpenGL ES / EGL headers | Apache-2.0 / MIT (see each file header) | `third_party/gles`, compile time only |
| Android NDK libc++ | Apache-2.0 with LLVM exception | runtime library (`libc++_shared.so`) |
| LeviLauncher Preloader API (`LiteLDev/preloader-android` headers, `libpreloader.so`) | **[VERIFY]** check that repository's licence | compiled against; `libpreloader.so` is provided by the launcher at runtime |

Host-test helper headers in `shim/` are minimal stubs (`jni.h` was written for this project; `android/log.h` is a small API-compatible stub inherited from the fork) and are not part of the shipped mod.

## Contributing
Contributions are accepted under the same licence (GPL-3.0-only).
