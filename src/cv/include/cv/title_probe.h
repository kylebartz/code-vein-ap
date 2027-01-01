// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Development builds only: a read-only probe of the title's network choice (WDT_TitleTopMenu_C)
// for #117. It answers whether a new instance of the choice can be seen opening (opening, not
// open, not closing) before its OnOpen starts listening, and which native function a
// SelectableInterface:SetSelectable call would dispatch to (research/engine.md, "The title's
// network choice: opening probe"). It changes nothing in the game: no selection, no decision, no
// interface call. It runs only while armed by the `title-probe` command, for at most kLimitTicks
// engine ticks and kMaxVisits, and only at the title.
#ifndef SRC_CV_INCLUDE_CV_TITLE_PROBE_H_
#define SRC_CV_INCLUDE_CV_TITLE_PROBE_H_

#include <cstdint>
#include <optional>

#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// When to look and what a look's readings mean (pure: the unit tests drive it). An armed window
// ends on leaving the title, at kLimitTicks even with no visit, after kMaxVisits, or at Stop; a
// look queued before the end finds it ended (Begin) and does nothing. Menus are told apart by
// address only: the same address again is not proof of the same object.
class TitleProbe {
 public:
  // Engine ticks, not wall time: about 60 s at the title's 60 ticks a second, longer when frames
  // are slow.
  static constexpr uint64_t kLimitTicks = 3600;
  static constexpr int kMaxVisits = 8;

  // One look at the choice menu. Opening: IsMenuOpening, not IsMenuOpen, not IsMenuClosing. Open:
  // open, not opening, not closing. Unknown: contradictory readings or another class. Absent: no
  // menu, or one that is neither opening, open nor closing (closed but still named).
  enum class Menu : uint8_t { kAbsent, kOpening, kOpen, kClosing, kUnknown };
  // A visit's first sighting. Early: seen opening, then open. Late: first seen open. Unknown:
  // first seen unknown, or seen opening but gone (or replaced) before reading open. Closing starts
  // no visit. Only an early visit that isn't a replacement is the evidence asked for; late,
  // unknown and replacements are not a pass.
  enum class First : uint8_t { kEarly, kLate, kUnknown };
  enum class End : uint8_t { kNone, kDeparted, kExpired, kVisits, kStopped };

  // A visit's one-shot evidence. Same address: the previous visit of this window had the menu at
  // the same address (the first visit never has). Replacement: it began at a new address while
  // another visit was in progress; its first reading is its own, but how it appeared wasn't seen.
  struct Visit {
    int number = 0;
    bool same_address = false;
    bool replacement = false;
    First first = First::kUnknown;
    uint64_t opening_ticks = 0;  // from the first opening reading to the first open one (early)
  };

  // Starts a window at `tick` (again if one is running: its visits are forgotten).
  void Arm(uint64_t tick);
  [[nodiscard]] bool Armed() const { return armed_; }
  // The every-tick part: the token for a look to queue now, if any. Ends the window on leaving the
  // title or at its limit.
  [[nodiscard]] std::optional<uint64_t> Tick(bool at_title, uint64_t tick);
  // Why the last window ended, once, for the log; then kNone.
  [[nodiscard]] End TakeEnd();
  // Whether the look queued with `token` may run: not once its window ended.
  [[nodiscard]] bool Begin(uint64_t token);
  // What one look gives. Ended: a visit this look ended before it read open (gone, closing, or
  // replaced at another address), always unknown; its menu is no longer the one read, so nothing
  // of it may be queried. Visit: the visit this reading completed, of the menu just read (a
  // replacement's first reading can complete it at once). Details: whether that visit's menu may
  // be queried for its pieces, selection and dispatch: only an early or late visit, whose menu
  // read open with the right class; never an unknown one. Sample: whether this look began a visit
  // with the menu opening, when its pieces are sampled, apart from the open report.
  struct Seen {
    std::optional<Visit> ended;
    bool ended_by_replacement = false;
    std::optional<Visit> visit;
    bool details = false;
    bool sample_pieces = false;
    int sample_visit = 0;  // the visit the sample belongs to
  };
  // What the look read.
  [[nodiscard]] Seen See(uint64_t menu, Menu state, uint64_t tick);
  // Ends the window: the mod is unloading.
  void Stop();

 private:
  void Finish(End end);
  [[nodiscard]] Visit Report(First first, uint64_t tick);

  bool armed_ = false;
  bool pending_ = false;  // a look is queued
  uint64_t token_ = 0;    // changes with each window and each end
  uint64_t armed_at_ = 0;
  End end_ = End::kNone;
  int visits_ = 0;
  bool in_visit_ = false;
  bool reported_ = false;
  bool replacement_ = false;
  uint64_t menu_ = 0;       // this visit's menu address
  uint64_t last_menu_ = 0;  // the previous visit's
  uint64_t first_tick_ = 0;
};

// The `title-probe` command: arms the probe, on the game thread. Fails unless the game is settled
// at the title and the probe's declarations resolved (the dispatch's are optional: unresolved,
// the evidence says unknown).
[[nodiscard]] Result<void> ArmTitleProbe(ue::GameThread game_thread);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_TITLE_PROBE_H_
