// Frame Stabilizer - LeviLauncher / Preloader native mod entry point (frame generation).
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>

#include "ConfigSchema.hpp"
#include "FrameGen.hpp"

namespace {

pl::log::Logger* gLogger = nullptr;
void logSink(fstab::LogLevel lv, const char* m) {
  if (!gLogger) return;
  switch (lv) {
    case fstab::LogLevel::Debug: gLogger->debug("{}", m); break;
    case fstab::LogLevel::Info: gLogger->info("{}", m); break;
    case fstab::LogLevel::Warn: gLogger->warn("{}", m); break;
    default: gLogger->error("{}", m); break;
  }
}

enum class Kind { Toggle, SliderInt, SliderFloat };
struct Binding {
  const char* key; const char* label; Kind kind; std::string minV, maxV;
  std::function<std::string(const fstab::FrameStabilizerConfig&)> get;
  std::function<void(fstab::FrameStabilizerConfig&, const std::string&)> set;
};
bool parseBool(const std::string& v, bool d) { if (v == "true" || v == "1") return true; if (v == "false" || v == "0") return false; return d; }
int parseInt(const std::string& v, int d) { char* e = nullptr; long x = std::strtol(v.c_str(), &e, 10); return e == v.c_str() ? d : int(x); }
float parseFloat(const std::string& v, float d) { char* e = nullptr; float x = std::strtof(v.c_str(), &e); return e == v.c_str() ? d : x; }
std::string fmtFloat(float f) { char b[32]; std::snprintf(b, sizeof(b), "%.3g", double(f)); return b; }

template <class S> Binding tBool(const char* key, const char* label, S fstab::FrameStabilizerConfig::*sec, bool S::*m) {
  return {key, label, Kind::Toggle, "", "", [=](const fstab::FrameStabilizerConfig& c) { return (c.*sec).*m ? "true" : "false"; },
          [=](fstab::FrameStabilizerConfig& c, const std::string& v) { (c.*sec).*m = parseBool(v, (c.*sec).*m); }};
}
template <class S> Binding tInt(const char* key, const char* label, S fstab::FrameStabilizerConfig::*sec, int S::*m, int lo, int hi) {
  return {key, label, Kind::SliderInt, std::to_string(lo), std::to_string(hi), [=](const fstab::FrameStabilizerConfig& c) { return std::to_string((c.*sec).*m); },
          [=](fstab::FrameStabilizerConfig& c, const std::string& v) { (c.*sec).*m = std::clamp(parseInt(v, (c.*sec).*m), lo, hi); }};
}
template <class S> Binding tFloat(const char* key, const char* label, S fstab::FrameStabilizerConfig::*sec, float S::*m, float lo, float hi) {
  return {key, label, Kind::SliderFloat, fmtFloat(lo), fmtFloat(hi), [=](const fstab::FrameStabilizerConfig& c) { return fmtFloat((c.*sec).*m); },
          [=](fstab::FrameStabilizerConfig& c, const std::string& v) { (c.*sec).*m = std::clamp(parseFloat(v, (c.*sec).*m), lo, hi); }};
}
const std::vector<Binding>& bindings() {
  static const std::vector<Binding> b = {
    tBool("debugLog", "Statistics in log", &fstab::FrameStabilizerConfig::general, &fstab::GeneralConfig::debugLog),
    tInt("maxOutputFps", "Screen refresh rate (Hz, 0 = auto)", &fstab::FrameStabilizerConfig::gen, &fstab::GenConfig::maxOutputFps, 0, 165),
    tInt("minBaseFps", "Minimum real FPS", &fstab::FrameStabilizerConfig::gen, &fstab::GenConfig::minBaseFps, 10, 60),
    tFloat("strength", "Motion strength", &fstab::FrameStabilizerConfig::gen, &fstab::GenConfig::strength, 0.3f, 1.0f),
    tFloat("smoothing", "Motion smoothing", &fstab::FrameStabilizerConfig::gen, &fstab::GenConfig::smoothing, 0.0f, 0.9f),
    tFloat("phase", "Extra-frame timing", &fstab::FrameStabilizerConfig::gen, &fstab::GenConfig::phase, 0.3f, 0.7f),
    tBool("hudProtect", "Keep HUD still", &fstab::FrameStabilizerConfig::gen, &fstab::GenConfig::hudProtect),
    tBool("sharpWarp", "Fix: sharp warp (no blur)", &fstab::FrameStabilizerConfig::advanced, &fstab::AdvancedConfig::sharpWarp),
    tBool("lateFrameSkip", "Fix: skip late extra frames", &fstab::FrameStabilizerConfig::advanced, &fstab::AdvancedConfig::lateFrameSkip),
    tBool("strictMotion", "Fix: strict motion check", &fstab::FrameStabilizerConfig::advanced, &fstab::AdvancedConfig::strictMotion),
    tBool("fenceReadback", "Fix: fenced read-back", &fstab::FrameStabilizerConfig::advanced, &fstab::AdvancedConfig::fenceReadback),
    tBool("stableMask", "Fix: stable HUD mask", &fstab::FrameStabilizerConfig::advanced, &fstab::AdvancedConfig::stableMask),
  };
  return b;
}
constexpr const char* kModuleId = "framestabilizer.main";

class FrameStabilizerMod {
 public:
  static FrameStabilizerMod& instance() { static FrameStabilizerMod m; return m; }
  FrameStabilizerMod() : mSelf(*ll::mod::NativeMod::current()) {}

