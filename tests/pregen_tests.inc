// Chunk pre-generation tests: a synthetic "game memory" (chunks, sub-chunk storages, blocks, names) lets the decoder, the layout
// calibration and the whole engine run on the host. Included from host_tests.cpp.
#include "../src/PregenCore.hpp"
#include <map>

namespace pgt {
using namespace fl::pregen;

struct Arena : Mem {
  std::vector<uint8_t> buf; size_t used = 0; uint8_t lib[0x1000] = {};
  explicit Arena(size_t mb = 8) : buf(mb << 20) {}
  uintptr_t lo() const { return reinterpret_cast<uintptr_t>(buf.data()); }
  uint8_t* alloc(size_t n) { used = (used + 15) & ~size_t(15); uint8_t* p = buf.data() + used; used += n; std::memset(p, 0, n); return p; }
  uintptr_t libAddr(int i) const { return reinterpret_cast<uintptr_t>(lib) + 16 + size_t(i) * 8; }
  bool read(uintptr_t a, void* dst, size_t n) const override {
    if (a < lo() || a + n > lo() + used) return false; std::memcpy(dst, reinterpret_cast<void*>(a), n); return true;
  }
  Env env() const { Env e; e.mem = this; e.libLo = reinterpret_cast<uintptr_t>(lib); e.libHi = e.libLo + sizeof lib; e.uniformVt = libAddr(1); e.heapMin = lo(); e.ptrTag = -1; return e; }
};
template <class T> void put(uint8_t* base, size_t off, T v) { std::memcpy(base + off, &v, sizeof v); }

struct World {
  Arena& A; Layout L; std::map<std::string, uint8_t*> blocks;
  explicit World(Arena& a, Layout l = {}) : A(a), L(l) {}
  uint8_t* block(const std::string& name) {
    auto it = blocks.find(name); if (it != blocks.end()) return it->second;
    uint8_t* b = A.alloc(0x100); uint8_t* leg = A.alloc(0x400);
    put<uint64_t>(b, size_t(L.legacy), reinterpret_cast<uint64_t>(leg));
    uint8_t* s = leg + L.nameOff;
    if (name.size() <= 22) { s[0] = uint8_t(name.size() << 1); std::memcpy(s + 1, name.data(), name.size()); }
    else { uint8_t* d = A.alloc(name.size() + 1); std::memcpy(d, name.data(), name.size()); put<uint64_t>(s, 0, uint64_t(name.size() + 1) | 1); put<uint64_t>(s, 8, name.size()); put<uint64_t>(s, 16, reinterpret_cast<uint64_t>(d)); }
    blocks[name] = b; return b;
  }
  // topY(x,z) = Y of the highest solid block, `top` names it; air above. Water above `seaY` is not modelled.
  uint8_t* chunk(int cx, int cz, int minY, int nSub, int state, const std::function<int(int, int)>& topY, const std::function<std::string(int, int)>& topName) {
    uint8_t* c = A.alloc(0x400);
    put<uint8_t>(c, size_t(L.state), uint8_t(state)); put<int32_t>(c, size_t(L.pos), cx); put<int32_t>(c, size_t(L.pos) + 4, cz);
    uint8_t* dim = A.alloc(0x200); put<int16_t>(dim, size_t(L.dimMinY), int16_t(minY)); put<uint64_t>(c, size_t(L.dimPtr), reinterpret_cast<uint64_t>(dim));
    uint8_t* subs = A.alloc(size_t(nSub) * size_t(L.subSize));
    for (int s = 0; s < nSub; ++s) {
      const int y0 = minY + s * 16; bool allAir = true, allStone = true;
      for (int x = 0; x < 16; ++x) for (int z = 0; z < 16; ++z) { int t = topY(x, z); if (t >= y0) allAir = false; if (t < y0 + 15 || topName(x, z) != "minecraft:stone") allStone = false; }
      uint8_t* st;
      if (allAir || allStone) { st = A.alloc(0x40); put<uint64_t>(st, 0, A.env().uniformVt); put<uint64_t>(st, 8, reinterpret_cast<uint64_t>(block(allAir ? "minecraft:air" : "minecraft:stone"))); }
      else {
        const int bits = 4, per = 8, nw = 512; const size_t P = size_t((8 + nw * 4 + 7) & ~7);
        st = A.alloc(0x2200); put<uint64_t>(st, 0, A.libAddr(2));
        std::vector<std::string> pal = {"minecraft:air", "minecraft:stone"}; auto idxOf = [&](const std::string& n) { for (size_t i = 0; i < pal.size(); ++i) if (pal[i] == n) return int(i); pal.push_back(n); return int(pal.size() - 1); };
        for (int x = 0; x < 16; ++x) for (int z = 0; z < 16; ++z) for (int y = 0; y < 16; ++y) {
          const int wy = y0 + y, t = topY(x, z); int k = wy > t ? 0 : (wy == t ? idxOf(topName(x, z)) : 1);
          const int idx = x * 256 + z * 16 + y; uint32_t w; std::memcpy(&w, st + 8 + 4 * (idx / per), 4); w |= uint32_t(k) << ((idx % per) * bits); std::memcpy(st + 8 + 4 * (idx / per), &w, 4);
        }
        for (size_t i = 0; i < pal.size(); ++i) put<uint64_t>(st, P + 8 * i, reinterpret_cast<uint64_t>(block(pal[i])));
        put<uint64_t>(st, P + 8 * (size_t(1) << bits), pal.size());
      }
      put<uint64_t>(subs, size_t(s) * size_t(L.subSize) + size_t(L.storage), reinterpret_cast<uint64_t>(st));
    }
    put<uint64_t>(c, size_t(L.subBegin), reinterpret_cast<uint64_t>(subs)); put<uint64_t>(c, size_t(L.subBegin) + 8, reinterpret_cast<uint64_t>(subs) + uint64_t(nSub) * uint64_t(L.subSize));
    return c;
  }
};

inline int terrainY(int cx, int cz, int x, int z) { return 63 + ((cx * 16 + x) / 4 + (cz * 16 + z) / 8) % 5; }
inline std::string terrainName(int cx, int cz, int x, int z) { return ((cx + cz + x) & 3) == 0 ? "minecraft:sand" : "minecraft:grass_block"; }

static void testDecoder() {
  for (int variant = 0; variant < 2; ++variant) {
    Arena A; Layout L; if (variant) { L.subBegin = 0x240; L.storage = 0x28; L.legacy = 0x70; L.nameOff = 0xE8; }
    World w(A, L);
    uint8_t* c = w.chunk(3, -2, -64, 24, 11, [](int x, int z) { return terrainY(3, -2, x, z); }, [](int x, int z) { return terrainName(3, -2, x, z); });
    Decoder d(A.env());
    if (variant == 0) CHECK(d.calibrate(reinterpret_cast<uintptr_t>(c)) && d.layout.subBegin == 0x1C8 && d.layout.storage == 0x20 && d.layout.legacy == 0x68 && d.layout.nameOff == 0xD0);
    else CHECK(d.calibrate(reinterpret_cast<uintptr_t>(c)) && d.layout.subBegin == 0x240 && d.layout.storage == 0x28 && d.layout.legacy == 0x70 && d.layout.nameOff == 0xE8);
    ChunkSurface s; int unread = -1;
    CHECK(d.surface(reinterpret_cast<uintptr_t>(c), s, unread) && unread == 0);
    CHECK(s.cx == 3 && s.cz == -2 && s.minY == -64);
    bool ok = true;
    for (int x = 0; x < 16; ++x) for (int z = 0; z < 16; ++z) {
      ok &= s.top[x * 16 + z] == terrainY(3, -2, x, z);
      ok &= d.names.names[s.id[x * 16 + z]] == terrainName(3, -2, x, z);
    }
    CHECK(ok);
    LODColumn col = toColumn(s, d.names);
    CHECK(col.height[5 * 16 + 9] == terrainY(3, -2, 9, 5) + 1 + 64);                       // z*16+x indexing, top face above kWorldMinY
    uint8_t r, g, b; unpackRGB565(col.color[0], r, g, b); CHECK(g > r || r > 200);        // grass is greenish, sand is light
  }
  // not enough information to calibrate: garbage chunk
  { Arena A; uint8_t* junk = A.alloc(0x400); Decoder d(A.env()); CHECK(!d.calibrate(reinterpret_cast<uintptr_t>(junk))); }
  // plants are drawn as the ground below them; water keeps its surface
  { NameTable nt; ChunkSurface s; s.id[0] = nt.idOf("minecraft:tallgrass"); s.top[0] = 70; s.id[1] = nt.idOf("minecraft:water"); s.top[1] = 62;
    LODColumn c = toColumn(s, nt); CHECK(c.height[0] == 70 + 64); CHECK(c.height[1 * 16 + 0] == 62 + 1 + 64); }
  CHECK(styleOfName("minecraft:air").air && styleOfName("minecraft:cave_air").air && !styleOfName("minecraft:stone").air);
}

// ---- engine against a fake chunk source ----
struct FakeGame {
  Arena A; World w; long long clockUs = 0; std::map<void*, int> refs; std::map<long long, uint8_t*> chunks; int minY = -64, nSub = 24; unsigned long requests = 0;
  std::vector<void*> chunkOrder;
  explicit FakeGame(size_t mb = 96) : A(mb), w(A) {}
  static FakeGame*& self() { static FakeGame* g = nullptr; return g; }
  static SP16 getOrLoad(void*, const void* pos, int mode, bool) {
    FakeGame& g = *self(); const int* p = static_cast<const int*>(pos); ++g.requests;
    const long long k = ((long long)p[0] << 32) ^ (unsigned)p[1]; SP16 r; (void)mode;
    auto it = g.chunks.find(k);
    if (it == g.chunks.end()) {
      const int cx = p[0], cz = p[1];
      uint8_t* c = g.w.chunk(cx, cz, g.minY, g.nSub, 0, [=](int x, int z) { return terrainY(cx, cz, x, z); }, [=](int x, int z) { return terrainName(cx, cz, x, z); });
      it = g.chunks.emplace(k, c).first;
    }
    uint8_t* ctrl = reinterpret_cast<uint8_t*>(&g.refs[it->second]);
    ++g.refs[it->second]; r.p = it->second; r.c = ctrl; return r;
  }
  static void release(void* ctrl) { FakeGame& g = *self(); for (auto& kv : g.refs) if (reinterpret_cast<uint8_t*>(&kv.second) == ctrl) { --kv.second; return; } CHECK(false); }
  static long long now() { return self()->clockUs; }
  void tick() { for (auto& kv : chunks) { uint8_t& s = kv.second[w.L.state]; if (s < 11) s = uint8_t(std::min(11, s + 2)); } }   // generation advances
  long live() const { long n = 0; for (auto& kv : refs) n += kv.second; return n; }
};

static void testEngine() {
  FakeGame g(200); FakeGame::self() = &g;
  Ops ops; ops.getOrLoad = &FakeGame::getOrLoad; ops.release = &FakeGame::release; ops.nowUs = &FakeGame::now;
  Env env = g.A.env();
  Engine e(env, ops); e.setEnabled(true); e.setSpeed(2); e.setRadius(24);
  std::set<long long> got; unsigned dup = 0, delivered = 0; bool heightsOk = true;
  e.deliver = [&](const ChunkSurface& s, const NameTable& nt) {
    ++delivered; const long long k = ((long long)s.cx << 32) ^ (unsigned)s.cz; if (!got.insert(k).second) ++dup;
    LODColumn c = toColumn(s, nt); heightsOk &= c.height[3 * 16 + 7] == terrainY(s.cx, s.cz, 7, 3) + 1 + 64;
  };
  void* src = reinterpret_cast<void*>(0x1000);
  // the game looks at chunks around the origin (view box x,z in -10..10)
  for (int x = -10; x <= 10; ++x) for (int z = -10; z <= 10; ++z) e.onGameRequest(src, x, z, 7);
  CHECK(e.currentSource() == 0x1000);
  CHECK(e.shouldPump(src, false, 7) && !e.shouldPump(reinterpret_cast<void*>(0x9999), false, 7));   // only the followed source pumps
  for (int i = 0; i < 4000 && e.stats().tilesOk < 6; ++i) { g.clockUs += 40000; g.tick(); e.pump(src); }
  Stats st = e.stats();
  CHECK(st.tilesOk >= 6 && delivered >= 6 * 64 && dup == 0 && heightsOk);
  CHECK(st.decodeFail == 0 && st.timeouts == 0);
  CHECK(!got.count((0LL << 32) ^ 0u));                       // tiles wholly inside the player's view are never requested (chunk 0,0 is 8 away from any other tile)
  e.onShutdown(src);
  CHECK(g.live() == 0 && e.currentSource() == 0);            // every shared_ptr given back exactly once
  // paused: requests nothing
  { FakeGame g2; FakeGame::self() = &g2; Engine e2(g2.A.env(), ops); e2.setEnabled(true); e2.setSpeed(0);
    for (int x = -2; x <= 2; ++x) for (int z = -2; z <= 2; ++z) e2.onGameRequest(src, x, z, 1);
    for (int i = 0; i < 50; ++i) { g2.clockUs += 60000; e2.pump(src); }
    CHECK(g2.requests == 0); }
  // not the overworld: nothing delivered, everything handed back
  { FakeGame g3; g3.minY = 0; g3.nSub = 8; FakeGame::self() = &g3; Engine e3(g3.A.env(), ops); e3.setEnabled(true); e3.setSpeed(2); unsigned n = 0; e3.deliver = [&](const ChunkSurface&, const NameTable&) { ++n; };
    for (int x = -2; x <= 2; ++x) for (int z = -2; z <= 2; ++z) e3.onGameRequest(src, x, z, 1);
    for (int i = 0; i < 400; ++i) { g3.clockUs += 40000; g3.tick(); e3.pump(src); }
    CHECK(n == 0 && e3.stats().skippedDim > 0 && g3.live() == 0); }
  // dimension change: the engine follows the game's new source, drops what it held and restarts
  { FakeGame g4; FakeGame::self() = &g4; Engine e4(g4.A.env(), ops); e4.setEnabled(true); e4.setSpeed(2);
    void* a = reinterpret_cast<void*>(0x2000); void* b = reinterpret_cast<void*>(0x3000);
    for (int x = -2; x <= 2; ++x) for (int z = -2; z <= 2; ++z) e4.onGameRequest(a, x, z, 1);
    for (int i = 0; i < 60; ++i) { g4.clockUs += 40000; g4.tick(); e4.pump(a); }
    CHECK(g4.live() > 0);
    for (int i = 0; i < 30; ++i) e4.onGameRequest(b, i % 5, 0, 1);
    CHECK(e4.currentSource() == 0x3000 && g4.live() == 0); }
  // destructor without shutdown abandons chunks (never touches possibly-freed state)
  { FakeGame g5; FakeGame::self() = &g5; Engine e5(g5.A.env(), ops); e5.setEnabled(true); e5.setSpeed(2);
    for (int x = -2; x <= 2; ++x) for (int z = -2; z <= 2; ++z) e5.onGameRequest(src, x, z, 1);
    for (int i = 0; i < 20; ++i) { g5.clockUs += 40000; e5.pump(src); }
    long before = g5.live(); e5.onDtor(src); CHECK(before > 0 && g5.live() == before && e5.currentSource() == 0); }
  // a layout that cannot be calibrated switches the engine off instead of delivering garbage
  { FakeGame g6; FakeGame::self() = &g6; Env en = g6.A.env(); en.uniformVt = 0; Engine e6(en, ops); e6.setEnabled(true); e6.setSpeed(2); unsigned n = 0; e6.deliver = [&](const ChunkSurface&, const NameTable&) { ++n; };
    // corrupt: chunks whose sub-chunk vector is empty
    g6.nSub = 0;
    for (int x = -2; x <= 2; ++x) for (int z = -2; z <= 2; ++z) e6.onGameRequest(src, x, z, 1);
    for (int i = 0; i < 100; ++i) { g6.clockUs += 40000; g6.tick(); e6.pump(src); }
    CHECK(n == 0 && e6.disabledByLayout() && g6.live() == 0); }
}

static void testPregen() { testDecoder(); testEngine(); }
}  // namespace pgt
