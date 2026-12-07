#pragma once
// Frame Stabilizer - logging helpers. Header-only; the sink is set by the mod entry point.
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <fmt/format.h>

namespace fstab {
enum class LogLevel { Debug, Info, Warn, Error };
using LogSink = void (*)(LogLevel, const char*);
inline LogSink& logSink() { static LogSink s = nullptr; return s; }
template <typename... A> void logf(LogLevel lv, fmt::format_string<A...> f, A&&... a) {
  std::string m = fmt::format(f, std::forward<A>(a)...);
  if (logSink()) logSink()(lv, m.c_str()); else std::fprintf(stderr, "[framestabilizer] %s\n", m.c_str());
}
#define FSTAB_LOGI(...) ::fstab::logf(::fstab::LogLevel::Info, __VA_ARGS__)
#define FSTAB_LOGW(...) ::fstab::logf(::fstab::LogLevel::Warn, __VA_ARGS__)
#define FSTAB_LOGE(...) ::fstab::logf(::fstab::LogLevel::Error, __VA_ARGS__)
}  // namespace fstab
