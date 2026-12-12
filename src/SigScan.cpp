#include "SigScan.hpp"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <sys/uio.h>
#include <unistd.h>

namespace fl::sig {

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

Pattern parse(std::string_view text) {
  Pattern p;
  size_t i = 0, n = text.size();
  while (i < n) {
    while (i < n && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
    if (i >= n) break;
    size_t j = i; while (j < n && !std::isspace(static_cast<unsigned char>(text[j]))) ++j;
    std::string_view tok = text.substr(i, j - i); i = j;
    if (tok == "?" || tok == "??") { p.bytes.push_back(0); p.mask.push_back(0); continue; }
    if (tok.size() != 2 || hexv(tok[0]) < 0 || hexv(tok[1]) < 0) return Pattern{};
    p.bytes.push_back(uint8_t(hexv(tok[0]) * 16 + hexv(tok[1]))); p.mask.push_back(0xFF);
  }
  for (size_t k = 0; k < p.mask.size(); ++k) if (p.mask[k]) { p.anchor = k; p.valid = true; break; }
  if (!p.valid) p = Pattern{};
  return p;
}

size_t scan(const uint8_t* data, size_t len, const Pattern& p, size_t* firstOffset, size_t maxMatches) {
  if (!p.valid || len < p.bytes.size()) return 0;
  size_t found = 0, n = p.bytes.size(), last = len - n;
  const uint8_t a = p.bytes[p.anchor];
  for (size_t pos = 0; pos <= last;) {
    const void* hit = std::memchr(data + pos + p.anchor, a, last - pos + 1);
    if (!hit) break;
    size_t at = size_t(static_cast<const uint8_t*>(hit) - data) - p.anchor;
    bool ok = true;
    for (size_t k = 0; k < n; ++k) if (p.mask[k] && data[at + k] != p.bytes[k]) { ok = false; break; }
    if (ok) { if (found == 0 && firstOffset) *firstOffset = at; if (++found >= maxMatches) return found; }
    pos = at + 1;
  }
  return found;
}

std::vector<Region> executableRegions(std::string_view lib) {
  std::vector<Region> out; std::ifstream f("/proc/self/maps"); std::string line;
  while (std::getline(f, line)) {
    if (line.size() < lib.size() || line.find(lib) == std::string::npos) continue;
    unsigned long long s = 0, e = 0; char perms[8] = {0};
    if (std::sscanf(line.c_str(), "%llx-%llx %7s", &s, &e, perms) != 3) continue;
    if (perms[0] == 'r' && perms[2] == 'x') out.push_back({uintptr_t(s), uintptr_t(e)});
  }
  return out;
}
std::vector<Region> dataRegions(std::string_view lib) {
  std::vector<Region> out; std::ifstream f("/proc/self/maps"); std::string line;
  while (std::getline(f, line)) {
    if (line.find(lib) == std::string::npos) continue;
    unsigned long long s = 0, e = 0; char perms[8] = {0};
    if (std::sscanf(line.c_str(), "%llx-%llx %7s", &s, &e, perms) != 3) continue;
    if (perms[0] == 'r' && perms[2] != 'x') out.push_back({uintptr_t(s), uintptr_t(e)});
  }
  return out;
}
bool libraryRange(std::string_view lib, uintptr_t& lo, uintptr_t& hi) {
  std::ifstream f("/proc/self/maps"); std::string line; lo = UINTPTR_MAX; hi = 0;
  while (std::getline(f, line)) {
    if (line.find(lib) == std::string::npos) continue;
    unsigned long long s = 0, e = 0; if (std::sscanf(line.c_str(), "%llx-%llx", &s, &e) != 2) continue;
    lo = std::min<uintptr_t>(lo, uintptr_t(s)); hi = std::max<uintptr_t>(hi, uintptr_t(e));
  }
  return hi > lo;
}
bool libraryMapped(std::string_view lib) { std::ifstream f("/proc/self/maps"); std::string line; while (std::getline(f, line)) if (line.find(lib) != std::string::npos) return true; return false; }

std::optional<Hit> resolveInRegions(const std::vector<std::string>& patterns, const std::vector<Region>& regions) {
  std::optional<Hit> ambiguous;
  for (size_t pi = 0; pi < patterns.size(); ++pi) {
    Pattern p = parse(patterns[pi]); if (!p.valid) continue;
    size_t total = 0; uintptr_t first = 0;
    for (const Region& r : regions) {
      size_t off = 0; size_t m = scan(reinterpret_cast<const uint8_t*>(r.start), r.end - r.start, p, &off, 2 - std::min<size_t>(total, 1));
      if (m) { if (!total) first = r.start + off; total += m; if (total >= 2) break; }
    }
    if (total == 1) return Hit{first, pi, 1};
    if (total > 1 && !ambiguous) ambiguous = Hit{first, pi, total};
  }
  return ambiguous;
}

std::optional<Hit> resolveAny(const std::vector<std::string>& patterns, std::string_view lib) {
  if (patterns.empty()) return std::nullopt;
  auto regions = executableRegions(lib); if (regions.empty()) return std::nullopt;
  return resolveInRegions(patterns, regions);
}

bool safeRead(void* dst, const void* src, size_t n) {
  iovec l{dst, n}, r{const_cast<void*>(src), n};
  return process_vm_readv(getpid(), &l, 1, &r, 1, 0) == ssize_t(n);
}

}  // namespace fl::sig
