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

struct FrameStabilizerConfig {
  int version = 1;
  GeneralConfig general;
  GenConfig gen;
};

}  // namespace fstab
