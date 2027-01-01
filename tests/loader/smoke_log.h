// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The candidate loader's log, read by the Windows smoke test (winmm_smoke.cc) and unit-tested
// portably (smoke_log_test.cc). A line is
//   HH:MM:SS.mmm LEVEL SOURCE PID MESSAGE
// (src/loader/loader.cc, Log), so a count can be made per process and per exact message: a
// refusal that mentions the mod never counts as a start.
#ifndef TESTS_LOADER_SMOKE_LOG_H_
#define TESTS_LOADER_SMOKE_LOG_H_

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace cvap::smoke {

struct LogLine {
  std::string level;
  std::string source;  // "loader" or "mod"
  uint32_t pid = 0;
  std::string message;
};

struct Log {
  std::vector<LogLine> lines;
  size_t malformed = 0;  // lines that don't have the five fields
};

// The next field of `rest` up to a space, skipping the spaces before it.
inline std::string_view Field(std::string_view& rest) {
  const size_t start = rest.find_first_not_of(' ');
  if (start == std::string_view::npos) {
    rest = {};
    return {};
  }
  rest.remove_prefix(start);
  const size_t end = rest.find(' ');
  const std::string_view field = rest.substr(0, end);
  rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
  return field;
}

inline Log ParseLog(std::string_view text) {
  Log log;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    std::string_view rest = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    if (!rest.empty() && rest.back() == '\r') rest.remove_suffix(1);
    if (rest.empty()) continue;

    const std::string_view time = Field(rest);
    const std::string_view level = Field(rest);
    const std::string_view source = Field(rest);
    const std::string_view pid = Field(rest);
    LogLine line{
        .level = std::string(level), .source = std::string(source), .pid = 0, .message = {}};
    const auto [at, error] = std::from_chars(pid.data(), pid.data() + pid.size(), line.pid);
    if (time.size() != 12 || source.empty() || error != std::errc() ||
        at != pid.data() + pid.size() || rest.empty()) {
      ++log.malformed;
      continue;
    }
    line.message = std::string(rest);
    log.lines.push_back(std::move(line));
  }
  return log;
}

// Lines of process `pid` from `source` whose message is `message` exactly.
inline size_t Count(const Log& log, uint32_t pid, std::string_view source,
                    std::string_view message) {
  size_t count = 0;
  for (const LogLine& line : log.lines) {
    if (line.pid == pid && line.source == source && line.message == message) ++count;
  }
  return count;
}

// Lines of process `pid` from `source` whose message starts with `prefix`.
inline size_t CountPrefix(const Log& log, uint32_t pid, std::string_view source,
                          std::string_view prefix) {
  size_t count = 0;
  for (const LogLine& line : log.lines) {
    if (line.pid == pid && line.source == source && line.message.starts_with(prefix)) ++count;
  }
  return count;
}

// Outside the game, Start must stop when build::FindPickupTexturePak checks the build.
inline bool ExpectedStartup(const Log& log, uint32_t pid) {
  return CountPrefix(log, pid, "mod", "init: ") == 1 &&
         Count(log, pid, "mod", "init: the pak folder is unknown on this build") == 1;
}

// Lines from any process other than `pid`.
inline size_t Foreign(const Log& log, uint32_t pid) {
  size_t count = 0;
  for (const LogLine& line : log.lines) {
    if (line.pid != pid) ++count;
  }
  return count;
}

}  // namespace cvap::smoke

#endif  // TESTS_LOADER_SMOKE_LOG_H_
