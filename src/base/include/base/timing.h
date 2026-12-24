// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// How long the mod's work in the game takes (docs/standards/performance.md): a Timing collects
// the durations of one kind of work (a frame, a hook's observer), added on the game thread and
// read by the `perf` command and the in-game suites on another; the registry names them.
#ifndef SRC_BASE_INCLUDE_BASE_TIMING_H_
#define SRC_BASE_INCLUDE_BASE_TIMING_H_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cvap::timing {

using Clock = std::chrono::steady_clock;
using std::chrono::nanoseconds;

// What a Timing collected over a window.
struct Summary {
  uint64_t count = 0;
  nanoseconds total{0};
  nanoseconds worst{0};
  uint64_t slow = 0;  // how many took longer than the Timing's `slow`

  [[nodiscard]] nanoseconds Mean() const {
    return count == 0 ? nanoseconds(0) : total / static_cast<int64_t>(count);
  }
};

// The durations of one kind of work. Add is cheap enough for a hook on a function the game calls
// thousands of times a second: four relaxed atomic operations, no lock. One thread adds; any
// thread reads. Take reads each counter and zeroes it in turn, so a duration added meanwhile may
// count in one window and not the other's total: good enough to measure, not to account.
class Timing {
 public:
  constexpr explicit Timing(nanoseconds slow) : slow_(slow.count()) {}

  void Add(nanoseconds duration) noexcept;

  // Since the last Take (or the start), without starting again.
  [[nodiscard]] Summary Peek() const noexcept;
  // Since the last Take, and starts a new window.
  [[nodiscard]] Summary Take() noexcept;

  [[nodiscard]] nanoseconds Slow() const { return nanoseconds(slow_); }

 private:
  std::atomic<uint64_t> count_{0};
  std::atomic<int64_t> total_{0};
  std::atomic<int64_t> worst_{0};
  std::atomic<uint64_t> slow_count_{0};
  int64_t slow_;
};

// Adds the time from its construction to its destruction to a Timing.
class Scope {
 public:
  explicit Scope(Timing& timing) : timing_(timing), start_(Clock::now()) {}
  ~Scope() { timing_.Add(Clock::now() - start_); }
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;
  Scope(Scope&&) = delete;
  Scope& operator=(Scope&&) = delete;

 private:
  Timing& timing_;
  Clock::time_point start_;
};

// A duration as people read it: "850 ns", "1.7 us", "16.7 ms", "2.31 s".
[[nodiscard]] std::string Describe(nanoseconds duration);
// "<count>, mean <d>, worst <d>, <slow> over <d>", or "none" for an empty window.
[[nodiscard]] std::string Describe(const Summary& summary, nanoseconds slow);

// A Timing under the name the `perf` command shows ("frame", "hook AIDataManager:OnPlayerDeath").
struct Named {
  std::string name;
  Timing* timing = nullptr;
};

// Lists `timing` under `name`, once: a second call with the same Timing does nothing. The Timing
// must last as long as the DLL is loaded (a static); the registry is made again on each load.
void Register(std::string_view name, Timing* timing);
// Every registered Timing, in the order they were registered.
[[nodiscard]] std::vector<Named> Registered();

}  // namespace cvap::timing

#endif  // SRC_BASE_INCLUDE_BASE_TIMING_H_
