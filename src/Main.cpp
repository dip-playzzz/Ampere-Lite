// AmpereLite - LeviLauncher / Preloader native mod entry point.
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>

#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>

#include "ConfigSchema.hpp"
#include "AmpereLiteRenderer.hpp"
#include "GameBridge.hpp"
#include "MenuBindings.hpp"

namespace {

pl::log::Logger* gLogger = nullptr;
void logSink(fl::LogLevel lv, const char* m) {
  if (!gLogger) return;
  switch (lv) {
    case fl::LogLevel::Debug: gLogger->debug("{}", m); break;
    case fl::LogLevel::Info: gLogger->info("{}", m); break;
    case fl::LogLevel::Warn: gLogger->warn("{}", m); break;
    default: gLogger->error("{}", m); break;
  }
}

class AmpereLiteMod {
 public:
  static AmpereLiteMod& instance() { static AmpereLiteMod m; return m; }
  AmpereLiteMod() : mSelf(*ll::mod::NativeMod::current()) {}

  bool load() {
    gLogger = &mSelf.getLogger(); fl::logSink() = &logSink;
    std::lock_guard<std::mutex> l(mMutex);
    mConfigFile.emplace();
    if (!mConfigFile->load()) { FL_LOGE("failed to load config"); mConfigFile.reset(); return false; }
    normalize(mConfigFile->value());
    mConfigFile->save();
    FL_LOGI("AmpereLite {} loaded, config {}", mSelf.getVersion(), mConfigFile->configPath().string());
    return true;
  }

  bool enable() {
    fl::AmpereLiteConfig cfg = snapshot();
    mRenderer = std::make_unique<fl::AmpereLiteRenderer>();
    mRenderer->init(mSelf.getJavaVM(), mSelf.getDataDir(), cfg);
    if (cfg.general.enabled) fl::GameBridge::instance().install(mRenderer.get(), cfg);
    return registerMenu(cfg);
  }

  bool disable() {
    unregisterMenu();
    // Hooks stay live until the render thread has freed the GL resources (needs its GL context), then they are removed.
    if (mRenderer) { mRenderer->requestGlRelease(); mRenderer->waitGlReleased(1500); }
    fl::GameBridge::instance().uninstall();
    if (mRenderer) { mRenderer->shutdown(); mRenderer.reset(); }
    return true;
  }

  bool unload() {
    unregisterMenu();
    std::lock_guard<std::mutex> l(mMutex); mConfigFile.reset(); return true;
  }

 private:
  ll::mod::NativeMod& mSelf; std::mutex mMutex; std::optional<pl::config::ConfigFile<fl::AmpereLiteConfig>> mConfigFile;
  std::unique_ptr<fl::AmpereLiteRenderer> mRenderer;

  static void normalize(fl::AmpereLiteConfig& c) {
    fl::AmpereLiteConfig d; c.version = d.version;
    c.lod.levelCount = std::clamp(c.lod.levelCount, 1, 4);
    c.lod.vramPoolMB = std::clamp(c.lod.vramPoolMB, 64, 1024);
    c.lod.distanceChunks = std::clamp(c.lod.distanceChunks, 8, 160);
    c.lod.vanillaDistanceChunks = std::clamp(c.lod.vanillaDistanceChunks, 2, 64);
    c.distantGeneration.maxMultiplier = std::clamp(c.distantGeneration.maxMultiplier, 1.f, 2.f);   // hard cap: 2x vanilla
    c.chunkPregen.speed = std::clamp(c.chunkPregen.speed, 0, 5);
    c.chunkPregen.radiusChunks = std::clamp(c.chunkPregen.radiusChunks, 8, 96);
    c.culling.hzbIntervalFrames = std::clamp(c.culling.hzbIntervalFrames, 1, 8);
    c.culling.queryLatencyFrames = std::clamp(c.culling.queryLatencyFrames, 2, 3);
    c.entities.meshletTriangles = std::clamp(c.entities.meshletTriangles, 64, 128);
    c.textures.astcBlock = c.textures.astcBlock >= 6 ? 6 : 4;
    c.entities.skipEntitiesInLod = true;                                                          // spec: no entities in LOD chunks
  }

  fl::AmpereLiteConfig snapshot() { std::lock_guard<std::mutex> l(mMutex); if (!mConfigFile) return {}; auto c = mConfigFile->value(); normalize(c); return c; }

  void commit(const std::function<void(fl::AmpereLiteConfig&)>& edit) {
    fl::AmpereLiteConfig copy;
    { std::lock_guard<std::mutex> l(mMutex);
      if (!mConfigFile) return;
      edit(mConfigFile->value()); normalize(mConfigFile->value()); mConfigFile->save(); copy = mConfigFile->value(); }
    if (mRenderer) { mRenderer->applyConfig(copy); fl::GameBridge::instance().applyRuntimeConfig(copy.gameBridge); fl::GameBridge::instance().applyPregenConfig(copy); }   // takes effect on the next frame, no restart needed
  }

  bool registerMenu(const fl::AmpereLiteConfig& cfg) {
    bool ok = true;
    for (const auto& m : fl::menu::modules()) {
      pl::modmenu::ModuleBuilder b(m.id, m.title);
      b.modId(mSelf.getId()).description(m.description).defaultEnabled(m.enabled(cfg));
      for (const auto& e : fl::menu::bindings()) {
        if (e.module != m.id) continue;
        auto type = e.kind == fl::menu::Kind::Toggle ? pl::modmenu::ConfigType::Toggle
                  : e.kind == fl::menu::Kind::SliderInt ? pl::modmenu::ConfigType::SliderInt : pl::modmenu::ConfigType::SliderFloat;
        b.config(e.key, e.label, type, e.get(cfg), e.minV, e.maxV);
      }
      b.onToggle([this](std::string_view id, bool on) { onToggle(id, on); });
      b.onConfigChanged([this](std::string_view id, std::string_view key, std::string_view v) { onChanged(id, key, v); });
      ok &= b.registerModule();
    }
    if (ok) FL_LOGI("registered {} Mod Menu modules", fl::menu::modules().size());
    else FL_LOGE("failed to register some Mod Menu modules");
    return ok;
  }
  void unregisterMenu() { for (const auto& m : fl::menu::modules()) pl::modmenu::unregisterModule(m.id); }

  void onToggle(std::string_view id, bool on) {
    for (const auto& m : fl::menu::modules()) if (m.id == id) { commit([&](fl::AmpereLiteConfig& c) { m.setEnabled(c, on); }); return; }
  }
  void onChanged(std::string_view id, std::string_view key, std::string_view value) {
    std::string v(value);
    for (const auto& b : fl::menu::bindings())
      if (b.module == id && b.key == key) { commit([&](fl::AmpereLiteConfig& c) { b.set(c, v); }); return; }
  }
};

}  // namespace

PL_REGISTER_MOD(AmpereLiteMod, AmpereLiteMod::instance())
