// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The mod's error convention (docs/standards/errors.md): a fallible function returns
// Result<T>, std::expected with an Error, and is [[nodiscard]].
#ifndef SRC_BASE_INCLUDE_BASE_ERROR_H_
#define SRC_BASE_INCLUDE_BASE_ERROR_H_

#include <expected>
#include <string>
#include <utility>

namespace cvap {

// What failed, in words for the log reader, with the values that matter.
struct Error {
  std::string message;

  bool operator==(const Error&) const = default;
};

template <typename T = void>
using Result = std::expected<T, Error>;

// return Fail("signature gnames: not found");
[[nodiscard]] inline std::unexpected<Error> Fail(std::string message) {
  return std::unexpected(Error{.message = std::move(message)});
}

}  // namespace cvap

#endif  // SRC_BASE_INCLUDE_BASE_ERROR_H_
