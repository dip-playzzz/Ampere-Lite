// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#pragma once
// GPU identification from the GL_RENDERER / GL_VENDOR strings. Pure string logic (no GL, no Android): unit-tested on the host.
// Renderer strings differ between driver versions, so every unknown string simply classifies as "other" and gets no device caps.
#include <cctype>
#include <string>
#include <string_view>

namespace fl {

enum class GpuVendor { Other, Mali, PowerVR, Adreno };
enum class PowerVrSeries { Unknown, Rogue, B, C, D };   // Rogue = Series 5-9 (SGX, G6xxx, GX/GT/GE/GM); B = BXE/BXM/BXS; C = CXT; D = DXT

struct GpuInfo {
  GpuVendor vendor = GpuVendor::Other;
  int model = 0;                         // Mali: 57 for G57 | PowerVR Rogue: 8320 for GE8320 | B-Series: cluster count | Adreno: 619
  PowerVrSeries pvr = PowerVrSeries::Unknown;
  char sub = 0;                          // B-Series flavour: 'e' entry, 'm' mainstream, 's' high end
};

inline const char* gpuVendorName(GpuVendor v) {
  switch (v) { case GpuVendor::Mali: return "Mali"; case GpuVendor::PowerVR: return "PowerVR"; case GpuVendor::Adreno: return "Adreno"; default: return "other"; }
}

namespace detail {
inline std::string lowered(std::string_view s) { std::string r(s); for (auto& c : r) c = char(std::tolower(static_cast<unsigned char>(c))); return r; }
inline bool boundary(const std::string& s, size_t i) { return i == 0 || !std::isalnum(static_cast<unsigned char>(s[i - 1])); }
inline int digitsAt(const std::string& s, size_t i, int* count = nullptr) {
  int v = 0, n = 0; while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])) && n < 9) { v = v * 10 + (s[i] - '0'); ++i; ++n; }
  if (count) *count = n;
  return v;
}
}  // namespace detail

inline GpuInfo classifyRenderer(std::string_view renderer, std::string_view vendor = {}) {
  using namespace detail;
  const std::string r = lowered(renderer), v = lowered(vendor); GpuInfo g; const size_t n = r.size();
  if (r.find("mali") != std::string::npos) {
    g.vendor = GpuVendor::Mali;
    if (auto p = r.find("-g"); p != std::string::npos) g.model = digitsAt(r, p + 2);       // "Mali-G57 MC2" -> 57 (Midgard "Mali-T880" -> 0)
    return g;
  }
  if (r.find("powervr") != std::string::npos || v.find("imagination") != std::string::npos) {
    g.vendor = GpuVendor::PowerVR;
    for (size_t i = 0; i < n; ++i) {
      if (!boundary(r, i)) continue;
      if (r.compare(i, 2, "bx") == 0 && i + 3 < n && (r[i + 2] == 'e' || r[i + 2] == 'm' || r[i + 2] == 's') && r[i + 3] == '-') {      // BXM-8-256
        g.pvr = PowerVrSeries::B; g.sub = r[i + 2]; g.model = digitsAt(r, i + 4); return g;
      }
      if ((r.compare(i, 2, "cx") == 0 || r.compare(i, 2, "dx") == 0) && i + 3 < n && std::isalpha(static_cast<unsigned char>(r[i + 2])) && r[i + 3] == '-') {   // CXT-48-1536 / DXT-48-1536
        g.pvr = r[i] == 'c' ? PowerVrSeries::C : PowerVrSeries::D; g.model = digitsAt(r, i + 4); return g;
      }
      if (r.compare(i, 3, "sgx") == 0) { g.pvr = PowerVrSeries::Rogue; g.model = digitsAt(r, i + 3); return g; }                       // SGX544MP (pre-Rogue, no ES 3.1)
      if (r[i] == 'g') {                                                                                                                 // G6430, GX6250, GT7600, GE8320, GM9446
        size_t j = i + 1; if (j < n && (r[j] == 'e' || r[j] == 'm' || r[j] == 'x' || r[j] == 't')) ++j;
        int cnt = 0; int num = digitsAt(r, j, &cnt);
        if (cnt >= 3 && cnt <= 4) { g.pvr = PowerVrSeries::Rogue; g.model = num; return g; }
      }
    }
    return g;                                                                                                                            // PowerVR, family unknown
  }
  if (r.find("adreno") != std::string::npos) {
    g.vendor = GpuVendor::Adreno;
    for (size_t i = r.find("adreno"); i < n; ++i) if (std::isdigit(static_cast<unsigned char>(r[i]))) { g.model = digitsAt(r, i); break; }
  }
  return g;
}

}  // namespace fl
