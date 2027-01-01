// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The title probe's visits and window, from the choice menu's lifecycle in its cooked bytecode
// (research/engine.md, "The title's network choice: opening probe"): OnStartOpening, an opening
// animation, OnOpen; DecideMenu or Cancel closes it; the manager may open the same object again.

#include "cv/title_probe.h"

#include <cstdint>
#include <optional>

#include "doctest/doctest.h"

namespace cvap::cv {

namespace {

using Menu = TitleProbe::Menu;
using First = TitleProbe::First;
using End = TitleProbe::End;
constexpr uint64_t kTop = 0x1000;
constexpr uint64_t kOther = 0x2000;

// Queues and runs the look of tick `tick` in an armed window, as the game thread would.
TitleProbe::Seen LookAll(TitleProbe& probe, uint64_t tick, uint64_t menu, Menu state) {
  const std::optional<uint64_t> token = probe.Tick(true, tick);
  REQUIRE(token);
  REQUIRE(probe.Begin(token.value_or(0)));
  return probe.See(menu, state, tick);
}

// The same look's completed visit, if any.
std::optional<TitleProbe::Visit> Look(TitleProbe& probe, uint64_t tick, uint64_t menu, Menu state) {
  return LookAll(probe, tick, menu, state).visit;
}

// The visit a look completed, or number 0 (visits count from 1) for none.
TitleProbe::Visit Seen(const std::optional<TitleProbe::Visit>& visit) {
  return visit.value_or(TitleProbe::Visit{});
}

}  // namespace

TEST_CASE("a menu seen opening and then open is early, with its opening ticks") {
  TitleProbe probe;
  probe.Arm(0);
  CHECK_FALSE(Look(probe, 1, 0, Menu::kAbsent));
  CHECK_FALSE(Look(probe, 2, kTop, Menu::kOpening));
  CHECK_FALSE(Look(probe, 3, kTop, Menu::kOpening));
  const auto visit = Seen(Look(probe, 7, kTop, Menu::kOpen));
  REQUIRE_NE(visit.number, 0);
  CHECK_EQ(visit.first, First::kEarly);
  CHECK_EQ(visit.opening_ticks, 5);
  CHECK_EQ(visit.number, 1);
  CHECK_FALSE(visit.same_address);
  CHECK_FALSE(visit.replacement);
  CHECK_FALSE(Look(probe, 8, kTop, Menu::kOpen));  // one-shot
}

TEST_CASE("a menu first seen open is late, not a pass") {
  TitleProbe probe;
  probe.Arm(0);
  const auto visit = Seen(Look(probe, 1, kTop, Menu::kOpen));
  REQUIRE_NE(visit.number, 0);
  CHECK_EQ(visit.first, First::kLate);
  CHECK_EQ(visit.opening_ticks, 0);
}

TEST_CASE("a contradictory reading is unknown, and so is an opening menu that never opens") {
  TitleProbe probe;
  probe.Arm(0);
  auto visit = Seen(Look(probe, 1, kTop, Menu::kUnknown));
  REQUIRE_NE(visit.number, 0);
  CHECK_EQ(visit.first, First::kUnknown);
  CHECK_FALSE(Look(probe, 2, kTop, Menu::kOpen));  // the same visit, already reported
  CHECK_FALSE(Look(probe, 3, 0, Menu::kAbsent));

  CHECK_FALSE(Look(probe, 4, kTop, Menu::kOpening));
  const TitleProbe::Seen seen = LookAll(probe, 5, 0, Menu::kAbsent);
  visit = Seen(seen.ended);
  REQUIRE_NE(visit.number, 0);
  CHECK_EQ(visit.first, First::kUnknown);
  CHECK_EQ(visit.number, 2);
  CHECK_FALSE(seen.ended_by_replacement);
  CHECK_FALSE(seen.visit);
  CHECK_FALSE(seen.details);
}

TEST_CASE("only an early or late visit of the right menu is queried; another class is not") {
  TitleProbe probe;
  probe.Arm(0);
  // ReadMenu reads another class as unknown: its number and reason only, nothing queried.
  TitleProbe::Seen seen = LookAll(probe, 1, kTop, Menu::kUnknown);
  CHECK_EQ(Seen(seen.visit).first, First::kUnknown);
  CHECK_FALSE(seen.details);
  CHECK_FALSE(seen.sample_pieces);
  CHECK_FALSE(LookAll(probe, 2, 0, Menu::kAbsent).details);

  seen = LookAll(probe, 3, kTop, Menu::kOpen);
  CHECK_EQ(Seen(seen.visit).first, First::kLate);
  CHECK(seen.details);
  CHECK_FALSE(LookAll(probe, 4, 0, Menu::kAbsent).details);

  CHECK_FALSE(LookAll(probe, 5, kTop, Menu::kOpening).details);
  seen = LookAll(probe, 6, kTop, Menu::kOpen);
  CHECK_EQ(Seen(seen.visit).first, First::kEarly);
  CHECK(seen.details);
}

TEST_CASE("an opening menu replaced by a closing one at another address ends unknown") {
  TitleProbe probe;
  probe.Arm(0);
  CHECK_FALSE(Look(probe, 1, kTop, Menu::kOpening));
  const TitleProbe::Seen seen = LookAll(probe, 2, kOther, Menu::kClosing);
  CHECK_EQ(Seen(seen.ended).number, 1);
  CHECK_EQ(Seen(seen.ended).first, First::kUnknown);
  CHECK(seen.ended_by_replacement);
  CHECK_FALSE(seen.visit);  // a closing menu begins no visit
  CHECK_FALSE(seen.details);
  CHECK_FALSE(seen.sample_pieces);
  CHECK_EQ(Seen(Look(probe, 3, kOther, Menu::kOpen)).number, 2);  // late, once it is open
}

TEST_CASE("the eighth visit replaced while opening ends the window, querying nothing new") {
  TitleProbe probe;
  probe.Arm(0);
  uint64_t tick = 1;
  for (int visit = 1; visit < TitleProbe::kMaxVisits; ++visit) {
    REQUIRE_EQ(Seen(Look(probe, tick++, kTop, Menu::kOpen)).number, visit);
    CHECK_FALSE(Look(probe, tick++, 0, Menu::kAbsent));
  }
  REQUIRE(LookAll(probe, tick++, kTop, Menu::kOpening).sample_pieces);
  const TitleProbe::Seen seen = LookAll(probe, tick, kOther, Menu::kOpening);
  CHECK_EQ(Seen(seen.ended).number, TitleProbe::kMaxVisits);
  CHECK_EQ(Seen(seen.ended).first, First::kUnknown);
  CHECK(seen.ended_by_replacement);
  CHECK_FALSE(seen.visit);
  CHECK_FALSE(seen.details);
  CHECK_FALSE(seen.sample_pieces);
  CHECK_FALSE(probe.Armed());
  CHECK_EQ(probe.TakeEnd(), End::kVisits);
}

TEST_CASE("an opening menu replaced by another address is unknown; the new one begins at once") {
  TitleProbe probe;
  probe.Arm(0);
  CHECK_FALSE(Look(probe, 1, kTop, Menu::kOpening));
  const TitleProbe::Seen seen = LookAll(probe, 2, kOther, Menu::kOpening);
  const auto old = seen.ended.value_or(TitleProbe::Visit{});
  CHECK_EQ(old.number, 1);
  CHECK_EQ(old.first, First::kUnknown);
  CHECK_FALSE(seen.visit);
  CHECK(seen.ended_by_replacement);
  // The replacement's first reading is its own: opening, so its pieces are sampled now.
  CHECK(seen.sample_pieces);
  CHECK_EQ(seen.sample_visit, 2);
  const auto replacement = Seen(Look(probe, 4, kOther, Menu::kOpen));
  CHECK_EQ(replacement.number, 2);
  CHECK_EQ(replacement.first, First::kEarly);
  CHECK_EQ(replacement.opening_ticks, 2);
  CHECK(replacement.replacement);  // not a pass, whatever its first reading
  CHECK_FALSE(replacement.same_address);
}

TEST_CASE("a replacement first read open or unknown is late or unknown, not early later") {
  TitleProbe probe;
  probe.Arm(0);
  CHECK_FALSE(Look(probe, 1, kTop, Menu::kOpening));
  TitleProbe::Seen seen = LookAll(probe, 2, kOther, Menu::kOpen);
  CHECK_EQ(seen.ended.value_or(TitleProbe::Visit{}).first, First::kUnknown);
  CHECK_EQ(Seen(seen.visit).first, First::kLate);
  CHECK(Seen(seen.visit).replacement);
  CHECK_FALSE(seen.sample_pieces);
  // A later opening reading of the same address can't make it early.
  CHECK_FALSE(Look(probe, 3, kOther, Menu::kOpening));
  CHECK_FALSE(Look(probe, 4, kOther, Menu::kOpen));

  TitleProbe unknown;
  unknown.Arm(0);
  REQUIRE_EQ(Seen(Look(unknown, 1, kTop, Menu::kOpen)).first, First::kLate);
  seen = LookAll(unknown, 2, kOther, Menu::kUnknown);
  CHECK_FALSE(seen.ended);  // the first visit was already reported
  CHECK_EQ(Seen(seen.visit).first, First::kUnknown);
  CHECK(Seen(seen.visit).replacement);
  CHECK_FALSE(Look(unknown, 3, kOther, Menu::kOpening));
  CHECK_FALSE(Look(unknown, 4, kOther, Menu::kOpen));
}

TEST_CASE("the pieces are sampled only when a visit begins opening") {
  TitleProbe probe;
  probe.Arm(0);
  CHECK_FALSE(LookAll(probe, 1, 0, Menu::kAbsent).sample_pieces);
  CHECK_FALSE(LookAll(probe, 2, kTop, Menu::kClosing).sample_pieces);
  TitleProbe::Seen seen = LookAll(probe, 3, kTop, Menu::kOpening);
  CHECK(seen.sample_pieces);
  CHECK_EQ(seen.sample_visit, 1);
  CHECK_FALSE(LookAll(probe, 4, kTop, Menu::kOpening).sample_pieces);  // once a visit
  seen = LookAll(probe, 5, kTop, Menu::kOpen);
  CHECK_FALSE(seen.sample_pieces);  // the open report is apart
  CHECK_EQ(Seen(seen.visit).first, First::kEarly);
  CHECK_FALSE(LookAll(probe, 6, 0, Menu::kAbsent).sample_pieces);
  // A visit first seen open or unknown has no opening to sample.
  CHECK_FALSE(LookAll(probe, 7, kTop, Menu::kOpen).sample_pieces);
  CHECK_FALSE(LookAll(probe, 8, 0, Menu::kAbsent).sample_pieces);
  CHECK_FALSE(LookAll(probe, 9, kTop, Menu::kUnknown).sample_pieces);
}

TEST_CASE("the same address opening again after it closed is reported as the same address") {
  TitleProbe probe;
  probe.Arm(0);
  CHECK_FALSE(Look(probe, 1, kTop, Menu::kOpening));
  REQUIRE_NE(Seen(Look(probe, 2, kTop, Menu::kOpen)).number, 0);
  CHECK_FALSE(Look(probe, 3, kTop, Menu::kClosing));
  CHECK_FALSE(Look(probe, 4, kTop, Menu::kAbsent));  // closed but still named
  CHECK_FALSE(Look(probe, 5, kTop, Menu::kOpening));
  const auto again = Seen(Look(probe, 6, kTop, Menu::kOpen));
  REQUIRE_NE(again.number, 0);
  CHECK(again.same_address);  // an address only: not proof of the same object
  CHECK_FALSE(again.replacement);
  CHECK_EQ(again.first, First::kEarly);
  CHECK_EQ(again.number, 2);
}

TEST_CASE("a closing menu starts no visit") {
  TitleProbe probe;
  probe.Arm(0);
  CHECK_FALSE(Look(probe, 1, kTop, Menu::kClosing));
  CHECK_FALSE(Look(probe, 2, kTop, Menu::kClosing));
  const auto visit = Look(probe, 3, kTop, Menu::kOpening);
  CHECK_FALSE(visit);
  CHECK_EQ(Seen(Look(probe, 4, kTop, Menu::kOpen)).number, 1);
}

TEST_CASE("an idle title ends the window at its limit with no visit") {
  TitleProbe probe;
  probe.Arm(100);
  for (uint64_t tick = 100; tick < 100 + TitleProbe::kLimitTicks; ++tick) {
    const auto token = probe.Tick(true, tick);
    REQUIRE(token);
    REQUIRE(probe.Begin(token.value_or(0)));
    CHECK_FALSE(probe.See(0, Menu::kAbsent, tick).visit);
  }
  CHECK_FALSE(probe.Tick(true, 100 + TitleProbe::kLimitTicks));
  CHECK_FALSE(probe.Armed());
  CHECK_EQ(probe.TakeEnd(), End::kExpired);
  CHECK_EQ(probe.TakeEnd(), End::kNone);
  CHECK_FALSE(probe.Tick(true, 200 + TitleProbe::kLimitTicks));  // stays stopped
}

TEST_CASE("leaving the title ends the window and makes the queued look stale") {
  TitleProbe probe;
  probe.Arm(0);
  const auto token = probe.Tick(true, 1);
  REQUIRE(token);
  CHECK_FALSE(probe.Tick(false, 2));  // Continue: the flow left the title
  CHECK_EQ(probe.TakeEnd(), End::kDeparted);
  CHECK_FALSE(probe.Begin(token.value_or(0)));
  CHECK_FALSE(probe.Tick(true, 3));  // back at the title: not armed again by itself
}

TEST_CASE("one look at a time, and a stale look doesn't release the next window's") {
  TitleProbe probe;
  probe.Arm(0);
  const auto stale = probe.Tick(true, 1);
  REQUIRE(stale);
  CHECK_FALSE(probe.Tick(true, 2));  // still queued
  probe.Arm(3);                      // the command again
  const auto fresh = probe.Tick(true, 3);
  REQUIRE(fresh);
  CHECK_FALSE(probe.Begin(stale.value_or(0)));
  CHECK_FALSE(probe.Tick(true, 4));  // the fresh look is still pending
  CHECK(probe.Begin(fresh.value_or(0)));
  CHECK(probe.Tick(true, 5));
}

TEST_CASE("the window ends after its last visit") {
  TitleProbe probe;
  probe.Arm(0);
  uint64_t tick = 1;
  for (int visit = 1; visit <= TitleProbe::kMaxVisits; ++visit) {
    const auto seen = Seen(Look(probe, tick++, kTop, Menu::kOpen));
    REQUIRE_NE(seen.number, 0);
    CHECK_EQ(seen.number, visit);
    CHECK_FALSE(Look(probe, tick++, 0, Menu::kAbsent));
  }
  CHECK_FALSE(probe.Armed());
  CHECK_EQ(probe.TakeEnd(), End::kVisits);
  CHECK_FALSE(probe.Tick(true, tick));
}

TEST_CASE("stopping ends the window and the look already queued") {
  TitleProbe probe;
  probe.Arm(0);
  const auto token = probe.Tick(true, 1);
  REQUIRE(token);
  probe.Stop();
  CHECK_FALSE(probe.Begin(token.value_or(0)));
  CHECK_FALSE(probe.Tick(true, 2));
  CHECK_EQ(probe.TakeEnd(), End::kStopped);
  // A window that never started has nothing to say at Stop.
  TitleProbe idle;
  idle.Stop();
  CHECK_EQ(idle.TakeEnd(), End::kNone);
}

}  // namespace cvap::cv
