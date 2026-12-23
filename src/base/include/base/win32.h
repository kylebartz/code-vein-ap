// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Win32 resources that close themselves (research/libraries.md: our own, not WIL). Windows only.
#ifndef SRC_BASE_INCLUDE_BASE_WIN32_H_
#define SRC_BASE_INCLUDE_BASE_WIN32_H_

#include <windows.h>

#include <utility>

namespace cvap::win32 {

// An owned HANDLE, closed when it goes. Empty: null or INVALID_HANDLE_VALUE (Win32 uses both).
class Handle {
 public:
  Handle() = default;
  explicit Handle(HANDLE handle) : handle_(handle) {}
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  Handle(Handle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
  Handle& operator=(Handle&& other) noexcept {
    if (this != &other) {
      Close();
      handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
  }
  ~Handle() { Close(); }

  [[nodiscard]] HANDLE Get() const { return handle_; }
  explicit operator bool() const { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }

 private:
  void Close() {
    if (*this) CloseHandle(handle_);
    handle_ = nullptr;
  }

  HANDLE handle_ = nullptr;
};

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

}  // namespace cvap::win32

#endif  // SRC_BASE_INCLUDE_BASE_WIN32_H_
