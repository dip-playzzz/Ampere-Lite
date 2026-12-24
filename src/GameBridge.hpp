// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// Hook layer: EGL/GLES interception (version independent) and the optional signature-driven camera/chunk hooks
// (need per-version signatures + struct offsets in config.gameBridge; unconfigured hooks stay passive).
#include "Config.hpp"
#include "AmpereLiteRenderer.hpp"

namespace fl {

class GameBridge {
 public:
  static GameBridge& instance();
  bool install(AmpereLiteRenderer* renderer, const AmpereLiteConfig& cfg);   // idempotent
  void uninstall();
  void applyRuntimeConfig(const GameBridgeConfig& c);   // sniffGlMatrices / applyDynamicResolution take effect immediately
  bool glHooksInstalled() const { return mGlHooks; }
  bool cameraHooked() const { return mCamera; }
  bool chunkHooked() const { return mChunk; }
  bool sniffingMatrices() const { return mSniff; }
  void noteSignatureHooks(bool camera, bool chunk);
  AmpereLiteRenderer* renderer() const { return mRenderer; }
  const GameBridgeConfig& cfg() const { return mCfg; }
 private:
  AmpereLiteRenderer* mRenderer = nullptr; GameBridgeConfig mCfg; bool mGlHooks = false, mCamera = false, mChunk = false, mSniff = false;
};

}  // namespace fl
