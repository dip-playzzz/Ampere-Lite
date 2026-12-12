#include "GameBridge.hpp"
#include <EGL/egl.h>
#include <dlfcn.h>
#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include "MatrixSniffer.hpp"
#include "SigScan.hpp"
#include "GameBridgeDefaults.hpp"
#include "PregenCore.hpp"
#include <sys/syscall.h>
#include <unistd.h>
#include <cstring>

namespace fl {
namespace {

std::atomic<AmpereLiteRenderer*> gR{nullptr};
std::atomic<int> gBusy{0};            // hooks currently executing inside the renderer; uninstall() waits for 0 before the renderer is destroyed
GameBridgeConfig gCfg;

// RAII: pins the renderer for the duration of one hook call. Empty when the mod is disabled.
struct Use {
  AmpereLiteRenderer* r;
  Use() { gBusy.fetch_add(1); r = gR.load(); if (!r) gBusy.fetch_sub(1); }
  ~Use() { if (r) gBusy.fetch_sub(1); }
  Use(const Use&) = delete; Use& operator=(const Use&) = delete;
  explicit operator bool() const { return r != nullptr; }
  AmpereLiteRenderer* operator->() const { return r; }
};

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
  if (tInScene) return;
  Use r; if (!r) return;
  if (r->earlyZ().onInvalidate(target, n, att)) {
    tInScene = true;
    GLuint fbo = r->earlyZ().currentFbo();
    // The scene size is the largest viewport tracked on this FBO; the viewport that happens to be set at invalidate time may be smaller.
    auto sc = r->earlyZ().sceneOf(fbo);
    GLint w = sc.w, h = sc.h;
    if (!sc.valid()) { GLint vp[4] = {0, 0, 0, 0}; if (gl::ok()) gl::api().glGetIntegerv(GL_VIEWPORT, vp); w = vp[2]; h = vp[3]; }
    r->onSceneEnd(fbo, w, h);
    tInScene = false;
  }
}

void pumpSniffedCamera(AmpereLiteRenderer* r) {
  Mat4 v, p; uint64_t g = 0;
  gSniffer.commitFrame();                       // pick the matrices uploaded most often this frame (model matrices are mostly unique)
  if (gSniffer.latest(v, p, g) && g != gSniffGen) { gSniffGen = g; r->setCamera(v, p); }
}
EGLBoolean hkSwap(EGLDisplay d, EGLSurface s) {
  { Use r; if (r) { tInScene = true; if (gSniffOn.load(std::memory_order_relaxed)) pumpSniffedCamera(r.r); r->onSwapBuffers(); tInScene = false; } }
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
void hkBind(GLenum t, GLuint f) { { Use r; if (r) r->earlyZ().onBindFramebuffer(t, f); } oBind(t, f); }
void hkViewport(GLint x, GLint y, GLsizei w, GLsizei h) { { Use r; if (r) r->earlyZ().onViewport(x, y, w, h); } oViewport(x, y, w, h); }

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
  Use gr;
  if (gr && a0) {
    if (gViewOff.load() < 0 || gProjOff.load() < 0) { if (gCfg.autoDiscoverCameraOffsets) discoverOffsets(a0); return r; }
    Mat4 v, p;
    if (readAt(a0, gViewOff.load(), v.m) && readAt(a0, gProjOff.load(), p.m)) {
      bool finite = true; for (float f : v.m) finite &= std::isfinite(f); for (float f : p.m) finite &= std::isfinite(f);
      if (finite) { gSniffOn = false; gr->setCamera(v, p); }
    }
  }
  return r;
}

uintptr_t hkChunk(uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6, uintptr_t a7) {
  uintptr_t r = oChunk(a0, a1, a2, a3, a4, a5, a6, a7);
  Use gr;
  if (gr && a0) {
    ChunkSnapshot s; int32_t pos[2];
    if (readAt(a0, gCfg.chunkPosOffset, pos) && readAt(a0, gCfg.chunkHeightmapOffset, s.height)) {
      s.cx = pos[0]; s.cz = pos[1];
      if (!readAt(a0, gCfg.chunkColorMapOffset, s.color)) for (auto& c : s.color) c = packRGB565(96, 140, 70);   // no colour map: neutral grass
      gr->onChunkLoaded(s);
    }
  }
  return r;
}

// DynamicResolutionController::update: let the game compute its scale, then lower it to AmpereLite's adaptive scale (never raise it).
// Layout (RenderScale, 1.26.52; re-checked by disassembly on 26.70): obj+0x10 (u8)==1 -> double at obj+0x90, else double at obj+0x00. Out-of-range values are left alone.
void hkDrc(void* self, double a, double b) {
  oDrc(self, a, b);
  if (!self || !gDrcOn.load(std::memory_order_relaxed)) return;
  Use gr; if (!gr) return;
  auto* base = static_cast<uint8_t*>(self);
  auto* slot = reinterpret_cast<double*>(base[0x10] == 1 ? base + 0x90 : base);
  double game = *slot;
  if (!(game == 0.0 || (game >= 0.05 && game <= 8.0))) { static bool warned = false; if (!warned) { warned = true; FL_LOGW("bridge: dynamic-resolution controller layout differs (value {}); not writing", game); } return; }
  double mine = double(gr->quality().resolutionScale.load(std::memory_order_relaxed));
  double cur = game == 0.0 ? 1.0 : game;
  if (mine < cur) *slot = mine;
}

std::vector<std::string> withLegacy(std::vector<std::string> v, const std::string& one) { if (!one.empty()) v.push_back(one); return v; }

std::mutex gSigMutex; bool gSigHooksDone = false;
// Detours are installed once per process and then stay (they are pass-through while the mod is disabled). Hooking the same function a
// second time on a later enable() would chain the new trampoline onto our own detour and recurse until the stack overflows.
bool gBaseHooked = false, gSwapHooked = false, gSniffHooked = false, gDrcHooked = false, gDlopenHooked = false;

void installSniffHooks() {
  if (gSniffHooked) return;
  gSniffHooked = true;
  bool u = hookSymbol("glUniformMatrix4fv", reinterpret_cast<void*>(&hkUniMat4), reinterpret_cast<void**>(&oUniMat4));
  bool s2 = hookSymbol("glBufferSubData", reinterpret_cast<void*>(&hkBufSub), reinterpret_cast<void**>(&oBufSub));
  bool d = hookSymbol("glBufferData", reinterpret_cast<void*>(&hkBufData), reinterpret_cast<void**>(&oBufData));
  FL_LOGI("bridge: matrix sniffing hooks (uniform={} bufferSubData={} bufferData={}; getProcAddress route also covered)", u, s2, d);
}

// Caller holds gSigMutex (or is the only thread that can reach this). Refuses ambiguous matches: hooking the wrong function would make
// hkDrc write into an unrelated object.
bool hookDrc() {
  if (gDrcHooked) return true;
  auto hit = sig::resolveAny(gCfg.dynamicResolutionSignatures, gCfg.libraryName);
  if (!hit) { FL_LOGW("bridge: DynamicResolutionController::update not found in this game build; resolution scaling is computed but not applied"); return false; }
  if (hit->matches > 1) { FL_LOGW("bridge: dynamic-resolution pattern #{} is ambiguous ({}+ matches); not hooking it", hit->patternIndex, hit->matches); return false; }
  if (pl::memory::hook(reinterpret_cast<void*>(hit->address), reinterpret_cast<void*>(&hkDrc), reinterpret_cast<void**>(&oDrc)) != 0) { FL_LOGW("bridge: hooking DynamicResolutionController::update failed"); return false; }
  gDrcHooked = true; FL_LOGI("bridge: dynamic-resolution hook @{:x} via pattern #{} (needs Video > Upscaling on)", hit->address, hit->patternIndex);
  return true;
}

// ---------------------------------------------------------------- chunk pre-generation (MainChunkSource hooks)
// Addresses are NOT hard-coded: one unique signature finds getExistingChunk (vtable slot 4); the vtable is the only place in the library's
// data that points at it; destructor / shutdown / getRandomChunk / getOrLoadChunk are the neighbouring slots (0 / 2 / 5 / 9). The
// "uniform storage" vtable is the one in the same data neighbourhood whose slot 4 is `ldr x0,[x0,#8]; ret` and slot 6 is `mov w0,#1; ret`.
struct ProcMem final : pregen::Mem {
  bool read(uintptr_t a, void* d, size_t n) const override { return sig::safeRead(d, reinterpret_cast<const void*>(a & 0x00FFFFFFFFFFFFFFull), n); }
};
ProcMem gProcMem;
std::atomic<pregen::Engine*> gPregen{nullptr};     // created once, lives for the whole process (the detours stay installed)
bool gPregenHooked = false; uintptr_t gMainVt = 0;
ChunkPregenConfig gPregenCfg;
pregen::SP16 (*oSlot9)(void*, const void*, int, bool) = nullptr;
pregen::SP16 (*oSlot5)(void*, void*) = nullptr;
void (*oChunkShutdown)(void*) = nullptr;
void (*oChunkDtor)(void*) = nullptr;
thread_local int tDepth9 = 0;
std::atomic<unsigned long> gPregenSlot9Calls{0}, gPregenSlot5Calls{0};
int myTid() { return int(::syscall(SYS_gettid)); }

// shared_ptr<LevelChunk>::reset() on a libc++ control block. vtable: [2] __on_zero_shared, [4] __on_zero_shared_weak.
void spRelease(void* ctrl) {
  if (!ctrl) return;
  auto* cb = static_cast<long*>(ctrl);
  if (__atomic_add_fetch(&cb[1], -1, __ATOMIC_ACQ_REL) != -1) return;
  auto** vt = *reinterpret_cast<void***>(ctrl);
  reinterpret_cast<void (*)(void*)>(vt[2])(ctrl);
  if (__atomic_load_n(&cb[2], __ATOMIC_ACQUIRE) == 0 || __atomic_add_fetch(&cb[2], -1, __ATOMIC_ACQ_REL) == -1) reinterpret_cast<void (*)(void*)>(vt[4])(ctrl);
}
pregen::SP16 callSlot9(void* s, const void* p, int m, bool ro) { return oSlot9(s, p, m, ro); }

inline bool isMainSource(void* self) { return self && gMainVt && *reinterpret_cast<const uintptr_t*>(self) == gMainVt; }

pregen::SP16 hkSlot9(void* self, const void* pos, int mode, bool ro) {
  if (!isMainSource(self)) return oSlot9(self, pos, mode, ro);          // ChunkSource::getOrLoadChunk is shared with other chunk sources
  ++tDepth9;
  pregen::SP16 r = oSlot9(self, pos, mode, ro);
  --tDepth9;
  pregen::Engine* e = gPregen.load(std::memory_order_acquire);
  if (!e || !pos || e->inPump()) return r;
  const unsigned long calls = ++gPregenSlot9Calls;
  if (calls == 1 || calls % 600 == 0) FL_LOGI("pregen: getOrLoad hook reached {} times (source {:x})", calls, reinterpret_cast<uintptr_t>(self));
  Use gr; if (!gr) return r;
  const int* p = static_cast<const int*>(pos);
  const int tid = myTid();
  e->onGameRequest(self, p[0], p[1], tid);
  if (tDepth9 == 0 && e->shouldPump(self, false, tid)) e->pump(self);
  return r;
}
// The game barely calls getOrLoadChunk when the player stands still; getRandomChunk is called every tick, so pump from there too.
pregen::SP16 hkSlot5(void* self, void* rnd) {
  pregen::SP16 r = oSlot5(self, rnd);
  pregen::Engine* e = gPregen.load(std::memory_order_acquire);
  if (!e || tDepth9 != 0 || e->inPump()) return r;
  const unsigned long calls = ++gPregenSlot5Calls;
  if (calls == 1 || calls % 600 == 0) FL_LOGI("pregen: getRandomChunk hook reached {} times (source {:x})", calls, reinterpret_cast<uintptr_t>(self));
  Use gr; if (!gr) return r;
  const int tid = myTid();
  if (e->shouldPump(self, true, tid)) e->pump(self);
  return r;
}
void hkChunkShutdown(void* self) {
  if (auto* e = gPregen.load(std::memory_order_acquire)) e->onShutdown(self);
  oChunkShutdown(self);
}
void hkChunkDtor(void* self) {
  if (auto* e = gPregen.load(std::memory_order_acquire)) e->onDtor(self);
  oChunkDtor(self);
}

bool readWord(uintptr_t a, uint64_t& v) { return sig::safeRead(&v, reinterpret_cast<const void*>(a), 8); }
bool inRegions(const std::vector<sig::Region>& rs, uintptr_t a) { for (auto& r : rs) if (a >= r.start && a < r.end) return true; return false; }
bool funcHasWords(uintptr_t fn, size_t bytes, std::initializer_list<uint32_t> want) {
  std::vector<uint32_t> code(bytes / 4);
  if (!sig::safeRead(code.data(), reinterpret_cast<const void*>(fn), bytes)) return false;
  for (uint32_t w : want) if (std::find(code.begin(), code.end(), w) == code.end()) return false;
  return true;
}

struct PregenAddrs { uintptr_t vt = 0, dtor = 0, shutdown = 0, slot5 = 0, slot9 = 0, uniformVt = 0, libLo = 0, libHi = 0; };
bool resolvePregen(PregenAddrs& a) {
  auto hit = sig::resolveAny(defaults::chunkSourceSlot4Signatures(), gCfg.libraryName);
  if (!hit) { FL_LOGW("pregen: MainChunkSource::getExistingChunk not found in this game build; chunk pre-generation unavailable"); return false; }
  if (hit->matches > 1) { FL_LOGW("pregen: slot-4 signature is ambiguous ({}+ matches); not hooking", hit->matches); return false; }
  if (!sig::libraryRange(gCfg.libraryName, a.libLo, a.libHi)) return false;
  const auto exec = sig::executableRegions(gCfg.libraryName), data = sig::dataRegions(gCfg.libraryName);
  // the vtable: the unique 8-byte slot in the library's data that holds the function address
  std::vector<uintptr_t> slots; std::vector<uint8_t> buf(1 << 20);
  const uint64_t want = hit->address;
  for (const auto& r : data)
    for (uintptr_t base = r.start; base < r.end; base += buf.size()) {
      size_t n = std::min<size_t>(buf.size(), r.end - base);
      if (!sig::safeRead(buf.data(), reinterpret_cast<const void*>(base), n)) continue;
      for (size_t o = 0; o + 8 <= n; o += 8) { uint64_t v; std::memcpy(&v, buf.data() + o, 8); if (v == want) slots.push_back(base + o); }
    }
  if (slots.size() != 1) { FL_LOGW("pregen: expected exactly one vtable slot for getExistingChunk, found {}; not hooking", slots.size()); return false; }
  a.vt = slots[0] - 4 * 8;
  uint64_t v[10];
  for (int i = 0; i < 10; ++i) if (!readWord(a.vt + 8 * uintptr_t(i), v[i])) return false;
  a.dtor = v[0]; a.shutdown = v[2]; a.slot5 = v[5]; a.slot9 = v[9];
  for (uint64_t f : {v[0], v[2], v[5], v[9]}) if (!inRegions(exec, f)) { FL_LOGW("pregen: vtable slot {:x} is not code; layout differs, not hooking", f); return false; }
  // getOrLoadChunk: calls vtable slot 4 (ldr x9,[x9,#0x20]) and slot 8 (ldr x9,[x8,#0x40]) and compares the chunk state with 11
  if (!funcHasWords(a.slot9, 0x400, {0xf9401129u, 0xf9402109u, 0x71002d1fu})) { FL_LOGW("pregen: slot 9 does not look like getOrLoadChunk; not hooking"); return false; }
  // the uniform-storage vtable: scan the data around the vtable
  const uintptr_t lo = a.vt > 0x4000 ? a.vt - 0x4000 : 0; std::vector<uint8_t> win(0x8000);
  if (!sig::safeRead(win.data(), reinterpret_cast<const void*>(lo), win.size())) { std::fill(win.begin(), win.end(), 0); }
  std::vector<uintptr_t> uni;
  for (size_t o = 0; o + 8 * 8 <= win.size(); o += 8) {
    uint64_t f4, f6; std::memcpy(&f4, win.data() + o + 32, 8); std::memcpy(&f6, win.data() + o + 48, 8);
    if (!inRegions(exec, f4) || !inRegions(exec, f6)) continue;
    uint32_t w4[2], w6[2];
    if (!sig::safeRead(w4, reinterpret_cast<const void*>(f4), 8) || !sig::safeRead(w6, reinterpret_cast<const void*>(f6), 8)) continue;
    if (w4[0] == 0xf9400400u && w4[1] == 0xd65f03c0u && w6[0] == 0x52800020u && w6[1] == 0xd65f03c0u) uni.push_back(lo + o);   // ldr x0,[x0,#8];ret / mov w0,#1;ret
  }
  if (uni.size() != 1) { FL_LOGW("pregen: could not identify the uniform sub-chunk storage vtable ({} candidates); not hooking", uni.size()); return false; }
  a.uniformVt = uni[0];
  return true;
}

bool hookPregen() {
  if (gPregenHooked) return true;
  PregenAddrs a;
  if (!resolvePregen(a)) return false;
  pregen::Env env; env.mem = &gProcMem; env.libLo = a.libLo; env.libHi = a.libHi; env.uniformVt = a.uniformVt; env.ptrTag = 0xb4;
  pregen::Ops ops; ops.getOrLoad = &callSlot9; ops.release = &spRelease;
  auto* e = new pregen::Engine(env, ops);   // intentionally never freed: the detours outlive the mod instance
  e->deliver = [](const pregen::ChunkSurface& s, const pregen::NameTable& nt) {
    if (AmpereLiteRenderer* r = gR.load()) r->onGeneratedColumn(pregen::toColumn(s, nt));
  };
  e->setSpeed(gPregenCfg.speed); e->setRadius(gPregenCfg.radiusChunks);
  gMainVt = a.vt;
  bool ok = pl::memory::hook(reinterpret_cast<void*>(a.slot9), reinterpret_cast<void*>(&hkSlot9), reinterpret_cast<void**>(&oSlot9)) == 0;
  ok = ok && pl::memory::hook(reinterpret_cast<void*>(a.slot5), reinterpret_cast<void*>(&hkSlot5), reinterpret_cast<void**>(&oSlot5)) == 0;
  ok = ok && pl::memory::hook(reinterpret_cast<void*>(a.shutdown), reinterpret_cast<void*>(&hkChunkShutdown), reinterpret_cast<void**>(&oChunkShutdown)) == 0;
  ok = ok && pl::memory::hook(reinterpret_cast<void*>(a.dtor), reinterpret_cast<void*>(&hkChunkDtor), reinterpret_cast<void**>(&oChunkDtor)) == 0;
  if (!ok) { FL_LOGW("pregen: one or more chunk-source hooks failed (slot9={}, slot5={}, shutdown={}, dtor={}); pre-generation unavailable; partial hooks may remain installed", oSlot9 != nullptr, oSlot5 != nullptr, oChunkShutdown != nullptr, oChunkDtor != nullptr); gMainVt = 0; return false; }   // engine stays unpublished
  gPregen.store(e, std::memory_order_release); gPregenHooked = true;
  FL_LOGI("pregen: chunk source hooked (vtable {:x}, getOrLoad {:x}, getRandom {:x}, shutdown {:x}, dtor {:x}, uniform storage vtable {:x})", a.vt, a.slot9, a.slot5, a.shutdown, a.dtor, a.uniformVt);
  return true;
}
void applyPregenToEngine() {
  if (auto* e = gPregen.load()) {
    FL_LOGI("pregen: applying config enabled={} speed={} radius={} renderer={}", gPregenCfg.enabled, gPregenCfg.speed, gPregenCfg.radiusChunks, gR.load() != nullptr);
    e->setSpeed(gPregenCfg.speed); e->setRadius(gPregenCfg.radiusChunks);
    if (gPregenCfg.enabled && gR.load()) e->setEnabled(true); else e->stop();
  }
}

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

