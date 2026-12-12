#pragma once
// Chunk pre-generation core (ported from LeviLOD's probe.h / lodinject.h, reworked).
//
// What it does: asks the game's own MainChunkSource to generate chunks far outside the player's view (getOrLoadChunk, deferred mode),
// waits until they are fully generated (LevelChunk state 11), reads the top block of every column and hands the result to the LOD
// cache as REAL (non-provisional) terrain. Everything here is host-testable: game memory is only touched through `Mem`, and the
// game's functions only through `Ops`.
//
// Differences from the LeviLOD original (see README, "Chunk pre-generation"):
//  * no hard-coded RVAs: the vtable is found from ONE unique signature at run time (GameBridge), so a new game version only needs
//    the signature to still match;
//  * the LevelChunk / SubChunk / Block struct offsets are CALIBRATED from the first ready chunk instead of being trusted
//    (LevelChunk's sub-chunk vector moved from +0x180 to +0x1C8 in 26.70);
//  * real world coordinates are used directly, so no alignment/vote step is needed;
//  * only overworld-height chunks (min Y == -64) are delivered, so Nether/End chunks can never pollute the overworld LOD cache;
//  * the engine follows the dimension (a new MainChunkSource) instead of staying tied to the first one it ever saw.
#include <atomic>
#include <climits>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "Common.hpp"
#include "LODData.hpp"

namespace fl::pregen {

// ---------------------------------------------------------------- memory access
struct Mem {
  virtual ~Mem() = default;
  virtual bool read(uintptr_t addr, void* dst, size_t n) const = 0;   // false if any byte is unreadable; never faults
};

struct Env {
  const Mem* mem = nullptr;
  uintptr_t libLo = 0, libHi = 0;      // the game library mapping (vtable pointers point into it)
  uintptr_t uniformVt = 0;             // vptr of the "one Block* at +8" sub-chunk storage
  uintptr_t heapMin = 0x7000000000ull; // lowest address accepted as a heap pointer
  int ptrTag = 0xb4;                   // top byte of heap pointers (Android heap tagging); -1 = do not check
  bool isHeap(uint64_t q) const {
    if (ptrTag >= 0 && (q >> 56) != uint64_t(ptrTag)) return false;
    uint64_t a = q & 0x00FFFFFFFFFFFFFFull;
    return a >= heapMin && a < 0x800000000000ull && !(a >= libLo && a < libHi);
  }
  bool isLib(uint64_t q) const { uint64_t a = q & 0x00FFFFFFFFFFFFFFull; return a >= libLo && a < libHi; }
};

// ---------------------------------------------------------------- struct layout (calibrated)
struct Layout {
  int state = 0xB8;          // LevelChunk: u8 generation state (11 = ready)
  int pos = 0x50;            // LevelChunk: int32 x, z
  int dimPtr = 0x30;         // LevelChunk: pointer to the height-range object
  int dimMinY = 0xA8;        // ... int16 minimum height
  int subBegin = 0x1C8;      // LevelChunk: std::vector<SubChunk> begin (end at +8)
  int subSize = 0x68;        // sizeof(SubChunk)
  int storage = 0x20;        // SubChunk: pointer to the block storage object
  int legacy = 0x68;         // Block: pointer to the BlockLegacy
  int nameOff = 0xD0;        // BlockLegacy: std::string name
};

// ---------------------------------------------------------------- block names -> colours
struct BlockStyle { uint8_t r, g, b; bool air, water, plant; };
BlockStyle styleOfName(const std::string& name);

struct NameTable {
  std::vector<std::string> names; std::vector<BlockStyle> style;
  std::unordered_map<std::string, uint16_t> ids;
  uint16_t idOf(const std::string& n);
};

// ---------------------------------------------------------------- column surface
struct ChunkSurface {
  int cx = 0, cz = 0, minY = 0;
  int16_t top[256];     // absolute Y of the topmost non-air block, INT16_MIN = empty column; index x*16+z (game order)
  uint16_t id[256];     // NameTable id of that block
  ChunkSurface() { for (auto& t : top) t = INT16_MIN; for (auto& i : id) i = 0xFFFF; }
};

// Converts to Ampere's LODColumn (height above kWorldMinY, RGB565, index z*16+x). Pure function.
LODColumn toColumn(const ChunkSurface& s, const NameTable& names);

class Decoder {
 public:
  explicit Decoder(const Env& e) : mEnv(e) {}
  Layout layout; NameTable names;
  bool calibrated() const { return mCalibrated; }
  // Finds the real layout using a chunk that is fully generated. Tries the known offsets first, then scans.
  bool calibrate(uintptr_t chunk);
  // Reads one ready chunk. `unreadable` counts sub-chunks that could not be decoded. False = chunk unusable.
  bool surface(uintptr_t chunk, ChunkSurface& out, int& unreadable);
  int readMinY(uintptr_t chunk, int nSub) const;
  void setPtrTag(int t) { mEnv.ptrTag = t; mBlockId.clear(); }
  uint8_t state(uintptr_t chunk) const { uint8_t s = 0; mEnv.mem->read(chunk + layout.state, &s, 1); return s; }
  uint16_t idOfBlock(uint64_t block);   // NameTable id of a Block*; cached; "(?)" when unreadable

