// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The smoke test's scratch folder (scratch.h). The expectations are the safety rules it must
// keep: nothing that existed before is reused, overwritten or removed, and nothing outside its
// root is touched. Every test checks a sentinel the scratch folder didn't make, written here.
#include "loader/scratch.h"

#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"

namespace cvap::smoke {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kSentinel = "a sentinel the scratch folder didn't make\n";

// A path under the temporary folder that doesn't exist yet.
fs::path NewPath() {
  std::random_device random;
  for (;;) {
    fs::path path = fs::temp_directory_path() / ("cvap-scratch-test-" + std::to_string(random()));
    if (!fs::exists(path)) return path;
  }
}

void Write(const fs::path& path, std::string_view text) {
  std::ofstream(path, std::ios::binary) << text;
}

std::string Read(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

TEST_CASE("a missing temporary directory cannot make the scratch root relative") {
  auto scratch = Scratch::Create(NewPath().filename());
  CHECK_FALSE(scratch.has_value());
  if (scratch) CHECK(scratch->Cleanup().empty());
}

TEST_CASE("an existing root is never reused, and its sentinel survives") {
  const fs::path root = NewPath();
  fs::create_directory(root);
  Write(root / "keep.txt", kSentinel);

  const auto scratch = Scratch::Create(root);
  CHECK_FALSE(scratch.has_value());
  CHECK_EQ(Read(root / "keep.txt"), kSentinel);

  fs::remove(root / "keep.txt");
  fs::remove(root);
}

TEST_CASE("an existing file is never overwritten, by a write or a copy") {
  const fs::path root = NewPath();
  auto scratch = Scratch::Create(root);
  REQUIRE(scratch.has_value());
  REQUIRE(scratch->Dir("case").has_value());
  REQUIRE(scratch->File("case/source.txt", "replacement\n").has_value());
  Write(root / "case/keep.txt", kSentinel);

  const auto missing = scratch->File("missing/fixture.txt", "x");
  REQUIRE_FALSE(missing.has_value());
  CHECK(missing.error().starts_with("could not create "));
  CHECK_FALSE(fs::exists(root / "missing"));

  CHECK_FALSE(scratch->File("case/keep.txt", "replacement\n").has_value());
  CHECK_FALSE(scratch->Copy(root / "case/source.txt", "case/keep.txt").has_value());
  CHECK_FALSE(scratch->Dir("case").has_value());  // an existing folder isn't made again
  CHECK_EQ(Read(root / "case/keep.txt"), kSentinel);

  // Cleanup removes what it made; the sentinel keeps its folder and the root.
  const std::vector<fs::path> left = scratch->Cleanup();
  CHECK_EQ(left, std::vector<fs::path>{root / "case", root});
  CHECK_FALSE(fs::exists(root / "case/source.txt"));
  CHECK_EQ(Read(root / "case/keep.txt"), kSentinel);

  fs::remove(root / "case/keep.txt");
  fs::remove(root / "case");
  fs::remove(root);
}

TEST_CASE("cleanup is never recursive: a folder it made keeps what it didn't make") {
  const fs::path root = NewPath();
  auto scratch = Scratch::Create(root);
  REQUIRE(scratch.has_value());
  REQUIRE(scratch->Dir("case").has_value());
  fs::create_directory(root / "case/foreign");
  Write(root / "case/foreign/keep.txt", kSentinel);

  CHECK_EQ(scratch->Cleanup(), std::vector<fs::path>{root / "case", root});
  CHECK_EQ(Read(root / "case/foreign/keep.txt"), kSentinel);

  fs::remove(root / "case/foreign/keep.txt");
  fs::remove(root / "case/foreign");
  fs::remove(root / "case");
  fs::remove(root);
}

TEST_CASE("a path that leaves the root is refused, and nothing is made outside it") {
  const fs::path root = NewPath();
  auto scratch = Scratch::Create(root);
  REQUIRE(scratch.has_value());
  const fs::path outside = root.parent_path() / (root.filename().string() + "-outside");
  const fs::path escape = fs::path("..") / outside.filename();

  CHECK_FALSE(scratch->Dir(escape).has_value());
  CHECK_FALSE(scratch->File(escape, "x").has_value());
  CHECK_FALSE(scratch->File(outside, "x").has_value());  // absolute
  CHECK_FALSE(scratch->File("", "x").has_value());
  scratch->Adopt(escape);
  CHECK_FALSE(fs::exists(outside));

  CHECK(scratch->Cleanup().empty());
  CHECK_FALSE(fs::exists(root));
}

TEST_CASE("a case's known output is adopted only if it exists, then removed") {
  const fs::path root = NewPath();
  auto scratch = Scratch::Create(root);
  REQUIRE(scratch.has_value());
  REQUIRE(scratch->Dir("case").has_value());
  fs::create_directory(root / "case/out");
  Write(root / "case/out/log.txt", "a case's output\n");

  scratch->Adopt("case/missing.txt");  // nothing there: nothing owned
  scratch->Adopt("case/out");
  scratch->Adopt("case/out/log.txt");
  // Something else writes the missing path after: it isn't the scratch folder's to remove.
  Write(root / "case/missing.txt", kSentinel);

  CHECK_EQ(scratch->Cleanup(), std::vector<fs::path>{root / "case", root});
  CHECK_FALSE(fs::exists(root / "case/out"));
  CHECK_EQ(Read(root / "case/missing.txt"), kSentinel);

  fs::remove(root / "case/missing.txt");
  fs::remove(root / "case");
  fs::remove(root);
}

}  // namespace cvap::smoke