  bool load() {
    gLogger = &mSelf.getLogger(); fstab::logSink() = &logSink;
    std::lock_guard<std::mutex> l(mMutex);
    mConfigFile.emplace();
    if (!mConfigFile->load()) { FSTAB_LOGE("failed to load config"); mConfigFile.reset(); return false; }
    normalize(mConfigFile->value());
    mConfigFile->save();
    FSTAB_LOGI("Frame Stabilizer {} loaded, config {}", mSelf.getVersion(), mConfigFile->configPath().string());
    return true;
  }

  bool enable() {
    fstab::FrameStabilizerConfig cfg = snapshot();
    fstab::FrameGen::instance().setConfig(cfg);
    const bool hooked = fstab::FrameGen::instance().install();
    fstab::FrameGen::instance().setActive(cfg.general.enabled);
    FSTAB_LOGI("frame generation hook: {}", hooked ? "installed" : "FAILED");
    return registerMenu(cfg);
  }

  bool disable() {
    unregisterMenu();
    fstab::FrameGen::instance().setActive(false);     // the detour stays installed but passes every swap straight through
    return true;
  }

  bool unload() {
    unregisterMenu();
    fstab::FrameGen::instance().shutdown();
    std::lock_guard<std::mutex> l(mMutex); mConfigFile.reset(); return true;
  }

 private:
  ll::mod::NativeMod& mSelf; std::mutex mMutex; std::optional<pl::config::ConfigFile<fstab::FrameStabilizerConfig>> mConfigFile;

  static void normalize(fstab::FrameStabilizerConfig& c) {
    fstab::FrameStabilizerConfig d; c.version = d.version;
    c.gen.strength = std::clamp(c.gen.strength, 0.3f, 1.0f);
    c.gen.smoothing = std::clamp(c.gen.smoothing, 0.0f, 0.9f);
    c.gen.phase = std::clamp(c.gen.phase, 0.3f, 0.7f);
    c.gen.minBaseFps = std::clamp(c.gen.minBaseFps, 10, 60);
    c.gen.maxOutputFps = c.gen.maxOutputFps == 0 ? 0 : std::clamp(c.gen.maxOutputFps, 60, 165);
  }

  fstab::FrameStabilizerConfig snapshot() { std::lock_guard<std::mutex> l(mMutex); if (!mConfigFile) return {}; auto c = mConfigFile->value(); normalize(c); return c; }

  void commit(const std::function<void(fstab::FrameStabilizerConfig&)>& edit) {
    fstab::FrameStabilizerConfig copy;
    { std::lock_guard<std::mutex> l(mMutex);
      if (!mConfigFile) return;
      edit(mConfigFile->value()); normalize(mConfigFile->value()); mConfigFile->save(); copy = mConfigFile->value(); }
    fstab::FrameGen::instance().setConfig(copy);          // applies on the next frame
    fstab::FrameGen::instance().setActive(copy.general.enabled);
  }

  bool registerMenu(const fstab::FrameStabilizerConfig& cfg) {
    pl::modmenu::ModuleBuilder b(kModuleId, "Frame Stabilizer");
    b.modId(mSelf.getId()).description("Experimental frame generation: one extra motion-warped frame between real frames.").defaultEnabled(cfg.general.enabled);
    for (const auto& e : bindings()) {
      auto type = e.kind == Kind::Toggle ? pl::modmenu::ConfigType::Toggle
                : e.kind == Kind::SliderInt ? pl::modmenu::ConfigType::SliderInt : pl::modmenu::ConfigType::SliderFloat;
      b.config(e.key, e.label, type, e.get(cfg), e.minV, e.maxV);
    }
    b.onToggle([this](std::string_view, bool on) { commit([&](fstab::FrameStabilizerConfig& c) { c.general.enabled = on; }); });
    b.onConfigChanged([this](std::string_view, std::string_view key, std::string_view value) {
      std::string v(value);
      for (const auto& e : bindings()) if (key == e.key) { commit([&](fstab::FrameStabilizerConfig& c) { e.set(c, v); }); return; }
    });
    const bool ok = b.registerModule();
    if (ok) FSTAB_LOGI("registered Mod Menu module {}", kModuleId); else FSTAB_LOGE("failed to register the Mod Menu module");
    return ok;
  }
  void unregisterMenu() { pl::modmenu::unregisterModule(kModuleId); }
};

}  // namespace

PL_REGISTER_MOD(FrameStabilizerMod, FrameStabilizerMod::instance())
