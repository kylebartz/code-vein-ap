// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Whether the release candidate's loader (loader.cc) may start the mod, from what it found at
// startup. Portable, so its refusals are unit-tested without Windows (tests/loader/). Every check
// fails closed: a check that can't be made refuses, as a present conflict does.
#ifndef SRC_LOADER_INCLUDE_LOADER_START_POLICY_H_
#define SRC_LOADER_INCLUDE_LOADER_START_POLICY_H_

#include <cstdint>
#include <string>
#include <vector>

namespace cvap::loader {

// The per-process mutex that makes the loader one per process.
enum class Mutex : uint8_t {
  kCreated,  // this copy owns the process
  kExists,   // another copy of the loader made it first
  kFailed,   // it couldn't be made: `error`
};

// A file whose presence means a development install beside the loader.
struct DevelopmentFile {
  std::string name;  // relative to the loader's folder, with forward slashes
  bool present = false;
  std::string error;  // why its presence couldn't be checked; empty if it could
};

struct StartChecks {
  std::string pin_error;  // why the loader couldn't pin itself; empty if pinned
  Mutex mutex = Mutex::kFailed;
  std::string mutex_error;
  std::vector<DevelopmentFile> development;
};

// The refusal line the loader logs, or empty if it may start the mod. In order: the pin (the
// mod's code must never be unmapped), the mutex (one mod per process), then each development file.
[[nodiscard]] std::string Refusal(const StartChecks& checks);

// The development install's files: the hot-reload host loads scripts/code-vein-ap.dll itself.
[[nodiscard]] std::vector<std::string> DevelopmentFiles();

}  // namespace cvap::loader

#endif  // SRC_LOADER_INCLUDE_LOADER_START_POLICY_H_
