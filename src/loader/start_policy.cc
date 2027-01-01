// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "loader/start_policy.h"

#include <string>
#include <vector>

namespace cvap::loader {

std::string Refusal(const StartChecks& checks) {
  if (!checks.pin_error.empty()) {
    return "refused: the loader could not pin itself (" + checks.pin_error + ")";
  }
  switch (checks.mutex) {
    case Mutex::kCreated:
      break;
    case Mutex::kExists:
      return "refused: another copy of the loader owns this process";
    case Mutex::kFailed:
      return "refused: cannot make the process's loader mutex (" + checks.mutex_error + ")";
  }
  for (const DevelopmentFile& file : checks.development) {
    if (!file.error.empty()) {
      return "refused: cannot check for a development install at " + file.name + " (" + file.error +
             ")";
    }
    if (file.present) {
      return "refused: a development install is present (" + file.name +
             "): remove it, then restart";
    }
  }
  return {};
}

std::vector<std::string> DevelopmentFiles() {
  return {"scripts/code-vein-ap.dll", "scripts/hot-reload-host.asi"};
}

}  // namespace cvap::loader
