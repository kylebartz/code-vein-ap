// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The smoke test's log reader (smoke_log.h), against lines in the loader's format
// (src/loader/loader.cc, Log: time, level, source, pid, message).
#include "loader/smoke_log.h"

#include <string_view>

#include "doctest/doctest.h"

namespace cvap::smoke {

namespace {

constexpr std::string_view kLog =
    "10:00:00.001 INFO  loader 100 loader thread started\n"
    "10:00:00.002 INFO  mod    100 code-vein-ap 1.0 loaded (generation 0, pid 100)\n"
    "10:00:00.003 ERROR mod    100 init: the pak folder is unknown on this build\n"
    "10:00:00.004 INFO  loader 100 mod init returned 0\n"
    "10:00:00.005 INFO  loader 200 mod init returned 0\n"
    "10:00:00.006 INFO  loader 100 loader thread started\r\n"
    "10:00:00.007 ERROR loader 100 refused: another copy of the loader owns this process\n"
    "10:00:00.008 INFO  loader 100 not refused: mod init returned 0 is only quoted here\n";

}  // namespace

TEST_CASE("counts are per process and per exact message") {
  const Log log = ParseLog(kLog);
  CHECK_EQ(log.malformed, 0);
  CHECK_EQ(log.lines.size(), 8);
  CHECK_EQ(Count(log, 100, "loader", "loader thread started"), 2);  // the \r is dropped
  CHECK_EQ(Count(log, 100, "loader", "mod init returned 0"), 1);    // not pid 200's
  CHECK_EQ(Count(log, 200, "loader", "mod init returned 0"), 1);
  CHECK_EQ(Count(log, 300, "loader", "mod init returned 0"), 0);
  CHECK_EQ(Foreign(log, 100), 1);
}

TEST_CASE("a refusal never counts as a start, nor a mod line as the loader's") {
  const Log log = ParseLog(kLog);
  CHECK_EQ(CountPrefix(log, 100, "loader", "mod init "), 1);  // a quoted event isn't one
  CHECK_EQ(CountPrefix(log, 100, "loader", "refused: "), 1);
  CHECK_EQ(Count(log, 100, "loader", "init: the pak folder is unknown on this build"), 0);
  CHECK_EQ(CountPrefix(log, 100, "mod", "init: "), 1);
  CHECK_EQ(Count(log, 100, "loader", "mod init returned"), 0);  // exact, not a prefix
}

TEST_CASE("only the unsupported build failure is expected outside the game") {
  CHECK(ExpectedStartup(ParseLog(kLog), 100));
  CHECK_FALSE(ExpectedStartup(ParseLog(kLog), 200));
  CHECK_FALSE(
      ExpectedStartup(ParseLog("10:00:00.003 ERROR mod    100 init: other failure\n"), 100));
  CHECK_FALSE(ExpectedStartup(
      ParseLog("10:00:00.001 ERROR mod    100 init: the pak folder is unknown on this build\n"
               "10:00:00.002 ERROR mod    100 init: other failure\n"),
      100));
}

TEST_CASE("lines without the five fields are counted as malformed, not read") {
  const Log log = ParseLog(
      "10:00:00.001 INFO loader 100\n"           // no message
      "10:00:00.001 INFO loader x1 started\n"    // not a pid
      "10:00:00.001 INFO loader 100x started\n"  // not only a pid
      "1:00 INFO loader 100 started\n"           // not the time's width
      "garbage\n"
      "\n"
      "10:00:00.001 INFO loader 100 started");  // the last line, unterminated, is read
  CHECK_EQ(log.malformed, 5);
  REQUIRE_EQ(log.lines.size(), 1);
  CHECK_EQ(log.lines[0].message, "started");
}

TEST_CASE("an empty log has no lines") {
  const Log log = ParseLog("");
  CHECK(log.lines.empty());
  CHECK_EQ(log.malformed, 0);
}

}  // namespace cvap::smoke
