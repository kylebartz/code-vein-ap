// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "base/entry.h"

#include "gml/mod.hpp"

namespace cvap::entry::detail {

void LogFailure(const char* what, const char* message) noexcept {
  gml::mod::host().error("{}: {}", what, message);
}

}  // namespace cvap::entry::detail
