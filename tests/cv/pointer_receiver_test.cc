// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/pointer_receiver.h"

#include <initializer_list>

#include "doctest/doctest.h"

namespace cvap::cv {
namespace {

constexpr PointerOwner kOwner{.generation = 9, .selection = 2, .focus = 4};
constexpr PointerHit kStrip{.owner = kOwner, .control = 1};
constexpr PointerHit kStock{.owner = kOwner};
constexpr PointerHit kBack{.owner = kOwner, .control = 2, .modal = true};
constexpr PointerHit kShield{.owner = kOwner, .modal = true};
using enum PointerButton;

TEST_CASE("pointer receiver hands off one captured primary pair on the same control") {
  PointerReceiver receiver(kOwner);
  const auto down = receiver.Down(kPrimary, kStrip);
  CHECK(down.consumed);
  CHECK(down.capture == PointerCapture::kAcquire);
  CHECK(down.action == PointerAction::kPress);
  CHECK_FALSE(receiver.CanRestore(kOwner));
  const auto up = receiver.Up(kPrimary, kStrip, true);
  CHECK(up.consumed);
  CHECK(up.capture == PointerCapture::kRelease);
  CHECK(up.action == PointerAction::kRelease);
  CHECK(receiver.CanRestore(kOwner));
  CHECK_FALSE(receiver.CanDetach());
  const auto duplicate = receiver.Up(kPrimary, kStrip, false);
  CHECK(duplicate.consumed);
  CHECK(duplicate.action == PointerAction::kNone);
}

TEST_CASE("pointer receiver preserves stock drags and cancels private drag out") {
  PointerReceiver receiver(kOwner);
  for (const auto button : {kPrimary, kSecondary, kMiddle}) {
    CHECK_FALSE(receiver.Down(button, kStock).consumed);
    CHECK_FALSE(receiver.Up(button, kStrip, false).consumed);
  }
  REQUIRE(receiver.Down(kPrimary, kStrip).consumed);
  const auto up = receiver.Up(kPrimary, kStock, true);
  CHECK(up.consumed);
  CHECK(up.action == PointerAction::kCancel);
}

TEST_CASE("pointer receiver consumes the shield and never activates on secondary or middle") {
  PointerReceiver receiver(kOwner);
  for (const auto button : {kPrimary, kSecondary, kMiddle}) {
    const auto down = receiver.Down(button, kShield);
    CHECK(down.consumed);
    CHECK(down.action == PointerAction::kNone);
    CHECK(down.capture == PointerCapture::kAcquire);
    const auto up = receiver.Up(button, kBack, true);
    CHECK(up.consumed);
    CHECK(up.action == PointerAction::kNone);
    CHECK(up.capture == PointerCapture::kRelease);
  }
  for (const auto button : {kSecondary, kMiddle}) {
    CHECK(receiver.Down(button, kBack).consumed);
    CHECK(receiver.Up(button, kBack, true).action == PointerAction::kNone);
  }
}

TEST_CASE("pointer receiver cancels stale controls even after the original view returns") {
  PointerReceiver receiver(kOwner);
  REQUIRE(receiver.Down(kPrimary, kBack).action == PointerAction::kPress);
  auto release = kBack;
  SUBCASE("different child") { release.control = 3; }
  SUBCASE("dismissal during press") {
    receiver.Observe(kOwner, false);
    receiver.Observe(kOwner, true);
  }
  SUBCASE("duplicate down") {
    const auto again = receiver.Down(kPrimary, kBack);
    CHECK(again.consumed);
    CHECK(again.action == PointerAction::kNone);
  }
  SUBCASE("orphan secondary up") { CHECK(receiver.Up(kSecondary, kShield, true).consumed); }
  const auto up = receiver.Up(kPrimary, release, true);
  CHECK(up.consumed);
  CHECK(up.action == PointerAction::kCancel);
}

TEST_CASE("pointer receiver retires on expiry and drains all held buttons before detach") {
  PointerReceiver receiver(kOwner);
  REQUIRE(receiver.Down(kPrimary, kBack).action == PointerAction::kPress);
  REQUIRE(receiver.Down(kSecondary, kShield).consumed);
  auto stale = kOwner;
  SUBCASE("new root reuses controls") { ++stale.generation; }
  SUBCASE("selection replaced") { ++stale.selection; }
  SUBCASE("original focus expired") { stale.focus = 0; }
  SUBCASE("shutdown") { receiver.Stop(); }
  receiver.Observe(stale, true);
  receiver.Observe(kOwner, true);
  CHECK_FALSE(receiver.CanDetach());
  CHECK_FALSE(receiver.CanRestore(kOwner));
  auto first = receiver.Up(kPrimary, kBack, true);
  CHECK(first.consumed);
  CHECK(first.action == PointerAction::kCancel);
  CHECK(first.capture == PointerCapture::kNone);
  CHECK_FALSE(receiver.CanDetach());
  auto last = receiver.Up(kSecondary, kStock, true);
  CHECK(last.consumed);
  CHECK(last.capture == PointerCapture::kRelease);
  CHECK(receiver.CanDetach());
  CHECK_FALSE(receiver.CanRestore(kOwner));
  receiver.Stop();
  CHECK(receiver.CanDetach());
}

TEST_CASE("pointer receiver never releases someone else's capture or hands off a lost press") {
  PointerReceiver receiver(kOwner);
  REQUIRE(receiver.Down(kPrimary, kStrip).action == PointerAction::kPress);
  bool captured = false;
  SUBCASE("capture refused") {}
  SUBCASE("loss then capture appears to be back") {
    receiver.CaptureLost();
    CHECK_FALSE(receiver.CanDetach());
    captured = true;
  }
  const auto up = receiver.Up(kPrimary, kStrip, captured);
  CHECK(up.consumed);
  CHECK(up.capture == PointerCapture::kNone);
  CHECK(up.action == PointerAction::kCancel);
  CHECK(receiver.CanDetach());
}

TEST_CASE("pointer receiver cancels chords even if the secondary releases first") {
  PointerReceiver receiver(kOwner);
  REQUIRE(receiver.Down(kPrimary, kBack).consumed);
  const auto other = receiver.Down(kSecondary, kShield);
  CHECK(other.consumed);
  CHECK(other.capture == PointerCapture::kNone);
  CHECK(receiver.Up(kSecondary, kShield, true).capture == PointerCapture::kNone);
  CHECK(receiver.Up(kPrimary, kBack, true).action == PointerAction::kCancel);
}

TEST_CASE("pointer receiver does not retarget a down that discovers owner loss") {
  PointerReceiver receiver(kOwner);
  const auto down = receiver.Down(kSecondary, {.owner = {}, .modal = true});
  CHECK(down.consumed);
  CHECK(down.action == PointerAction::kNone);
  CHECK_FALSE(receiver.CanDetach());
  CHECK(receiver.Up(kSecondary, kStock, false).consumed);
  CHECK(receiver.CanDetach());
}

TEST_CASE("pointer receiver fences duplicate downs without stealing an outstanding stock up") {
  PointerReceiver receiver(kOwner);
  REQUIRE_FALSE(receiver.Down(kPrimary, kStock).consumed);
  const auto duplicate = receiver.Down(kPrimary, kBack);
  CHECK(duplicate.consumed);
  CHECK(duplicate.action == PointerAction::kNone);
  CHECK(duplicate.capture == PointerCapture::kNone);
  CHECK_FALSE(receiver.Up(kPrimary, kShield, false).consumed);
}

TEST_CASE("pointer receiver cannot release unrequested capture during a stock drag") {
  PointerReceiver receiver(kOwner);
  REQUIRE_FALSE(receiver.Down(kPrimary, kStock).consumed);
  const auto other = receiver.Down(kSecondary, kShield);
  CHECK(other.consumed);
  CHECK(other.capture == PointerCapture::kNone);
  const auto up = receiver.Up(kSecondary, kShield, false);
  CHECK(up.consumed);
  CHECK(up.capture == PointerCapture::kNone);
  CHECK_FALSE(receiver.Retired());
  CHECK_FALSE(receiver.Up(kPrimary, kStrip, false).consumed);
}

TEST_CASE("pointer receiver requires fresh focus and a live owner to restore") {
  auto invalid = kOwner;
  SUBCASE("missing generation") { invalid.generation = 0; }
  SUBCASE("missing selection") { invalid.selection = 0; }
  SUBCASE("missing focus") { invalid.focus = 0; }
  const PointerReceiver invalid_receiver(invalid);
  CHECK(invalid_receiver.Retired());
  CHECK_FALSE(invalid_receiver.CanRestore(invalid));

  PointerReceiver receiver(kOwner);
  REQUIRE(receiver.Down(kPrimary, kBack).action == PointerAction::kPress);
  auto expired = kBack;
  expired.owner = invalid;
  CHECK(receiver.Up(kPrimary, expired, true).action == PointerAction::kCancel);
  CHECK_FALSE(receiver.CanRestore(kOwner));
  CHECK(receiver.CanDetach());
}

TEST_CASE("pointer receiver blocks stale modal events until the layer is actually detached") {
  PointerReceiver receiver(kOwner);
  receiver.Stop();
  CHECK(receiver.CanDetach());
  const auto down = receiver.Down(kPrimary, kBack);
  CHECK(down.consumed);
  CHECK(down.action == PointerAction::kNone);
  CHECK_FALSE(receiver.CanDetach());
  CHECK(receiver.Up(kPrimary, kStock, false).consumed);
  CHECK(receiver.CanDetach());
  CHECK(receiver.Up(kPrimary, kShield, false).consumed);
  CHECK_FALSE(receiver.Down(kPrimary, kStock).consumed);
  CHECK_FALSE(receiver.Up(kPrimary, kStock, false).consumed);
}

}  // namespace
}  // namespace cvap::cv
