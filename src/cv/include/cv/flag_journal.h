// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The flag journal's logic, apart from the game (cv/progress.cc wires it to the hooks, the queue
// and the table): the writes the hooks record, compared with the copy of the table
// (cv/flag_copy.h) in a job of steps; the pass over the whole table, after a transition and every
// 5 s in the world; and what a change of the flow does to the copy (cv/flow.h).
#ifndef SRC_CV_INCLUDE_CV_FLAG_JOURNAL_H_
#define SRC_CV_INCLUDE_CV_FLAG_JOURNAL_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

#include "base/memory.h"
#include "cv/events.h"
#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "ue/containers.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// What the flag journal saw since the DLL loaded, for dev's `flags` command and the in-game suite.
struct FlagWrites {
  memory::Address set_game_progress = 0;  // the hooked implementations (0: not hooked)
  memory::Address set_game_progress_int = 0;
  int64_t recorded = 0;   // writes the hooks recorded
  int64_t dropped = 0;    // writes the hooks couldn't record (too many in a tick)
  int64_t changed = 0;    // writes that changed their flag
  int64_t unchanged = 0;  // writes of the value the flag held
  int64_t unknown = 0;    // writes of a symbol the copy didn't have (or too long), left to a pass
  int64_t outside = 0;    // writes not compared: no copy taken, or the game between two states
  int64_t passes = 0;     // whole-table passes finished
  int64_t found = 0;      // changes the passes reported
  bool taken = false;     // whether the copy is taken
  std::size_t bools = 0;  // its entries
  std::size_t values = 0;
};

class FlagJournal {
 public:
  // A symbol longer than this is recorded cut, and left to a pass. The longest the table held in
  // the test save is 44 (research/engine.md, "The progress flags: setters and loads").
  static constexpr std::size_t kSymbolChars = 96;
  // Writes held between two ticks: past this, a write is dropped and a pass finds what it changed.
  // Resting at a Mistle writes 60 in a tick.
  static constexpr std::size_t kMaxPending = 1024;
  // A step, of either job, compares this many writes or passes this many slots, never both (a key
  // compared in place each): 512 slots took 108 us at most, 500 writes at most 563 us in four runs
  // and 1.1 ms in a fifth (research/engine.md, "The flag journal's cost").
  static constexpr std::size_t kWritesPerStep = 512;
  static constexpr int kSlotsPerStep = 512;
  // The safety net: in the world, a pass every 5 s (300 ticks at 60 frames a second).
  static constexpr uint64_t kTicksBetweenPasses = 300;

  FlagJournal();

  // On the game thread: whether a queued job is still comparing observed writes.
  [[nodiscard]] bool WritesPending(ue::GameThread game_thread) const {
    game_thread.Check();
    return queued_.writes;
  }

  // From a hook's observer, on any thread (the game's setters run on the game thread): copies the
  // symbol without allocating.
  void Record(ue::FString symbol, FlagMap map, Setter setter, uint64_t tick);

  // The jobs a tick asks for, each once until it ends.
  struct Jobs {
    bool writes = false;  // CompareWrites, until it returns kDone
    bool pass = false;    // PassStep, until it returns kDone
  };
  // Each tick, on the game thread: acts on the flow's change (what the copy does), starts the pass
  // every kTicksBetweenPasses in the world, and says which jobs to queue now.
  [[nodiscard]] Jobs OnTick(const std::optional<FlowChange>& change, bool in_field, uint64_t tick);

  // On the game thread, as are PassStep and Seen. A step of the writes job: up to kWritesPerStep
  // of the recorded writes against the copy and `maps` (none: no table). Adds the FlagSet events,
  // and one FlagWritesUnchanged per setter.
  [[nodiscard]] ue::Step CompareWrites(const std::optional<ProgressMaps>& maps, bool in_field,
                                       std::vector<Event>& events);
  // A step of the pass job: while writes are recorded, compares them as CompareWrites does, so that
  // a change a hook saw is reported with its setter and its write's tick, not found by the pass;
  // once there are none, kSlotsPerStep slots of `maps`, the changes found there as events at
  // `tick`.
  [[nodiscard]] ue::Step PassStep(const std::optional<ProgressMaps>& maps, bool in_field,
                                  uint64_t tick, std::vector<Event>& events);

  // What it saw (the hooks' addresses left 0).
  [[nodiscard]] FlagWrites Seen();

 private:
  struct RecordedWrite {
    std::array<char16_t, kSymbolChars> symbol{};
    int length = 0;  // the whole symbol's: more than kSymbolChars if it was cut
    FlagMap map = FlagMap::kBool;
    Setter setter = Setter::kNone;
    uint64_t tick = 0;
  };

  // Takes the writes recorded since the last batch; false if there are none.
  bool TakeBatch();
  // Compares up to kWritesPerStep writes, taking a batch when the last is done; false once none
  // are left.
  bool CompareSome(const std::optional<ProgressMaps>& maps, bool in_field,
                   std::vector<Event>& events);
  void Compare(const ProgressMaps& maps, std::vector<Event>& events);
  void Apply(CopyAction action);

  // Guarded by mutex_: written by the observers, on any thread, and taken by the game thread.
  std::mutex mutex_;
  std::vector<RecordedWrite> pending_;  // reserved: recording never allocates
  int64_t recorded_ = 0;
  int64_t dropped_ = 0;

  // The game thread's only, unguarded.
  FlagCopy copy_;
  std::vector<RecordedWrite> batch_;  // swapped with pending_, compared in steps
  std::size_t next_ = 0;
  Jobs queued_;
  uint64_t last_pass_ = 0;  // the tick the last pass ended
  FlagWrites seen_;
};

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_FLAG_JOURNAL_H_
