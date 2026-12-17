// Standalone check for DeviceProfile (no deps): g++ -std=c++20 -I src tests/device_profile_test.cpp -o /tmp/dp && /tmp/dp
#include <cstdio>
#include "DeviceProfile.hpp"
using namespace fl;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
int main() {
  CHECK(DeviceProfile::classify(true, 57) == DeviceClass::MaliLow);
  CHECK(DeviceProfile::classify(true, 710) == DeviceClass::Generic);
  CHECK(DeviceProfile::classify(false, 0) == DeviceClass::Generic);
  AmpereLiteConfig d; AmpereLiteConfig g = d;
  CHECK(!DeviceProfile::apply(DeviceClass::Generic, g) && g.lod.vramPoolMB == d.lod.vramPoolMB);
  AmpereLiteConfig m = d; CHECK(DeviceProfile::apply(DeviceClass::MaliLow, m));
  CHECK(m.lod.vramPoolMB == 192 && m.lod.cacheMemoryMB == 48 && m.lod.levelCount == 3 && m.lod.distanceChunks == 32);
  CHECK(!m.culling.hzb && !m.culling.occlusionQueries);
  CHECK(!m.prepass.depthPrepass && !m.entities.meshletCulling && m.power.strictThermal && m.culling.hzbIntervalFrames == 3);
  AmpereLiteConfig low = d; low.lod.vramPoolMB = 100; low.culling.hzbIntervalFrames = 5; DeviceProfile::apply(DeviceClass::MaliLow, low);
  CHECK(low.lod.vramPoolMB == 100 && low.culling.hzbIntervalFrames == 5);   // caps never raise a user's lower value
  std::printf(fails ? "FAILED\n" : "device profile ok\n"); return fails;
}
