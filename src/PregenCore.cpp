#include "PregenCore.hpp"

#include <algorithm>
#include <cctype>

namespace fl::pregen {

namespace {
thread_local bool tInPump = false;
constexpr uint8_t kReadyState = 11;
uint64_t u64(const uint8_t* p) { uint64_t v; std::memcpy(&v, p, 8); return v; }

}  // namespace

// ================================================================ block styles
BlockStyle styleOfName(const std::string& full) {
  std::string n = full; auto c = n.find(':'); if (c != std::string::npos) n = n.substr(c + 1);
  auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
  auto S = [](int r, int g, int b, bool air = false, bool water = false, bool plant = false) { return BlockStyle{uint8_t(r), uint8_t(g), uint8_t(b), air, water, plant}; };
  if (n == "air" || n == "cave_air" || n == "void_air" || n == "light_block" || n == "structure_void" || n == "barrier") return S(0, 0, 0, true);
  if (n == "water" || n == "flowing_water" || n == "bubble_column") return S(48, 92, 190, false, true);
  if (n == "lava" || n == "flowing_lava") return S(220, 95, 20);
  // plants: the column top is the ground below them
  if (n == "tallgrass" || n == "short_grass" || n == "tall_grass" || n == "fern" || n == "large_fern" || n == "double_plant" || n == "seagrass" || n == "kelp" || n == "vine" ||
      n == "deadbush" || n == "dead_bush" || n == "sweet_berry_bush" || n == "short_dry_grass" || n == "tall_dry_grass" || n == "firefly_bush")
    return S(92, 148, 62, false, false, true);
  if (has("flower") || n == "dandelion" || n == "poppy" || n == "azure_bluet" || n == "cornflower" || n == "lily_of_the_valley" || n == "red_tulip" || n == "orange_tulip" ||
      n == "white_tulip" || n == "pink_tulip" || n == "oxeye_daisy" || n == "allium" || n == "blue_orchid" || n == "wither_rose" || n == "sunflower" || n == "lilac" ||
      n == "rose_bush" || n == "peony" || n == "torchflower" || n == "pink_petals" || n == "sapling" || has("_sapling") || n == "red_mushroom" || n == "brown_mushroom")
    return S(110, 150, 70, false, false, true);
  if (n == "grass_block" || n == "grass") return S(104, 160, 58);
  if (n == "grass_path" || n == "dirt_path") return S(148, 122, 66);
  if (n == "podzol") return S(92, 66, 36);
  if (n == "mycelium") return S(112, 96, 112);
  if (n == "farmland") return S(96, 66, 36);
  if (n == "mud" || n == "packed_mud" || n == "mud_bricks") return S(70, 56, 48);
  if (has("dirt") || n == "rooted_dirt" || n == "coarse_dirt") return S(121, 85, 58);
  if (n == "clay") return S(160, 165, 180);
  if (n == "red_sand" || has("red_sandstone")) return S(190, 102, 34);
  if (n == "sand" || has("sandstone")) return S(219, 207, 142);
  if (n == "gravel") return S(131, 126, 122);
  if (n == "snow" || n == "snow_layer" || n == "powder_snow" || n == "white_wool") return S(246, 249, 250);
  if (n == "ice") return S(145, 185, 245);
  if (n == "packed_ice") return S(135, 170, 235);
  if (n == "blue_ice") return S(110, 160, 245);
  if (has("cherry_leaves")) return S(232, 160, 192);
  if (has("leaves")) return S(54, 116, 40);
  if (has("_log") || has("_wood") || has("stem") || n == "log" || n == "log2") return S(102, 82, 50);
  if (has("planks")) return S(160, 130, 78);
  if (n == "netherrack" || has("nether_brick")) return S(112, 46, 46);
  if (has("crimson")) return S(130, 36, 60);
  if (has("warped")) return S(30, 120, 118);
  if (n == "soul_sand" || n == "soul_soil") return S(84, 66, 54);
  if (n == "basalt" || has("blackstone")) return S(58, 56, 62);
  if (n == "obsidian" || n == "crying_obsidian") return S(22, 12, 40);
  if (n == "bedrock") return S(60, 60, 60);
  if (has("terracotta") || has("hardened_clay")) return S(152, 92, 66);
  if (has("deepslate")) return S(76, 76, 82);
  if (n == "tuff") return S(108, 109, 102);
  if (n == "calcite") return S(224, 224, 220);
  if (n == "dripstone_block" || n == "pointed_dripstone") return S(134, 107, 92);
  if (has("glass")) return S(172, 205, 214);
  if (n == "stone" || has("cobblestone") || n == "andesite" || n == "diorite" || n == "granite" || has("_ore") || has("stone")) return S(126, 126, 126);
  if (has("moss")) return S(80, 110, 40);
  if (has("magma")) return S(150, 60, 20);
  if (n == "(null)" || n == "(?)") return S(128, 128, 128);
  return S(128, 128, 128);
}

uint16_t NameTable::idOf(const std::string& n) {
  auto it = ids.find(n); if (it != ids.end()) return it->second;
  uint16_t id = uint16_t(names.size()); names.push_back(n); style.push_back(styleOfName(n)); ids.emplace(n, id); return id;
}

LODColumn toColumn(const ChunkSurface& s, const NameTable& nt) {
  LODColumn c; c.cx = s.cx; c.cz = s.cz; c.flags = 0;
  for (int x = 0; x < 16; ++x)
    for (int z = 0; z < 16; ++z) {
      const int gi = x * 16 + z, ai = z * 16 + x;
      if (s.top[gi] == INT16_MIN || s.id[gi] >= nt.style.size()) { c.height[ai] = 0; c.color[ai] = 0; continue; }
      const BlockStyle& st = nt.style[s.id[gi]];
      int top = int(s.top[gi]) + (st.plant ? 0 : 1);                  // block top face; plants vanish into the ground below
      c.height[ai] = uint16_t(std::clamp(top - kWorldMinY, 1, kWorldHeight));
      c.color[ai] = packRGB565(st.r, st.g, st.b);
    }
  c.deriveOccupancyFromHeight(); c.computeBiomeColor();
  return c;
}

// ================================================================ decoder
// Reads up to `cap` bytes at `addr`, falling back to smaller sizes: a small heap object near the end of a mapped page cannot be read at full size.
static size_t readBest(const Mem& m, uint64_t addr, uint8_t* buf, size_t cap) {
  static const size_t kSizes[] = {0x2200, 0x1000, 0x400, 0x100, 0x40, 0x10};
  for (size_t n : kSizes) if (n <= cap && m.read(addr, buf, n)) return n;
  return 0;
}
bool Decoder::readName(uint64_t block, int legacyOff, int nameOff, std::string& out) const {
  uint8_t b[8];
  if (!mEnv.mem->read(block + uint64_t(legacyOff), b, 8)) return false;
  uint64_t legacy = u64(b);
  if (!mEnv.isHeap(legacy)) return false;
  uint8_t s[24];
  if (!mEnv.mem->read(legacy + uint64_t(nameOff), s, 24)) return false;
  size_t len; char buf[128];
  if (s[0] & 1) {                                   // libc++ long string: cap|1, size, data*
    len = size_t(u64(s + 8)); uint64_t data = u64(s + 16);
    if (len < 3 || len > 100 || !mEnv.mem->read(data, buf, len)) return false;
  } else {                                          // short string: size<<1 in byte 0, chars from byte 1
    len = s[0] >> 1; if (len < 3 || len > 22) return false;
    std::memcpy(buf, s + 1, len);
  }
  for (size_t i = 0; i < len; ++i) if (buf[i] < 0x20 || buf[i] > 0x7e) return false;
  out.assign(buf, len); return true;
}

uint16_t Decoder::idOfBlock(uint64_t block) {
  auto it = mBlockId.find(block); if (it != mBlockId.end()) return it->second;
  std::string n;
  uint16_t id;
  if (block == 0) id = names.idOf("(null)");
  else if (!mEnv.isHeap(block) || !readName(block, layout.legacy, layout.nameOff, n)) id = names.idOf("(?)");
  else id = names.idOf(n);
  mBlockId.emplace(block, id); return id;
}

int Decoder::detectBits(const uint8_t* buf, size_t n) const {
  static const int kBits[] = {1, 2, 3, 4, 5, 6, 8, 16};
  auto palStart = [](int bits) { int per = 32 / bits, nw = (4096 + per - 1) / per; return size_t((8 + nw * 4 + 7) & ~7); };
  for (int pass = 0; pass < 2; ++pass)
    for (int bits : kBits) {
      size_t P = palStart(bits);
      if (P + 16 > n) continue;
      uint64_t q0 = u64(buf + P), q1 = u64(buf + P + 8);
      if (!(mEnv.isHeap(q0) && (mEnv.isHeap(q1) || q1 == 0))) continue;
      if (pass == 0) {   // stronger test: the entry count sits right after the inline palette array
        size_t co = P + 8 * (size_t(1) << bits);
        if (co + 8 > n) continue;
        uint64_t cnt = u64(buf + co); if (cnt < 1 || cnt > (uint64_t(1) << bits)) continue;
      }
      return bits;
    }
  return 0;
}

bool Decoder::readStorage(uint64_t st, Storage& s) {
  uint8_t buf[0x2200]; const size_t n = readBest(*mEnv.mem, st, buf, sizeof buf);
  if (n < 16) return false;
  uint64_t vptr = u64(buf);
  if (mEnv.uniformVt && vptr == mEnv.uniformVt) { s.uniform = true; s.one = idOfBlock(u64(buf + 8)); s.ok = true; return true; }
  if (!mEnv.isLib(vptr)) return false;
  int bits = detectBits(buf, n); if (!bits) return false;
  s.bits = bits;
  int per = 32 / bits, nw = (4096 + per - 1) / per;
  size_t P = size_t((8 + nw * 4 + 7) & ~7);
  if (size_t(8 + nw * 4) > n) return false;                  // the index words must have been read in full
  s.words.resize(size_t(nw)); std::memcpy(s.words.data(), buf + 8, size_t(nw) * 4);
  size_t maxE = std::min<size_t>(size_t(1) << bits, (n - P) / 8);
  s.ids.reserve(maxE);
  for (size_t k = 0; k < maxE; ++k) s.ids.push_back(idOfBlock(u64(buf + P + 8 * k)));
  s.ok = true; return true;
}

bool Decoder::readSubVector(uintptr_t chunk, int off, uint64_t& begin, int& count) const {
  uint8_t b[16];
  if (!mEnv.mem->read(chunk + uintptr_t(off), b, 16)) return false;
  uint64_t lo = u64(b), hi = u64(b + 8);
  if (hi <= lo || !mEnv.isHeap(lo)) return false;
  uint64_t span = (hi & 0x00FFFFFFFFFFFFFFull) - (lo & 0x00FFFFFFFFFFFFFFull);
  if (span % uint64_t(layout.subSize) != 0) return false;
  uint64_t cnt = span / uint64_t(layout.subSize);
  if (cnt < 1 || cnt > 40) return false;
  begin = lo; count = int(cnt); return true;
}

int Decoder::readMinY(uintptr_t chunk, int nSub) const {
  uint8_t b[8];
  if (mEnv.mem->read(chunk + uintptr_t(layout.dimPtr), b, 8)) {
    uint64_t d = u64(b);
    int16_t v;
    if (mEnv.isHeap(d) && mEnv.mem->read(d + uint64_t(layout.dimMinY), &v, 2) && v % 16 == 0 && v >= -2048 && v <= 2048) return v;
  }
  return nSub == 24 ? -64 : 0;   // overworld has 24 sub-chunks starting at -64; the other dimensions start at 0
}

bool Decoder::surface(uintptr_t chunk, ChunkSurface& out, int& unreadable) {
  unreadable = 0;
  uint64_t begin; int cnt;
  if (!readSubVector(chunk, layout.subBegin, begin, cnt)) return false;
  int32_t pos[2];
  if (!mEnv.mem->read(chunk + uintptr_t(layout.pos), pos, 8)) return false;
  out = ChunkSurface(); out.cx = pos[0]; out.cz = pos[1]; out.minY = readMinY(chunk, cnt);
  std::vector<Storage> st; st.resize(size_t(cnt));
  for (int i = 0; i < cnt; ++i) {
    uint8_t p[8];
    if (!mEnv.mem->read(begin + uint64_t(i) * uint64_t(layout.subSize) + uint64_t(layout.storage), p, 8) || !readStorage(u64(p), st[size_t(i)])) ++unreadable;
  }
  if (unreadable == cnt) return false;
  for (int x = 0; x < 16; ++x)
    for (int z = 0; z < 16; ++z) {
      const int ci = x * 16 + z;
      for (int sub = cnt - 1; sub >= 0; --sub) {
        const Storage& s = st[size_t(sub)]; if (!s.ok) continue;
        int found = -1;
        for (int y = 15; y >= 0; --y) {
          uint16_t id;
          if (s.uniform) id = s.one;
          else {
            const int idx = x * 256 + z * 16 + y, per = 32 / s.bits;
            const uint32_t w = s.words[size_t(idx / per)];
            const size_t k = (w >> ((idx % per) * s.bits)) & ((1u << s.bits) - 1u);
            id = k < s.ids.size() ? s.ids[k] : names.idOf("(?)");
          }
          if (!names.style[id].air) { out.top[ci] = int16_t(out.minY + sub * 16 + y); out.id[ci] = id; found = y; break; }
        }
        if (found >= 0) break;
      }
    }
  return true;
}

bool Decoder::collectBlocks(uintptr_t chunk, std::vector<uint64_t>& blocks) const {
  uint64_t begin; int cnt;
  if (!readSubVector(chunk, layout.subBegin, begin, cnt)) return false;
  for (int i = 0; i < cnt && blocks.size() < 48; ++i) {
    uint8_t p[8];
    if (!mEnv.mem->read(begin + uint64_t(i) * uint64_t(layout.subSize) + uint64_t(layout.storage), p, 8)) continue;
    uint64_t st = u64(p);
    uint8_t buf[0x2200]; const size_t n = readBest(*mEnv.mem, st, buf, sizeof buf);
    if (n < 16) continue;
    uint64_t vptr = u64(buf);
    if (mEnv.uniformVt && vptr == mEnv.uniformVt) { uint64_t q = u64(buf + 8); if (mEnv.isHeap(q) && std::find(blocks.begin(), blocks.end(), q) == blocks.end()) blocks.push_back(q); continue; }
    if (!mEnv.isLib(vptr)) continue;
    int bits = detectBits(buf, n); if (!bits) continue;
    int per = 32 / bits, nw = (4096 + per - 1) / per; size_t P = size_t((8 + nw * 4 + 7) & ~7);
    for (size_t k = 0; k < (size_t(1) << bits) && P + 8 * (k + 1) <= n && blocks.size() < 48; ++k) {
      uint64_t q = u64(buf + P + 8 * k);
      if (mEnv.isHeap(q) && std::find(blocks.begin(), blocks.end(), q) == blocks.end()) blocks.push_back(q);
    }
  }
  return !blocks.empty();
}

bool Decoder::calibrate(uintptr_t chunk) {
  mCalibrated = false; mBlockId.clear();
  Layout want = layout;
  std::vector<int> subOffs = {0x1C8, 0x180}; for (int o = 0x100; o <= 0x300; o += 8) if (o != 0x1C8 && o != 0x180) subOffs.push_back(o);
  std::vector<int> stOffs = {0x20}; for (int o = 0; o <= 0x60; o += 8) if (o != 0x20) stOffs.push_back(o);
  for (int so : subOffs) {
    uint64_t begin; int cnt;
    layout.subBegin = so;
    if (!readSubVector(chunk, so, begin, cnt)) continue;
    for (int sto : stOffs) {
      int good = 0;
      for (int i = 0; i < cnt; ++i) {
        uint8_t p[8], big[0x2200];
        if (!mEnv.mem->read(begin + uint64_t(i) * uint64_t(layout.subSize) + uint64_t(sto), p, 8)) continue;
        uint64_t st = u64(p);
        if (!mEnv.isHeap(st)) continue;
        const size_t n = readBest(*mEnv.mem, st, big, sizeof big);
        if (n < 16) continue;
        uint64_t vptr = u64(big);
        if (mEnv.uniformVt && vptr == mEnv.uniformVt) { ++good; continue; }
        if (!mEnv.isLib(vptr)) continue;
        if (detectBits(big, n)) ++good;
      }
      if (good * 2 < cnt || good == 0) continue;
      layout.storage = sto;
      std::vector<uint64_t> blocks;
      if (!collectBlocks(chunk, blocks)) continue;
      // Names: known offsets first, then a scan. A hit needs >= 80% readable names and the literal "minecraft:air".
      std::vector<std::pair<int, int>> cands = {{0x68, 0xD0}};
      for (int lo = 0; lo <= 0xC0; lo += 8) for (int no = 0; no <= 0x400; no += 8) if (!(lo == 0x68 && no == 0xD0)) cands.push_back({lo, no});
      for (auto [lo, no] : cands) {
        int okN = 0; bool air = false; std::string nm;
        for (uint64_t b : blocks) if (readName(b, lo, no, nm) && nm.find(':') != std::string::npos) { ++okN; if (nm == "minecraft:air") air = true; }
        if (air && okN * 5 >= int(blocks.size()) * 4 && okN >= 2) {
          layout.legacy = lo; layout.nameOff = no; mBlockId.clear(); mCalibrated = true; return true;
        }
      }
    }
  }
  layout = want; return false;
}

// ================================================================ profiles
const Profile& profileFor(int speed) {
  static const Profile k[6] = {
      // name            tile border req  dec release pumpMs stallMs budgetUs
      {"paused",          6, 4,   0,   0,   0, 50, 15000,     0},
      {"light",           6, 4,   8,   4,  12, 50, 12000,  3000},
      {"normal",          8, 5,  16,   8,  24, 33,  8000,  5000},
      {"fast",           12, 5,  32,  16,  48, 20,  6000,  8000},
      {"very fast",      16, 5,  64,  32,  96, 10,  5000, 12000},
      {"extreme",        20, 5, 128,  64, 192,  5,  4000, 20000},
  };
  return k[speed < 0 ? 0 : (speed > 5 ? 5 : speed)];
}

// ================================================================ engine
Engine::Engine(const Env& env, const Ops& ops) : mEnv(env), mOps(ops), mDec(env) {}
long long Engine::nowUs() const {
  if (mOps.nowUs) return mOps.nowUs();
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
bool Engine::inPump() const { return tInPump; }

void Engine::noteView(int x, int z) {
  std::unique_lock<std::mutex> l(mViewMu, std::try_to_lock); if (!l.owns_lock()) return;
  const long long t = nowUs() / 1000;
  if (!mWStart) mWStart = t;
  mWMinX = std::min(mWMinX, x); mWMaxX = std::max(mWMaxX, x); mWMinZ = std::min(mWMinZ, z); mWMaxZ = std::max(mWMaxZ, z);
  if (t - mWStart > 4000 || !mHasView) {
    mVMinX = mWMinX; mVMaxX = mWMaxX; mVMinZ = mWMinZ; mVMaxZ = mWMaxZ; mHasView = true;
    if (t - mWStart > 4000) { mWMinX = mWMinZ = INT_MAX; mWMaxX = mWMaxZ = INT_MIN; mWStart = t; }
  }
}
bool Engine::readView(int& x0, int& z0, int& x1, int& z1) const {
  std::lock_guard<std::mutex> l(mViewMu); x0 = mVMinX; z0 = mVMinZ; x1 = mVMaxX; z1 = mVMaxZ; return mHasView;
}

void Engine::drainRelease(size_t maxN) {
  size_t n = 0;
  while (!mToRelease.empty() && n < maxN) { if (mOps.release) mOps.release(mToRelease.back()); mToRelease.pop_back(); ++n; }
}
void Engine::releaseAll(const char* why) {
  const size_t n = mHeld.size();
  for (auto& kv : mHeld) if (kv.second.c) mToRelease.push_back(kv.second.c);
  mHeld.clear(); mQueue.clear(); mQueueIdx = 0; mTileActive = false;
  drainRelease(size_t(-1));
  if (n) FL_LOGI("pregen: released {} held chunks ({})", n, why);
}
void Engine::resetWorld() {
  mTilesDone.clear(); mHarvested.clear(); mRadiusDone = false; mPtx = INT_MIN; mWrongDim = false;
  std::lock_guard<std::mutex> l(mViewMu);
  mHasView = false; mWMinX = mWMinZ = INT_MAX; mWMaxX = mWMaxZ = INT_MIN; mWStart = 0;
}

void Engine::onGameRequest(void* source, int cx, int cz, int tid) {
  const uintptr_t s = reinterpret_cast<uintptr_t>(source), cur = mMain.load();
  if (cur == s) { mCand.store(0); noteView(cx, cz); return; }
  std::lock_guard<std::mutex> l(mMu);                     // rare path: first adoption or a dimension change
  if (mMain.load() == s) return;
  if (mMain.load() == 0) { mDec.setPtrTag(int(s >> 56)); mMain.store(s); mAuthTid.store(tid); mCand.store(0); FL_LOGI("pregen: following chunk source {:x} (first request ({},{}))", s, cx, cz); noteView(cx, cz); return; }
  if (mCand.load() == s) mCandCount.fetch_add(1); else { mCand.store(s); mCandCount.store(1); }
  if (mCandCount.load() >= 24) {                                 // the game now talks to another source: dimension change
    FL_LOGI("pregen: the game switched chunk source {:x} -> {:x}; restarting for the new dimension", mMain.load(), s);
    releaseAll("dimension changed"); resetWorld();
    mDec.setPtrTag(int(s >> 56)); mMain.store(s); mAuthTid.store(tid); mCand.store(0); mCandCount.store(0); noteView(cx, cz);
  }
}

void Engine::stop() {
  mEnabled.store(false);
  std::lock_guard<std::mutex> l(mMu);
  releaseAll("stopped");
}

bool Engine::shouldPump(void* source, bool viaRandom, int tid) const {
  if (!mEnabled.load() || tInPump || reinterpret_cast<uintptr_t>(source) != mMain.load()) return false;
  return !viaRandom || tid == mAuthTid.load();
}

void Engine::onShutdown(void* source) {
  if (!source || reinterpret_cast<uintptr_t>(source) != mMain.load()) return;
  std::lock_guard<std::mutex> l(mMu);
  releaseAll("leaving the world"); resetWorld(); mMain.store(0); mCand.store(0);
}
void Engine::onDtor(void* source) {
  if (reinterpret_cast<uintptr_t>(source) != mMain.load()) return;
  std::lock_guard<std::mutex> l(mMu);
  // The source is dying without shutdown(): releasing chunks now could touch freed state. Abandon them on purpose.
  if (!mHeld.empty() || !mToRelease.empty()) FL_LOGW("pregen: chunk source destroyed with {} held chunks and no shutdown; abandoning them", mHeld.size() + mToRelease.size());
  mHeld.clear(); mToRelease.clear(); mQueue.clear(); mQueueIdx = 0; mTileActive = false;
  resetWorld(); mMain.store(0); mCand.store(0);
}

int Engine::ring(int x, int z) const {
  const int x0 = mTx * mT, x1 = x0 + mT - 1, z0 = mTz * mT, z1 = z0 + mT - 1;
  const int dx = x < x0 ? x0 - x : (x > x1 ? x - x1 : 0), dz = z < z0 ? z0 - z : (z > z1 ? z - z1 : 0);
  return std::max(dx, dz);
}
bool Engine::inCore(int x, int z) const { return ring(x, z) == 0; }

bool Engine::chooseTile() {
  int x0, z0, x1, z1;
  if (!readView(x0, z0, x1, z1)) return false;
  const int cx = (x0 + x1) / 2, cz = (z0 + z1) / 2, T = mT, radius = mRadius.load();
  const int ctx = floorDiv(cx, T), ctz = floorDiv(cz, T), R = radius / T + 1;
  long long best = LLONG_MAX; int btx = 0, btz = 0;
  for (int dx = -R; dx <= R; ++dx)
    for (int dz = -R; dz <= R; ++dz) {
      const int tx = ctx + dx, tz = ctz + dz;
      const int mx = tx * T + T / 2 - cx, mz = tz * T + T / 2 - cz;
      if ((long long)mx * mx + (long long)mz * mz > (long long)radius * radius) continue;
      if (mTilesDone.count(key(tx, tz))) continue;
      bool all = true;                                    // core already fully harvested (e.g. the tile size changed)
      for (int x = tx * T; all && x < tx * T + T; ++x) for (int z = tz * T; z < tz * T + T; ++z) if (!mHarvested.count(key(x, z))) { all = false; break; }
      if (all) continue;
      if (tx * T >= x0 && tx * T + T - 1 <= x1 && tz * T >= z0 && tz * T + T - 1 <= z1) continue;   // already inside the player's view
      const int rg = std::max(std::abs(dx), std::abs(dz));
      const int nb = mPtx == INT_MIN ? 0 : std::max(std::abs(tx - mPtx), std::abs(tz - mPtz));
      const long long sc = (long long)rg * 100000 + nb;
      if (sc < best) { best = sc; btx = tx; btz = tz; }
    }
  if (best == LLONG_MAX) return false;
  mTx = btx; mTz = btz; mPtx = btx; mPtz = btz; mTileActive = true; mTileStart = nowUs() / 1000;
  mSumStates = -1; mLastProgress = mTileStart;
  const int B = mBorder;
  for (auto it = mHeld.begin(); it != mHeld.end();) {     // keep what still serves this tile, release the rest gradually
    if (ring(it->second.x, it->second.z) > B) { if (it->second.c) mToRelease.push_back(it->second.c); it = mHeld.erase(it); } else ++it;
  }
  mQueue.clear(); mQueueIdx = 0;
  for (int a = 0; a <= B; ++a)                            // request from the core outwards
    for (int x = btx * T - B; x <= btx * T + T - 1 + B; ++x)
      for (int z = btz * T - B; z <= btz * T + T - 1 + B; ++z)
        if (ring(x, z) == a && !mHeld.count(key(x, z))) mQueue.push_back({x, z});
  return true;
}

void Engine::harvest(Held& h) {
  if (!mDec.calibrated()) {
    if (!mDec.calibrate(reinterpret_cast<uintptr_t>(h.p))) {
      mLayoutFailed.store(true);
      FL_LOGE("pregen: could not calibrate the LevelChunk/SubChunk/Block layout on this game build; chunk pre-generation is off");
      return;
    }
    const Layout& l = mDec.layout;
    FL_LOGI("pregen: layout calibrated: subChunks@+{:x} storage@+{:x} block->legacy@+{:x} name@+{:x}", l.subBegin, l.storage, l.legacy, l.nameOff);
  }
  ChunkSurface s; int unread = 0;
  if (!mDec.surface(reinterpret_cast<uintptr_t>(h.p), s, unread) || s.cx != h.x || s.cz != h.z) {
    if (++mStats.decodeFail <= 5) FL_LOGW("pregen: chunk ({},{}) is ready but could not be decoded (reads ({},{}))", h.x, h.z, s.cx, s.cz);
    return;
  }
  if (s.minY != kWorldMinY) {                             // not the overworld: never let it into the overworld LOD cache
    ++mStats.skippedDim; mWrongDim = true; return;
  }
  ++mStats.generated;
  if (deliver) deliver(s, mDec.names);
}

void Engine::pump(void* source) {
  if (!mEnabled.load() || reinterpret_cast<uintptr_t>(source) != mMain.load() || mLayoutFailed.load()) return;
  const int speed = mSpeed.load();
  const Profile& P = profileFor(speed);
  long long nowMs = nowUs() / 1000;
  if (nowMs - mLastPump < P.pumpMs) return;
  std::unique_lock<std::mutex> lk(mMu, std::try_to_lock);
  if (!lk.owns_lock()) return;
  if (nowMs - mLastPump < P.pumpMs || reinterpret_cast<uintptr_t>(source) != mMain.load()) return;
  mLastPump = nowMs;
  static long long lastDiagMs = 0;
  if (nowMs - lastDiagMs >= 10000) {
    lastDiagMs = nowMs;
    int vx0, vz0, vx1, vz1;
    const bool haveView = readView(vx0, vz0, vx1, vz1);
    if (haveView) FL_LOGI("pregen: runtime pump active; source={:x} speed={} view=({},{}..{},{}); held={} queue={}/{} generated={} requested={} decodeFail={} requestFail={} tiles={}",
      reinterpret_cast<uintptr_t>(source), speed, vx0, vz0, vx1, vz1, mHeld.size(), mQueueIdx, mQueue.size(), mStats.generated, mStats.requested, mStats.decodeFail, mStats.requestFail, mStats.tilesOk);
    else FL_LOGI("pregen: runtime pump active; source={:x} speed={} but player-view bounds are unavailable; held={} generated={} requested={}",
      reinterpret_cast<uintptr_t>(source), speed, mHeld.size(), mStats.generated, mStats.requested);
  }
  const long long us0 = nowUs();
  tInPump = true;
  struct Reset { ~Reset() { tInPump = false; } } reset;

  if (speed <= 0 || mWrongDim) {                          // paused, or not the overworld: hold nothing and request nothing
    if (!mHeld.empty() || !mToRelease.empty() || mTileActive) releaseAll(mWrongDim ? "not the overworld" : "paused");
    return;
  }
  drainRelease(size_t(P.release));
  if (!mTileActive && (mActiveSpeed != speed || mT != P.tile)) {
    if (mT != P.tile) mTilesDone.clear();
    mT = P.tile; mBorder = P.border; mActiveSpeed = speed;
    FL_LOGI("pregen: profile '{}' (core {}x{}, border {})", P.name, mT, mT, mBorder);
  }
  if (!mTileActive && !mRadiusDone && mStats.generated < mMaxChunks && mToRelease.size() < 64) {
    if (!chooseTile()) {
      int a, b, c, d;
      if (readView(a, b, c, d)) { mRadiusDone = true; releaseAll("radius complete"); FL_LOGI("pregen: radius of {} chunks complete ({} tiles)", mRadius.load(), mTilesDone.size()); }
    }
  }
  if (!mTileActive) { if (mStats.requested == 0 && nowMs - lastDiagMs < 1000) FL_LOGI("pregen: pump has no active tile yet (waiting for player-view bounds)"); return; }

  for (int k = 0; k < P.req && mQueueIdx < mQueue.size() && (k == 0 || nowUs() - us0 < P.budgetUs / 2); ++k, ++mQueueIdx) {   // 1) requests
    int pos[2] = {mQueue[mQueueIdx].first, mQueue[mQueueIdx].second};
    const long long hk = key(pos[0], pos[1]);
    if (mHeld.count(hk)) continue;
    SP16 r = mOps.getOrLoad(source, pos, 1 /* deferred */, false);
    ++mStats.requested;
    if (!r.p) {
      if (r.c && mOps.release) mOps.release(r.c);
      if (++mStats.requestFail <= 5) FL_LOGW("pregen: getOrLoadChunk({},{}) returned null", pos[0], pos[1]);
      mHeld[hk] = {pos[0], pos[1], nullptr, nullptr};
    } else mHeld[hk] = {pos[0], pos[1], r.p, r.c};
  }
  int dec = 0, missingCore = 0; long long sum = 0;        // 2) harvest every held chunk that reached the ready state
  for (auto& kv : mHeld) {
    Held& h = kv.second;
    const uint8_t st = h.p ? mDec.state(reinterpret_cast<uintptr_t>(h.p)) : 0;
    sum += st;
    bool done = !h.p || mHarvested.count(kv.first);
    if (!done && st >= kReadyState && dec < P.dec && (dec == 0 || nowUs() - us0 < P.budgetUs)) {
      harvest(h); if (mLayoutFailed.load() || mWrongDim) break;
      mHarvested.insert(kv.first); done = true; ++dec;
    }
    if (!done && inCore(h.x, h.z)) ++missingCore;
  }
  if (mLayoutFailed.load() || mWrongDim) { releaseAll(mWrongDim ? "not the overworld" : "layout unknown"); return; }
  if (sum != mSumStates) { mSumStates = sum; mLastProgress = nowMs; }
  const bool allRequested = mQueueIdx >= mQueue.size();
  if (allRequested && missingCore == 0) {
    ++mStats.tilesOk; mTilesDone.insert(key(mTx, mTz)); mTileActive = false;   // the held chunks stay; the next tile decides what to release
  } else if (allRequested && nowMs - mLastProgress > P.stallMs) {
    ++mStats.timeouts;
    int bestCore = 0;
    for (auto& kv : mHeld) if (inCore(kv.second.x, kv.second.z) && kv.second.p) bestCore = std::max(bestCore, int(mDec.state(reinterpret_cast<uintptr_t>(kv.second.p))));
    FL_LOGW("pregen: no progress for {} s on tile ({},{}): {} core chunks below state {} (best {})", P.stallMs / 1000, mTx, mTz, missingCore, int(kReadyState), bestCore);
    mTilesDone.insert(key(mTx, mTz));
    if (bestCore < kReadyState && mBorder < 7) { ++mBorder; mTilesDone.erase(key(mTx, mTz)); FL_LOGI("pregen: border raised to {} rings", mBorder); }   // retry with more border
    mTileActive = false;
  }
}

}  // namespace fl::pregen
