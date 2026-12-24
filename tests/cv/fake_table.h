// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A progress flag table's BoolMap and ValMap in fake memory, for the flag journal's tests.
#ifndef TESTS_CV_FAKE_TABLE_H_
#define TESTS_CV_FAKE_TABLE_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/memory.h"
#include "cv/flag_copy.h"
#include "support/fake_memory.h"
#include "ue/containers.h"

namespace cvap::test {

// One map's slots: a key and its value, or a free slot.
using Slots = std::vector<std::optional<std::pair<std::u16string, int32_t>>>;

// The table's two maps in fake memory, rewritten whole for each state the test puts them in, as
// the game's own operations leave them (an add takes a free slot or a new one, a remove frees one).
class FakeTable {
 public:
  FakeTable();

  void Set(cv::FlagMap map, const Slots& slots);
  [[nodiscard]] cv::ProgressMaps Maps() const;
  // An FString holding `text`, as a hook's argument is.
  [[nodiscard]] ue::FString String(std::u16string_view text);

 private:
  void Write(memory::Address map, const Slots& slots);

  test::FakeMemory memory_;  // first: the maps are allocated in it
  memory::Address bools_;
  memory::Address values_;
};

// `slots` with the value in slot `at` changed.
[[nodiscard]] Slots With(Slots slots, std::size_t at, int32_t value);

}  // namespace cvap::test

#endif  // TESTS_CV_FAKE_TABLE_H_