 private:
  struct Storage { bool ok = false, uniform = false; uint16_t one = 0; int bits = 0; std::vector<uint32_t> words; std::vector<uint16_t> ids; };
  bool readStorage(uint64_t st, Storage& s);
  int detectBits(const uint8_t* buf, size_t n) const;
  bool readSubVector(uintptr_t chunk, int subBeginOff, uint64_t& begin, int& count) const;
  bool collectBlocks(uintptr_t chunk, std::vector<uint64_t>& blocks) const;
  bool readName(uint64_t block, int legacyOff, int nameOff, std::string& out) const;
  Env mEnv; bool mCalibrated = false;
  std::unordered_map<uint64_t, uint16_t> mBlockId;   // Block* -> NameTable id
};

// ---------------------------------------------------------------- engine
// The game side, injectable for tests. SP16 mirrors libc++ shared_ptr<LevelChunk> (returned through x8).
struct SP16 {
  void* p; void* c;
  SP16() : p(nullptr), c(nullptr) {}
  SP16(const SP16& o) : p(o.p), c(o.c) {}
  ~SP16() {}   // ownership is managed by hand (release)
};
struct Ops {
  SP16 (*getOrLoad)(void* source, const void* pos, int mode, bool readOnly) = nullptr;   // ORIGINAL ChunkSource::getOrLoadChunk
  void (*release)(void* control) = nullptr;                                             // shared_ptr::reset on a control block
  long long (*nowUs)() = nullptr;                                                       // null = steady clock
};

struct Profile { const char* name; int tile, border, req, dec, release, pumpMs, stallMs, budgetUs; };
const Profile& profileFor(int speed);   // 0 = paused .. 5 = extreme

struct Stats { unsigned long generated = 0, tilesOk = 0, timeouts = 0, requestFail = 0, decodeFail = 0, requested = 0, skippedDim = 0; };

class Engine {
 public:
  Engine(const Env& env, const Ops& ops);
  std::function<void(const ChunkSurface&, const NameTable&)> deliver;   // called from the pump (game thread); must be quick

  // configuration (any thread)
  void setSpeed(int s) { mSpeed.store(s); }
  void setRadius(int chunks) { mRadius.store(chunks < 8 ? 8 : (chunks > 96 ? 96 : chunks)); }
  void setEnabled(bool e) { mEnabled.store(e); }
  void stop();   // disable and hand every held chunk back (mod disabled / world closing)
  void setMaxChunks(unsigned long n) { mMaxChunks = n; }

  // hook callbacks (game threads)
  void onGameRequest(void* source, int cx, int cz, int tid);   // after the game's own getOrLoadChunk(Main)
  bool shouldPump(void* source, bool viaRandom, int tid) const;
  void pump(void* source);
  void onShutdown(void* source);
  void onDtor(void* source);
  bool inPump() const;

  Stats stats() const { std::lock_guard<std::mutex> l(mMu); return mStats; }
  bool disabledByLayout() const { return mLayoutFailed.load(); }
  uintptr_t currentSource() const { return mMain.load(); }

 private:
  struct Held { int x, z; void* p; void* c; };
  static long long key(int x, int z) { return ((long long)x << 32) ^ (unsigned)z; }
  long long nowUs() const;
  void releaseAll(const char* why);
  void drainRelease(size_t maxN);
  void resetWorld();
  bool chooseTile();
  int ring(int x, int z) const;
  bool inCore(int x, int z) const;
  void harvest(Held& h);
  void noteView(int x, int z);
  bool readView(int& x0, int& z0, int& x1, int& z1) const;

  Env mEnv; Ops mOps; Decoder mDec;
  mutable std::mutex mMu;        // generator state; the pump only try_locks it
  std::atomic<bool> mEnabled{false}; std::atomic<int> mSpeed{2}, mRadius{32};
  std::atomic<uintptr_t> mMain{0}; std::atomic<int> mAuthTid{0};
  std::atomic<uintptr_t> mCand{0}; std::atomic<int> mCandCount{0};                        // a different source must be seen repeatedly before we follow it
  unsigned long mMaxChunks = 20000;

  mutable std::mutex mViewMu;
  int mWMinX = INT_MAX, mWMinZ = INT_MAX, mWMaxX = INT_MIN, mWMaxZ = INT_MIN; long long mWStart = 0;
  int mVMinX = 0, mVMinZ = 0, mVMaxX = 0, mVMaxZ = 0; bool mHasView = false;

  std::unordered_map<long long, Held> mHeld; std::vector<void*> mToRelease; std::set<long long> mHarvested;
  std::vector<std::pair<int, int>> mQueue; size_t mQueueIdx = 0;
  bool mTileActive = false; int mTx = 0, mTz = 0, mPtx = INT_MIN, mPtz = 0; long long mTileStart = 0;
  int mT = 6, mBorder = 4, mActiveSpeed = -1; long long mSumStates = -1, mLastProgress = 0, mLastPump = 0;
  std::set<long long> mTilesDone; bool mRadiusDone = false, mWrongDim = false; std::atomic<bool> mLayoutFailed{false};
  Stats mStats;
};

}  // namespace fl::pregen
