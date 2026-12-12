#pragma once
// Byte-pattern resolver with wildcards and an ordered fallback list, in the style of mtbinloader2's lib.rs
// (several patterns per target, newest game version first, wildcarded variants as fallback).
// Pattern syntax: hex bytes separated by spaces; "?" or "??" is a wildcard byte.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fl::sig {

struct Pattern {
  std::vector<uint8_t> bytes, mask;   // mask 0xFF = compare, 0x00 = wildcard
  bool valid = false;
  size_t anchor = 0;                  // index of the first fixed byte (used to speed up the search)
};

Pattern parse(std::string_view text);   // invalid (valid=false) on malformed tokens or all-wildcard patterns

// Counts matches of `p` in [data, data+len) (stops at maxMatches) and reports the first match offset.
size_t scan(const uint8_t* data, size_t len, const Pattern& p, size_t* firstOffset, size_t maxMatches = 2);

struct Region { uintptr_t start = 0, end = 0; };
std::vector<Region> executableRegions(std::string_view libraryName);   // r-x mappings from /proc/self/maps
bool libraryMapped(std::string_view libraryName);
std::vector<Region> dataRegions(std::string_view libraryName);          // readable, non-executable mappings of the library (vtables live here)
bool libraryRange(std::string_view libraryName, uintptr_t& lo, uintptr_t& hi);   // lowest start / highest end of its named mappings

struct Hit {
  uintptr_t address = 0;
  size_t patternIndex = 0;   // which fallback matched
  size_t matches = 0;        // 1 = unique
};

// Pure helper (host-testable): searches several regions; a unique hit beats an ambiguous one; a later pattern is only
// tried when the earlier ones found nothing unique. Ambiguous-only results are returned with matches > 1 (caller decides).
std::optional<Hit> resolveInRegions(const std::vector<std::string>& patterns, const std::vector<Region>& regions);
std::optional<Hit> resolveAny(const std::vector<std::string>& patterns, std::string_view libraryName);

// Reads memory without faulting (process_vm_readv on the own process). Returns false for unmapped ranges.
bool safeRead(void* dst, const void* src, size_t n);

}  // namespace fl::sig
