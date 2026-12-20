# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
# Build with the official Android NDK (r28c or newer, as recommended by the LeviLauncher devs). CI does this, see .github/workflows/build.yml.
#   cmake -S . -B build-ndk -G Ninja -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK/build/cmake/android.toolchain.cmake \
#         -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_shared \
#         -DPRELOADER_ANDROID_ROOT=/path/to/preloader-android
cmake_minimum_required(VERSION 3.22)
project(amperelite LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(PRELOADER_ANDROID_ROOT "" CACHE PATH "preloader-android checkout")
include(FetchContent)
foreach(dep IN ITEMS
    "nlohmann_json|https://github.com/nlohmann/json.git|v3.11.3" "boost_pfr|https://github.com/boostorg/pfr.git|boost-1.88.0"
    "magic_enum|https://github.com/Neargye/magic_enum.git|v0.9.7" "fmt|https://github.com/fmtlib/fmt.git|11.2.0")
  string(REPLACE "|" ";" p "${dep}")
  list(GET p 0 n)
  list(GET p 1 u)
  list(GET p 2 t)
  FetchContent_Declare(${n} GIT_REPOSITORY ${u} GIT_TAG ${t})
  list(APPEND deps ${n})
endforeach()
set(FMT_DOC OFF CACHE BOOL "" FORCE)
set(FMT_TEST OFF CACHE BOOL "" FORCE)
set(FMT_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(${deps})
file(GLOB FL_SRC src/*.cpp)
add_library(amperelite SHARED ${FL_SRC} third_party/lz4.c third_party/lz4hc.c)
target_include_directories(amperelite PRIVATE src third_party/gles ${PRELOADER_ANDROID_ROOT}/include)
target_link_libraries(amperelite PRIVATE nlohmann_json::nlohmann_json Boost::pfr magic_enum::magic_enum fmt::fmt log)
target_compile_options(amperelite PRIVATE -fvisibility=hidden -fvisibility-inlines-hidden)
target_link_options(amperelite PRIVATE -Wl,--unresolved-symbols=ignore-all -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/tools/exports.map -Wl,-z,max-page-size=16384)
# libpreloader.so is provided by LeviLauncher at runtime. Link an EMPTY stub with the same soname so the dynamic linker records
# DT_NEEDED libpreloader.so (without it the pl:: symbols are not resolved when the launcher loads the mod).
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/stubs)
file(WRITE ${CMAKE_BINARY_DIR}/stubs/preloader_stub.c "int amperelite_preloader_stub;\n")
add_library(preloader_stub SHARED ${CMAKE_BINARY_DIR}/stubs/preloader_stub.c)
set_target_properties(preloader_stub PROPERTIES OUTPUT_NAME preloader LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/stubs)
target_link_libraries(amperelite PRIVATE -Wl,--no-as-needed preloader_stub -Wl,--as-needed)
