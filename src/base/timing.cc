// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "base/timing.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <format>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace cvap::timing {

namespace {

constexpr auto kRelaxed = std::memory_order_relaxed;

// Made on first use and never destroyed, as Google's guide asks of a global with a destructor.
struct Registry {
  std::mutex mutex;
  std::vector<Named> timings;
};

Registry& TheRegistry() {
  static auto& registry = *new Registry;
  return registry;
}

}  // namespace

void Timing::Add(nanoseconds duration) noexcept {
  const int64_t ns = duration.count();
  count_.fetch_add(1, kRelaxed);
  total_.fetch_add(ns, kRelaxed);
  for (int64_t worst = worst_.load(kRelaxed);
       ns > worst && !worst_.compare_exchange_weak(worst, ns, kRelaxed);) {
  }
  if (ns > slow_) slow_count_.fetch_add(1, kRelaxed);
}

Summary Timing::Peek() const noexcept {
  return {.count = count_.load(kRelaxed),
          .total = nanoseconds(total_.load(kRelaxed)),
          .worst = nanoseconds(worst_.load(kRelaxed)),
          .slow = slow_count_.load(kRelaxed)};
}

Summary Timing::Take() noexcept {
  return {.count = count_.exchange(0, kRelaxed),
          .total = nanoseconds(total_.exchange(0, kRelaxed)),
          .worst = nanoseconds(worst_.exchange(0, kRelaxed)),
          .slow = slow_count_.exchange(0, kRelaxed)};
}

std::string Describe(nanoseconds duration) {
  const auto ns = static_cast<double>(duration.count());
  if (ns < 1e3) return std::format("{} ns", duration.count());
  if (ns < 1e6) return std::format("{:.1f} us", ns / 1e3);
  if (ns < 1e9) return std::format("{:.1f} ms", ns / 1e6);
  return std::format("{:.2f} s", ns / 1e9);
}

std::string Describe(const Summary& summary, nanoseconds slow) {
  if (summary.count == 0) return "none";
  return std::format("{}, mean {}, worst {}, {} over {}", summary.count, Describe(summary.Mean()),
                     Describe(summary.worst), summary.slow, Describe(slow));
}

void Register(std::string_view name, Timing* timing) {
  Registry& registry = TheRegistry();
  const std::scoped_lock lock(registry.mutex);
  if (std::ranges::find(registry.timings, timing, &Named::timing) != registry.timings.end()) {
    return;
  }
  registry.timings.push_back({.name = std::string(name), .timing = timing});
}

std::vector<Named> Registered() {
  Registry& registry = TheRegistry();
  const std::scoped_lock lock(registry.mutex);
  return registry.timings;
}

}  // namespace cvap::timing