  // Chunk pre-generation (only hooked when the user turned it on)
  if (gPregenCfg.enabled && hookPregen()) applyPregenToEngine();

  // Dynamic resolution
  if (gCfg.applyDynamicResolution && hookDrc()) gDrcOn = true;
  (void)gb; return true;
}

// libminecraftpe.so may not be mapped yet when the mod is enabled: finish the signature hooks as soon as it is.
void* hkDlopen(const char* f, int flags) {
  void* h = oDlopen ? oDlopen(f, flags) : nullptr;
  if (h && f && std::strstr(f, "libminecraftpe.so") && !tInInstall && gR.load()) {
    tInInstall = true; bool c = false, k = false; installSignatureHooks(&GameBridge::instance(), c, k); tInInstall = false;
    GameBridge::instance().noteSignatureHooks(c, k);
  }
  return h;
}

}  // namespace

GameBridge& GameBridge::instance() { static GameBridge b; return b; }

bool GameBridge::install(AmpereLiteRenderer* r, const AmpereLiteConfig& cfg) {
  if (mRenderer) return true;
  mCfg = cfg.gameBridge; gCfg = mCfg; gPregenCfg = cfg.chunkPregen; if (!cfg.general.enabled) gPregenCfg.enabled = false;
  if (gCfg.dynamicResolutionSignatures.empty()) gCfg.dynamicResolutionSignatures = defaults::dynamicResolutionSignatures();
  bool b = false;
  if (!gBaseHooked) {
    gBaseHooked = true;
    gSwapHooked = hookSymbol("eglSwapBuffers", reinterpret_cast<void*>(&hkSwap), reinterpret_cast<void**>(&oSwap));
    b = hookSymbol("eglGetProcAddress", reinterpret_cast<void*>(&hkGetProc), reinterpret_cast<void**>(&oGetProc));
    hookSymbol("glInvalidateFramebuffer", reinterpret_cast<void*>(&hkInval), reinterpret_cast<void**>(&oInval));
    hookSymbol("glDiscardFramebufferEXT", reinterpret_cast<void*>(&hkDiscard), reinterpret_cast<void**>(&oDiscard));
    hookSymbol("glBindFramebuffer", reinterpret_cast<void*>(&hkBind), reinterpret_cast<void**>(&oBind));
    hookSymbol("glViewport", reinterpret_cast<void*>(&hkViewport), reinterpret_cast<void**>(&oViewport));
    FL_LOGI("bridge: eglSwapBuffers={} eglGetProcAddress={} invalidate={} bind={}", gSwapHooked, b, oInval != nullptr, oBind != nullptr);
  }
  if (gCfg.sniffGlMatrices) installSniffHooks();
  mSniff = gCfg.sniffGlMatrices && gSniffHooked;
  gSniffOn = mSniff && !mCamera;
  mGlHooks = gSwapHooked;

  bool c = false, k = false;
  if (installSignatureHooks(this, c, k)) noteSignatureHooks(c, k);
  else if (!gDlopenHooked) {
    gDlopenHooked = true;
    FL_LOGI("bridge: {} not mapped yet; signature hooks wait for dlopen", gCfg.libraryName);
    hookSymbol("dlopen", reinterpret_cast<void*>(&hkDlopen), reinterpret_cast<void**>(&oDlopen));
  }
  gDrcOn = gCfg.applyDynamicResolution && gDrcHooked;
  mRenderer = r; gR = r;                       // publish last: every hook and flag is ready
  applyPregenToEngine();
  return mGlHooks;
}

