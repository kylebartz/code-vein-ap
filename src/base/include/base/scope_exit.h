// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_BASE_INCLUDE_BASE_SCOPE_EXIT_H_
#define SRC_BASE_INCLUDE_BASE_SCOPE_EXIT_H_

#include <utility>

namespace cvap {

// Runs fn when it goes out of scope: the undo of a step that has no handle (ResumeThread).
template <typename Fn>
class ScopeExit {
 public:
  explicit ScopeExit(Fn fn) : fn_(std::move(fn)) {}
  ScopeExit(const ScopeExit&) = delete;
  ScopeExit& operator=(const ScopeExit&) = delete;
  ScopeExit(ScopeExit&&) = delete;
  ScopeExit& operator=(ScopeExit&&) = delete;
  ~ScopeExit() { fn_(); }

 private:
  Fn fn_;
};

}  // namespace cvap

#endif  // SRC_BASE_INCLUDE_BASE_SCOPE_EXIT_H_
