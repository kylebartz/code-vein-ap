// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_CONFIG_H_
#define SRC_AP_INCLUDE_AP_CONFIG_H_

#include <string>
#include <string_view>

#include "base/error.h"

namespace cvap::ap {

struct Connection {
  std::string server;
  std::string slot;
  std::string password;
  bool delivery_rig = false;
};

// Reads the archipelago.cfg syntax. Errors contain line numbers without setting text.
[[nodiscard]] Result<Connection> ParseConnection(std::string_view input);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_CONFIG_H_
