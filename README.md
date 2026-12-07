# Frame Stabilizer 1.0.0 — experimental frame generation (LeviLauncher native mod, arm64-v8a)

After every real frame, Frame Stabilizer presents **one extra frame**: the same image, moved a fraction of the way along the camera motion
it measured, timestamped for the middle of the frame interval. It extrapolates, so it never holds a real frame back and adds **no input latency**.
It is written from scratch (the old `_previous_attempt/` folder is unused reference material and is not built).

## How it works
1. Hooks `eglSwapBuffers`. When generation is allowed, the finished frame is copied on the GPU, then shrunk to an 80x45 thumbnail that is read back
   asynchronously (ring of 3 pixel buffers, no GPU stall).
2. A CPU estimator finds the global motion between consecutive thumbnails (block search plus sub-pixel refinement) and marks cells that stay
   still while the scene moves as HUD / touch controls (they are not warped). Tested on the host: `tests/motion_test.cpp`.
3. The real frame is swapped first. Then the copy is drawn warped by `strength * phase * motion` into the new back buffer and swapped with
   `eglPresentationTimeANDROID` set to the middle of the interval.
4. All GL state it touches is saved and restored (the game caches GL state).

## When it is active
Only while `minBaseFps <= real fps` and `real fps * 2 <= display Hz` (Hz detected from Choreographer vsync, or set `maxOutputFps`).
Static scenes, unreliable motion (sky, very fast turns) and teleports produce no extra frame. If the real frame time grows more than 30%
after enabling, it backs off for 20 s. Any GL error storm or resource failure disables it for the session.

## Honest status
- **Never run on a device by its author (no Android toolchain was available).** The estimator is unit-tested; the GL / EGL / timing path is not.
  Expect to iterate. Turn on `Statistics in log` and send the log lines to find out what happened.
- It is image-based and extrapolated: fast turns, entities and parallax show artefacts; pure sideways strafing is not modelled. It cannot make the game itself faster.
- Whether Android honours the timestamp (so the extra frame really appears mid-interval) depends on the device and driver. If real fps drops after enabling, the back-off will say so in the log.
- Do not run it together with Ampere Lite until they have been tested together: both hook `eglSwapBuffers`.

## What to look for in the log (search "framestabilizer")
- `eglSwapBuffers hooked; ... eglPresentationTimeANDROID=true` – the hook and timing call exist.
- `resources ready: WxH` – the GL objects were created.
- `generation on (real fps X -> up to Y presented, display Z Hz)` – it is running.
- With `debugLog`: `real .. fps | presented .. fps | generated n/m frames | overhead .. ms/frame`. "presented" should be about 2x "real" while it is on.
- `backing off` / `generation paused` / `disabled` lines say why it stopped.

## Build
CI (`.github/workflows/build.yml`) builds with NDK r28c against `LiteLDev/preloader-android` and produces `FrameStabilizer-<version>.levipack`.
Host test: `g++ -O2 -std=c++20 -I src src/Motion.cpp tests/motion_test.cpp -o /tmp/motion_test && /tmp/motion_test`
