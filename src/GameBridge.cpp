#include "GameBridge.hpp"
#include <EGL/egl.h>
#include <dlfcn.h>
#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>
#include <atomic>
#include <mutex>
#include "MatrixSniffer.hpp"
#include "SigScan.hpp"
#include "GameBridgeDefaults.hpp"

namespace fl {
namespace {

AmpereLiteRenderer* gR = nullptr;
GameBridgeConfig gCfg;

// ---------------------------------------------------------------- GL / EGL detours
using SwapFn = EGLBoolean (*)(EGLDisplay, EGLSurface);
using InvalFn = void (*)(GLenum, GLsizei, const GLenum*);
using BindFbFn = void (*)(GLenum, GLuint);
using ViewportFn = void (*)(GLint, GLint, GLsizei, GLsizei);
using GetProcFn = void* (*)(const char*);
SwapFn oSwap = nullptr; InvalFn oInval = nullptr, oDiscard = nullptr; BindFbFn oBind = nullptr; ViewportFn oViewport = nullptr; GetProcFn oGetProc = nullptr;
thread_local bool tInScene = false;
MatrixSniffer gSniffer; uint64_t gSniffGen = 0;
using UniMat4Fn = void (*)(GLint, GLsizei, GLboolean, const GLfloat*);
using BufSubFn = void (*)(GLenum, GLintptr, GLsizeiptr, const void*);
using BufDataFn = void (*)(GLenum, GLsizeiptr, const void*, GLenum);
UniMat4Fn oUniMat4 = nullptr; BufSubFn oBufSub = nullptr; BufDataFn oBufData = nullptr;
constexpr GLenum kUniformBuffer = 0x8A11;
std::atomic<bool> gSniffOn{false};

void sceneEndIfNeeded(GLenum target, GLsizei n, const GLenum* att) {
  if (!gR || tInScene) return;
  if (gR->earlyZ().onInvalidate(target, n, att)) {
    auto& p = gR->earlyZ().predicted(); (void)p;
    tInScene = true;
    GLint vp[4] = {0, 0, 0, 0}; if (gl::ok()) gl::api().glGetIntegerv(GL_VIEWPORT, vp);
    GLint w = vp[2], h = vp[3];
    // use the tracked scene size when the viewport was changed meanwhile
    GLuint fbo = gR->earlyZ().currentFbo();
    gR->onSceneEnd(fbo, w, h);
    tInScene = false;
  }
}

void pumpSniffedCamera() {
  Mat4 v, p; uint64_t g = 0;
  if (gR && gSniffer.latest(v, p, g) && g != gSniffGen) { gSniffGen = g; gR->setCamera(v, p); }
}
EGLBoolean hkSwap(EGLDisplay d, EGLSurface s) {
  if (gR) { tInScene = true; if (gSniffOn.load(std::memory_order_relaxed)) pumpSniffedCamera(); gR->onSwapBuffers(); tInScene = false; }
  return oSwap(d, s);
}
void hkUniMat4(GLint l, GLsizei n, GLboolean t, const GLfloat* v) {
  if (gSniffOn.load(std::memory_order_relaxed) && !tInScene && v && n > 0 && n <= 8) for (GLsizei i = 0; i < n; ++i) gSniffer.feedMatrix(v + 16 * i, t != GL_FALSE);
  oUniMat4(l, n, t, v);
}
void hkBufSub(GLenum tg, GLintptr o, GLsizeiptr sz, const void* d) {
  if (gSniffOn.load(std::memory_order_relaxed) && !tInScene && tg == kUniformBuffer) gSniffer.feed(d, size_t(sz));
  oBufSub(tg, o, sz, d);
}
void hkBufData(GLenum tg, GLsizeiptr sz, const void* d, GLenum u) {
  if (gSniffOn.load(std::memory_order_relaxed) && !tInScene && tg == kUniformBuffer) gSniffer.feed(d, size_t(sz));
  oBufData(tg, sz, d, u);
}
void hkInval(GLenum t, GLsizei n, const GLenum* a) { sceneEndIfNeeded(t, n, a); oInval(t, n, a); }
void hkDiscard(GLenum t, GLsizei n, const GLenum* a) { sceneEndIfNeeded(t, n, a); (oDiscard ? oDiscard : oInval)(t, n, a); }
void hkBind(GLenum t, GLuint f) { if (gR) gR->earlyZ().onBindFramebuffer(t, f); oBind(t, f); }
void hkViewport(GLint x, GLint y, GLsizei w, GLsizei h) { if (gR) gR->earlyZ().onViewport(x, y, w, h); oViewport(x, y, w, h); }

// Games usually fetch GL functions through eglGetProcAddress, which bypasses libGLESv2 exports: intercept it too.
void* hkGetProc(const char* name) {
  void* p = oGetProc(name);
  if (!name || !p) return p;
  if (!std::strcmp(name, "glInvalidateFramebuffer")) { if (!oInval) oInval = reinterpret_cast<InvalFn>(p); return reinterpret_cast<void*>(&hkInval); }
  if (!std::strcmp(name, "glDiscardFramebufferEXT")) { if (!oDiscard) oDiscard = reinterpret_cast<InvalFn>(p); return reinterpret_cast<void*>(&hkDiscard); }
  if (!std::strcmp(name, "glBindFramebuffer")) { if (!oBind) oBind = reinterpret_cast<BindFbFn>(p); return reinterpret_cast<void*>(&hkBind); }
  if (!std::strcmp(name, "glUniformMatrix4fv")) { if (!oUniMat4) oUniMat4 = reinterpret_cast<UniMat4Fn>(p); return reinterpret_cast<void*>(&hkUniMat4); }
  if (!std::strcmp(name, "glBufferSubData")) { if (!oBufSub) oBufSub = reinterpret_cast<BufSubFn>(p); return reinterpret_cast<void*>(&hkBufSub); }
  if (!std::strcmp(name, "glBufferData")) { if (!oBufData) oBufData = reinterpret_cast<BufDataFn>(p); return reinterpret_cast<void*>(&hkBufData); }
  if (!std::strcmp(name, "glViewport")) { if (!oViewport) oViewport = reinterpret_cast<ViewportFn>(p); return reinterpret_cast<void*>(&hkViewport); }
  return p;
}

bool hookSymbol(const char* name, void* detour, void** orig) {
  void* target = dlsym(RTLD_DEFAULT, name);
  if (!target) { FL_LOGW("bridge: symbol {} not found", name); return false; }
  int r = pl::memory::hook(target, detour, orig);
  if (r != 0) { FL_LOGW("bridge: hooking {} failed ({})", name, r); return false; }
  return true;
}

// ---------------------------------------------------------------- signature-driven hooks (generic 8-argument pass-through)
using Fn8 = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
Fn8 oCamera = nullptr, oChunk = nullptr;
using DrcFn = void (*)(void*, double, double);
DrcFn oDrc = nullptr;
std::atomic<int> gViewOff{-1}, gProjOff{-1};
std::atomic<bool> gDrcOn{false};

template <class T> bool readAt(uintptr_t base, int off, T& out) {
  if (off < 0 || !base) return false; std::memcpy(&out, reinterpret_cast<const void*>(base + uintptr_t(off)), sizeof(T)); return true;
}

// Offsets unknown: look for the projection + view matrices inside arg0's struct. Needs the SAME pair of offsets on 3 consecutive
// calls before it is trusted (a struct that merely contains a perspective-looking matrix once is not enough).
struct Discovery { int projOff = -1, viewOff = -1, streak = 0; int tries = 0; bool gaveUp = false; } gDisc;
void discoverOffsets(uintptr_t a0) {
  if (gDisc.gaveUp) return;
  if (++gDisc.tries > 900) { gDisc.gaveUp = true; FL_LOGW("bridge: camera offsets could not be auto-discovered after {} calls (arg0 holds no recognisable matrices); set gameBridge.viewMatrixOffset/projMatrixOffset", 900); return; }
  static uint8_t buf[4096]; size_t got = 0;
  for (size_t n : {size_t(4096), size_t(1024), size_t(256)}) if (sig::safeRead(buf, reinterpret_cast<const void*>(a0), n)) { got = n; break; }
  if (got < 128) return;
  FoundMatrix f[8]; size_t n = scanBlock(buf, got, f, 8);
  int po = -1, vo = -1;
  for (size_t i = 0; i < n; ++i) { if (f[i].projection && po < 0) po = f[i].offset; if (!f[i].projection && vo < 0) vo = f[i].offset; }
  if (po < 0 || vo < 0) { gDisc.streak = 0; return; }
  if (po == gDisc.projOff && vo == gDisc.viewOff) ++gDisc.streak; else { gDisc.projOff = po; gDisc.viewOff = vo; gDisc.streak = 1; }
  if (gDisc.streak >= 3) { gProjOff = po; gViewOff = vo; gDisc.gaveUp = true; FL_LOGI("bridge: camera struct auto-discovered: projMatrixOffset={} viewMatrixOffset={} (copy them into gameBridge to skip discovery)", po, vo); }
}

uintptr_t hkCamera(uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6, uintptr_t a7) {
  uintptr_t r = oCamera(a0, a1, a2, a3, a4, a5, a6, a7);
  if (gR && a0) {
    if (gViewOff.load() < 0 || gProjOff.load() < 0) { if (gCfg.autoDiscoverCameraOffsets) discoverOffsets(a0); return r; }
    Mat4 v, p;
    if (readAt(a0, gViewOff.load(), v.m) && readAt(a0, gProjOff.load(), p.m)) {
      bool finite = true; for (float f : v.m) finite &= std::isfinite(f); for (float f : p.m) finite &= std::isfinite(f);
      if (finite) { gSniffOn = false; gR->setCamera(v, p); }
    }
  }
  return r;
}

uintptr_t hkChunk(uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6, uintptr_t a7) {
  uintptr_t r = oChunk(a0, a1, a2, a3, a4, a5, a6, a7);
  if (gR && a0) {
    ChunkSnapshot s; int32_t pos[2];
    if (readAt(a0, gCfg.chunkPosOffset, pos) && readAt(a0, gCfg.chunkHeightmapOffset, s.height)) {
      s.cx = pos[0]; s.cz = pos[1];
      if (!readAt(a0, gCfg.chunkColorMapOffset, s.color)) for (auto& c : s.color) c = packRGB565(96, 140, 70);   // no colour map: neutral grass
      gR->onChunkLoaded(s);
    }
  }
  return r;
}

// DynamicResolutionController::update: let the game compute its scale, then lower it to AmpereLite's adaptive scale (never raise it).
// Layout (RenderScale, 1.26.52): obj+0x10 (u8)==1 -> double at obj+0x90, else double at obj+0x00. Out-of-range values are left alone.
void hkDrc(void* self, double a, double b) {
  oDrc(self, a, b);
  if (!self || !gR || !gDrcOn.load(std::memory_order_relaxed)) return;
  auto* base = static_cast<uint8_t*>(self);
  auto* slot = reinterpret_cast<double*>(base[0x10] == 1 ? base + 0x90 : base);
  double game = *slot;
  if (!(game == 0.0 || (game >= 0.05 && game <= 8.0))) { static bool warned = false; if (!warned) { warned = true; FL_LOGW("bridge: dynamic-resolution controller layout differs (value {}); not writing", game); } return; }
  double mine = double(gR->quality().resolutionScale.load(std::memory_order_relaxed));
  double cur = game == 0.0 ? 1.0 : game;
  if (mine < cur) *slot = mine;
}

std::vector<std::string> withLegacy(std::vector<std::string> v, const std::string& one) { if (!one.empty()) v.push_back(one); return v; }

std::mutex gSigMutex; bool gSigHooksDone = false;
using DlopenFn = void* (*)(const char*, int); DlopenFn oDlopen = nullptr; thread_local bool tInInstall = false;

bool installSignatureHooks(GameBridge* gb, bool& cam, bool& chunk) {
  std::lock_guard<std::mutex> l(gSigMutex);
  if (gSigHooksDone) return true;
  if (!sig::libraryMapped(gCfg.libraryName)) return false;
  gSigHooksDone = true;

  // Camera
  auto camSigs = withLegacy(gCfg.cameraSignatures, gCfg.cameraSignature);
  gViewOff = gCfg.viewMatrixOffset; gProjOff = gCfg.projMatrixOffset;
  if (!camSigs.empty()) {
    auto hit = sig::resolveAny(camSigs, gCfg.libraryName);
    if (hit && hit->matches > 1) FL_LOGW("bridge: camera pattern #{} is ambiguous ({}+ matches); hooking the first", hit->patternIndex, hit->matches);
    if (hit && pl::memory::hook(reinterpret_cast<void*>(hit->address), reinterpret_cast<void*>(&hkCamera), reinterpret_cast<void**>(&oCamera)) == 0) { cam = true; FL_LOGI("bridge: camera hook @{:x} via pattern #{}", hit->address, hit->patternIndex); }
    else FL_LOGW("bridge: none of the {} camera patterns matched this game build", camSigs.size());
  } else FL_LOGI("bridge: no camera signature configured (gameBridge.cameraSignatures) - using GL matrix sniffing: {}", gCfg.sniffGlMatrices);

  // Chunk
  auto chunkSigs = withLegacy(gCfg.chunkLoadedSignatures, gCfg.chunkLoadedSignature);
  if (!chunkSigs.empty() && gCfg.chunkPosOffset >= 0 && gCfg.chunkHeightmapOffset >= 0) {
    auto hit = sig::resolveAny(chunkSigs, gCfg.libraryName);
    if (hit && pl::memory::hook(reinterpret_cast<void*>(hit->address), reinterpret_cast<void*>(&hkChunk), reinterpret_cast<void**>(&oChunk)) == 0) { chunk = true; FL_LOGI("bridge: chunk hook @{:x} via pattern #{}", hit->address, hit->patternIndex); }
    else FL_LOGW("bridge: none of the chunk patterns matched; only Distant Generation will feed the LOD");
  } else FL_LOGW("bridge: chunk hook not configured; LOD data comes from Distant Generation only");

  // Dynamic resolution
  if (gCfg.applyDynamicResolution) {
    auto drcSigs = gCfg.dynamicResolutionSignatures;
    auto hit = sig::resolveAny(drcSigs, gCfg.libraryName);
    if (hit && pl::memory::hook(reinterpret_cast<void*>(hit->address), reinterpret_cast<void*>(&hkDrc), reinterpret_cast<void**>(&oDrc)) == 0) { gDrcOn = true; FL_LOGI("bridge: dynamic-resolution hook @{:x} via pattern #{} (needs Video > Upscaling on)", hit->address, hit->patternIndex); }
    else FL_LOGW("bridge: DynamicResolutionController::update not found in this game build; resolution scaling is computed but not applied");
  }
  (void)gb; return true;
}

// libminecraftpe.so may not be mapped yet when the mod is enabled: finish the signature hooks as soon as it is.
void* hkDlopen(const char* f, int flags) {
  void* h = oDlopen ? oDlopen(f, flags) : nullptr;
  if (h && f && std::strstr(f, "libminecraftpe.so") && !tInInstall && gR) {
    tInInstall = true; bool c = false, k = false; installSignatureHooks(&GameBridge::instance(), c, k); tInInstall = false;
    GameBridge::instance().noteSignatureHooks(c, k);
  }
  return h;
}

}  // namespace

GameBridge& GameBridge::instance() { static GameBridge b; return b; }

bool GameBridge::install(AmpereLiteRenderer* r, const AmpereLiteConfig& cfg) {
  if (mRenderer) return true;
  mRenderer = r; gR = r; mCfg = cfg.gameBridge; gCfg = mCfg;
  if (gCfg.dynamicResolutionSignatures.empty()) gCfg.dynamicResolutionSignatures = defaults::dynamicResolutionSignatures();
  bool a = hookSymbol("eglSwapBuffers", reinterpret_cast<void*>(&hkSwap), reinterpret_cast<void**>(&oSwap));
  bool b = hookSymbol("eglGetProcAddress", reinterpret_cast<void*>(&hkGetProc), reinterpret_cast<void**>(&oGetProc));
  hookSymbol("glInvalidateFramebuffer", reinterpret_cast<void*>(&hkInval), reinterpret_cast<void**>(&oInval));
  hookSymbol("glDiscardFramebufferEXT", reinterpret_cast<void*>(&hkDiscard), reinterpret_cast<void**>(&oDiscard));
  hookSymbol("glBindFramebuffer", reinterpret_cast<void*>(&hkBind), reinterpret_cast<void**>(&oBind));
  hookSymbol("glViewport", reinterpret_cast<void*>(&hkViewport), reinterpret_cast<void**>(&oViewport));
  if (gCfg.sniffGlMatrices) {
    bool u = hookSymbol("glUniformMatrix4fv", reinterpret_cast<void*>(&hkUniMat4), reinterpret_cast<void**>(&oUniMat4));
    bool s2 = hookSymbol("glBufferSubData", reinterpret_cast<void*>(&hkBufSub), reinterpret_cast<void**>(&oBufSub));
    bool d = hookSymbol("glBufferData", reinterpret_cast<void*>(&hkBufData), reinterpret_cast<void**>(&oBufData));
    gSniffOn = true; mSniff = true;
    FL_LOGI("bridge: matrix sniffing on (uniform={} bufferSubData={} bufferData={}; getProcAddress route also covered)", u, s2, d);
  }
  mGlHooks = a;
  FL_LOGI("bridge: eglSwapBuffers={} eglGetProcAddress={} invalidate={} bind={}", a, b, oInval != nullptr, oBind != nullptr);

  bool c = false, k = false;
  if (installSignatureHooks(this, c, k)) noteSignatureHooks(c, k);
  else {
    FL_LOGI("bridge: {} not mapped yet; signature hooks wait for dlopen", gCfg.libraryName);
    hookSymbol("dlopen", reinterpret_cast<void*>(&hkDlopen), reinterpret_cast<void**>(&oDlopen));
  }
  return mGlHooks;
}

void GameBridge::noteSignatureHooks(bool camera, bool chunk) { if (camera) mCamera = true; if (chunk) mChunk = true; }

void GameBridge::uninstall() {
  gR = nullptr; mRenderer = nullptr; gSniffOn = false; gDrcOn = false;   // detours stay installed but become pass-through
}

}  // namespace fl
