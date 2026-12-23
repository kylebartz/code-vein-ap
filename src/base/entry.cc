// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "base/entry.h"

#include "gml/mod.h"

namespace cvap::entry::detail {

void LogFailure(const char* what, const char* message) noexcept {
  gml::mod::CurrentHost().Error("{}: {}", what, message);
}

}  // namespace cvap::entry::detail
