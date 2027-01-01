// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A scratch folder for the Windows smoke test (winmm_smoke.cc), unit-tested portably
// (scratch_test.cc). Every path it touches is one it made, inside a root it made:
// - Create makes the root itself and refuses one that already exists (never reused);
// - Dir, File and Copy each make one new entry and refuse an existing one (never overwritten);
// - Adopt takes a known output a case left (the loader's log) only if it exists;
// - Cleanup removes what it owns, newest first, one path at a time and never recursively, so a
//   file it didn't make keeps its folder and the root, which it reports as left.
// Relative paths must stay inside the root (no root name, no "..").
#ifndef TESTS_LOADER_SCRATCH_H_
#define TESTS_LOADER_SCRATCH_H_

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <share.h>

#include <sys/stat.h>
#endif

#include <cstdio>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace cvap::smoke {

class Scratch {
 public:
  static std::expected<Scratch, std::string> Create(const std::filesystem::path& root) {
    if (!root.is_absolute()) return std::unexpected("the scratch root must be absolute");
    std::error_code error;
    if (!std::filesystem::create_directory(root, error)) {
      return std::unexpected("won't use " + root.string() + ": " +
                             (error ? error.message() : "it already exists"));
    }
    Scratch scratch(root);
    scratch.owned_.push_back(root);
    return scratch;
  }

  [[nodiscard]] const std::filesystem::path& Root() const { return root_; }

  std::expected<std::filesystem::path, std::string> Dir(const std::filesystem::path& relative) {
    const auto path = Inside(relative);
    if (!path) return path;
    std::error_code error;
    if (!std::filesystem::create_directory(*path, error)) {
      return std::unexpected("won't use " + path->string() + ": " +
                             (error ? error.message() : "it already exists"));
    }
    owned_.push_back(*path);
    return path;
  }

  std::expected<std::filesystem::path, std::string> File(const std::filesystem::path& relative,
                                                         std::string_view bytes) {
    const auto path = Inside(relative);
    if (!path) return path;
    const auto file = OpenNew(*path);
    if (!file) return std::unexpected(file.error());
    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), *file) == bytes.size();
    if (std::fclose(*file) != 0 || !written) {
      return std::unexpected("writing " + path->string() + " failed");
    }
    return path;
  }

  std::expected<std::filesystem::path, std::string> Copy(const std::filesystem::path& from,
                                                         const std::filesystem::path& relative) {
    const auto path = Inside(relative);
    if (!path) return path;
    std::error_code error;
    // copy_options::none: an existing target is an error, never overwritten.
    if (!std::filesystem::copy_file(from, *path, std::filesystem::copy_options::none, error)) {
      return std::unexpected("won't copy to " + path->string() + ": " +
                             (error ? error.message() : "it exists"));
    }
    owned_.push_back(*path);
    return path;
  }

  // Owns `relative` from now on if something is there, as a case's known output.
  void Adopt(const std::filesystem::path& relative) {
    const auto path = Inside(relative);
    std::error_code error;
    if (path && std::filesystem::exists(*path, error)) owned_.push_back(*path);
  }

  // Removes what it owns, newest first; returns what it couldn't (or wouldn't) remove.
  std::vector<std::filesystem::path> Cleanup() {
    std::vector<std::filesystem::path> left;
    for (auto it = owned_.rbegin(); it != owned_.rend(); ++it) {
      std::error_code error;
      // remove: a file, or an empty folder; never what's inside one.
      std::filesystem::remove(*it, error);
      if (error || std::filesystem::exists(*it, error)) left.push_back(*it);
    }
    owned_.clear();
    return left;
  }

 private:
  explicit Scratch(std::filesystem::path root) : root_(std::move(root)) {}

  std::expected<std::filesystem::path, std::string> Inside(
      const std::filesystem::path& relative) const {
    if (relative.empty() || relative.has_root_name() || relative.has_root_directory()) {
      return std::unexpected("not a relative path: " + relative.string());
    }
    for (const auto& part : relative) {
      if (part == "..") return std::unexpected("leaves the scratch folder: " + relative.string());
    }
    return root_ / relative;
  }

  [[nodiscard]] std::expected<std::FILE*, std::string> OpenNew(const std::filesystem::path& path) {
#ifdef _WIN32
    // The cross-built smoke runner aborts on "wbx" (research/release-loader.md).
    int descriptor = -1;
    constexpr int flags = _O_WRONLY | _O_BINARY | _O_CREAT | _O_EXCL;
    if (_wsopen_s(&descriptor, path.c_str(), flags, _SH_DENYRW, _S_IREAD | _S_IWRITE) != 0) {
      return std::unexpected("could not create " + path.string());
    }
    owned_.push_back(path);  // Cleanup owns the file even if stream conversion fails.
    std::FILE* file = _fdopen(descriptor, "wb");
    if (!file) {
      _close(descriptor);
      return std::unexpected("could not open a stream for " + path.string());
    }
#else
    std::FILE* file = std::fopen(path.c_str(), "wbx");
    if (!file) return std::unexpected("could not create " + path.string());
    owned_.push_back(path);
#endif
    return file;
  }

  std::filesystem::path root_;
  std::vector<std::filesystem::path> owned_;
};

}  // namespace cvap::smoke

#endif  // TESTS_LOADER_SCRATCH_H_
