#pragma once
// Frame Stabilizer configuration (reflected by pl::config, so every field must stay a plain aggregate member).
namespace fstab {

struct GeneralConfig {
  bool enabled = true;
  bool debugLog = false;            // periodic statistics in the log (real/presented fps, overhead, motion)
};

struct GenConfig {
  float strength = 0.9f;            // fraction of the estimated motion that is applied to the extra frame (0.3 - 1.0)
  float smoothing = 0.5f;           // temporal smoothing of the motion estimate (0 = raw, 0.9 = very smooth)
  float phase = 0.5f;               // where inside the frame interval the extra frame is shown (0.3 - 0.7)
  int minBaseFps = 20;              // below this real fps the extra frame is not generated
  int maxOutputFps = 0;             // your screen's refresh rate in Hz, 0 = detect automatically; extra frames only when real fps * 2 fits under it
  bool hudProtect = true;           // keep HUD / touch controls (static while the scene moves) from sliding with the picture
};

// Each switch enables one independent fix, so they can be A/B tested one at a time (all on by default).
struct AdvancedConfig {
  bool sharpWarp = true;        // integer-pixel copy of the real frame (no resampling blur, mirrored edges) instead of bilinear sampling
  bool lateFrameSkip = true;    // skip the extra frame when its presentation deadline cannot be met; time is taken after the real swap
  bool strictMotion = true;     // generate only when two consecutive estimates agree and the motion is small enough to model
  bool fenceReadback = true;    // GL fences: only consume finished read-backs (never blocks) and track their age
  bool stableMask = true;       // HUD mask must persist for several frames and be spatially coherent
};

struct FrameStabilizerConfig {
  int version = 1;
  GeneralConfig general;
  GenConfig gen;
  AdvancedConfig advanced;
};

}  // namespace fstab
