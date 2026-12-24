// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A copy of the progress flag table (cv/progress.h), to tell a real change from a write that
// changed nothing: resting at a Mistle writes 60 Boss_ flags with the value they already hold
// (research/engine.md, "The progress flags: setters and loads"). Plain data copied out of the
// game; the table's maps are read on the game thread, and found again for each call.
//
// The hooks' writes are compared one by one, through the copy's index (O(1) each). The whole table
// is compared in a pass of steps, a fixed number of slots each: the safety net for writes no hook
// saw, and the way the copy is taken (a pass that reports nothing).
#ifndef SRC_CV_INCLUDE_CV_FLAG_COPY_H_
#define SRC_CV_INCLUDE_CV_FLAG_COPY_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "ue/containers.h"

namespace cvap::cv {

// The table's two maps: BoolMap's flags (as 0 or 1) and ValMap's numbers.
enum class FlagMap : uint8_t { kBool, kValue };

// What wrote a flag: one of the hooked setters, or none the mod saw (the whole-table pass found
// the change).
enum class Setter : uint8_t { kNone, kSetGameProgress, kSetGameProgressInt };

// A flag that changed (an event, cv/events.h): its value before (none: the key is new) and now
// (none: the key was removed), and the setter whose write changed it.
struct FlagSet {
  std::string name;  // UTF-8
  FlagMap map = FlagMap::kBool;
  std::optional<int32_t> old;
  std::optional<int32_t> now;
  Setter setter = Setter::kNone;
};

// Writes that changed nothing, counted per batch of one setter (an event): the Mistle's 60 are
// one, not 60 lines.
struct FlagWritesUnchanged {
  int count = 0;
  Setter setter = Setter::kNone;
};

// The table's maps, as cv::ProgressFlags reads them.
struct ProgressMaps {
  ue::TMap<ue::FString, bool> bools;
  ue::TMap<ue::FString, int32_t> values;
};

class FlagCopy {
 public:
  // A write a hook recorded: the symbol as the game passed it, and which setter.
  struct Write {
    std::u16string_view symbol;
    FlagMap map = FlagMap::kBool;
    Setter setter = Setter::kNone;
  };
  enum class Compared : uint8_t {
    kChanged,    // a FlagSet was added
    kUnchanged,  // the table holds the value the copy has
    kUnknown,    // the copy doesn't have the symbol where the table has it: for the next pass
  };

  // Whether a pass has taken the copy (since the last Drop).
  [[nodiscard]] bool Taken() const { return taken_; }
  // Forgets the copy and any pass in progress: the table was replaced (a new game), or isn't the
  // one being played (the title screen).
  void Drop();

  // A write, once the copy is taken: the table's value for its symbol against the copy's, which it
  // then holds. The value comes from the table, not the write: the game may divert a write
  // elsewhere (to TempBoolMap). A symbol the copy doesn't have is remembered with its setter, for
  // the next pass to name.
  [[nodiscard]] Compared Compare(const ProgressMaps& maps, const Write& write,
                                 std::vector<FlagSet>& changes);

  // Starts a pass over the whole table, which reports each difference with the copy (unless
  // `report` is false: it only takes the copy) and leaves the copy equal to the table. A pass
  // already in progress goes on, reporting if either asked.
  void StartPass(bool report);
  [[nodiscard]] bool Passing() const { return pass_.has_value(); }
  // The next `slots` slots of the pass (BoolMap's, then ValMap's); true once the pass is done,
  // which takes the copy.
  [[nodiscard]] bool PassStep(const ProgressMaps& maps, int slots, std::vector<FlagSet>& changes);

  // Entries in the copy, BoolMap's then ValMap's.
  [[nodiscard]] std::size_t Size(FlagMap map) const { return Of(map).index.size(); }

 private:
  struct Hash {
    // NOLINTNEXTLINE(readability-identifier-naming) -- the standard library's name for it
    using is_transparent = void;  // lookups by std::u16string_view
    std::size_t operator()(std::u16string_view text) const {
      return std::hash<std::u16string_view>{}(text);
    }
  };
  using Index = std::unordered_map<std::u16string, int, Hash, std::equal_to<>>;

  // One map's copy: its slots as the table has them, and each key's slot.
  struct Slot {
    bool occupied = false;
    std::u16string key;
    int32_t value = 0;
  };
  struct MapCopy {
    std::vector<Slot> slots;
    Index index;
  };

  struct Pass {
    bool report = false;
    FlagMap map = FlagMap::kBool;
    int slot = 0;
    bool restructured = false;  // a key appeared, moved or went: the index is rebuilt at the end
    // Keys that left a slot during the pass, with their value: removed unless the pass finds them
    // in another slot.
    std::unordered_map<std::u16string, int32_t, Hash, std::equal_to<>> left;
  };

  [[nodiscard]] MapCopy& Of(FlagMap map) { return map == FlagMap::kBool ? bools_ : values_; }
  [[nodiscard]] const MapCopy& Of(FlagMap map) const {
    return map == FlagMap::kBool ? bools_ : values_;
  }
  // The copy's slot `slot`, or null past its slots.
  [[nodiscard]] static Slot* SlotAt(MapCopy& copy, int slot);

  // One slot of the pass; and the end of one map's slots.
  template <typename V>
  void PassSlot(Pass& pass, const ue::TMap<ue::FString, V>& table, std::vector<FlagSet>& changes);
  // Ends the pass after ValMap's slots.
  void EndOfMap(Pass& pass, std::vector<FlagSet>& changes);
  // The setter a pass names for a change: a hook's, if it wrote the key since the last pass.
  [[nodiscard]] Setter SetterOf(std::u16string_view key) const;
  void Report(const Pass& pass, std::u16string_view key, std::optional<int32_t> old,
              std::optional<int32_t> now, std::vector<FlagSet>& changes) const;

  MapCopy bools_;
  MapCopy values_;
  bool taken_ = false;
  std::optional<Pass> pass_;
  // Symbols the hooks wrote that the copy didn't have, with the setter.
  std::unordered_map<std::u16string, Setter, Hash, std::equal_to<>> unresolved_;
};

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_FLAG_COPY_H_