void GameBridge::noteSignatureHooks(bool camera, bool chunk) { if (camera) mCamera = true; if (chunk) mChunk = true; }

void GameBridge::uninstall() {
  if (auto* e = gPregen.load()) e->stop();     // hand every held chunk back before the hooks go pass-through
  gR = nullptr; mRenderer = nullptr; gSniffOn = false; gDrcOn = false;   // detours stay installed but become pass-through
  // A hook may still be running inside the renderer on the render thread; the caller destroys the renderer next, so wait for it.
  for (int i = 0; i < 1000 && gBusy.load() > 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  if (gBusy.load() > 0) FL_LOGW("bridge: a hook is still inside the renderer after 2 s; continuing with disable");
}

// Mod Menu toggles that only affect the hook layer (they used to take effect only after a restart).
void GameBridge::applyRuntimeConfig(const GameBridgeConfig& c) {
  if (!mRenderer) return;
  gCfg.sniffGlMatrices = mCfg.sniffGlMatrices = c.sniffGlMatrices;
  gCfg.applyDynamicResolution = mCfg.applyDynamicResolution = c.applyDynamicResolution;
  if (c.sniffGlMatrices) installSniffHooks();
  mSniff = c.sniffGlMatrices && gSniffHooked;
  gSniffOn = mSniff && !mCamera;
  if (c.applyDynamicResolution && !gDrcHooked) { std::lock_guard<std::mutex> l(gSigMutex); if (gSigHooksDone) hookDrc(); }
  gDrcOn = c.applyDynamicResolution && gDrcHooked;
}

void GameBridge::applyPregenConfig(const AmpereLiteConfig& c) {
  if (!mRenderer) return;
  gPregenCfg = c.chunkPregen; if (!c.general.enabled) gPregenCfg.enabled = false;
  if (gPregenCfg.enabled && !gPregenHooked) { std::lock_guard<std::mutex> l(gSigMutex); if (gSigHooksDone) hookPregen(); }
  applyPregenToEngine();
}

}  // namespace fl
