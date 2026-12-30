// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/inventory_menu.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

#include "doctest/doctest.h"

#include "ap/connection_menu.h"

namespace cvap::ap {
namespace {

using enum MenuTarget;
static_assert(!std::is_copy_constructible_v<InventoryMenu>);

BoundCharacter Character() {
  return {.seed = std::string(256, 'A') + "終",
          .slot_name = "Æon" + std::string(120, 'B'),
          .slot = 7,
          .save_id = "0123456789abcdef"};
}

struct Dialog {
  explicit Dialog(std::uint64_t generation = 1) : menu(generation, Character()) {
    Apply(menu.Refresh(generation, Character(), "Connected", Retry::kUnknown));
  }

  MenuEffect Apply(MenuEffect effect) {
    if (effect.clear_drafts) password.clear();
    return effect;
  }

  MenuEffect Click(MenuTarget target) {
    CHECK(menu.Press(target, {41, 42}));
    return Apply(menu.Release(target));
  }

  MenuTicket Queue() {
    Click(kSettings);
    menu.SetServerPresent(true);
    auto effect = Click(kReconnect);
    REQUIRE(effect.ticket);
    return *effect.ticket;
  }

  InventoryMenu menu;
  std::string password;
};

TEST_CASE("inventory menu keeps a full bound pair even when status is unavailable") {
  Dialog dialog;
  auto& menu = dialog.menu;
  CHECK_EQ(menu.View().status, "AP Online");
  CHECK_EQ(menu.View().color, "green");

  for (const std::string_view link : {"Unavailable", "Disconnected", "unexpected"}) {
    dialog.Apply(menu.Refresh(1, Character(), link, Retry::kUnknown));
    auto view = menu.View();
    CHECK_EQ(view.status, "AP Unavailable");
    CHECK_FALSE(view.settings);
    CHECK_EQ(view.seed, Character().seed);
    CHECK_EQ(view.slot, Character().slot_name);
    CHECK_FALSE(view.edit_slot);
  }
}

TEST_CASE("inventory menu retries and manual disconnect depend on independent evidence") {
  Dialog dialog;
  auto& menu = dialog.menu;

  dialog.Apply(menu.Refresh(1, Character(), "Disconnected", Retry::kRetrying));
  dialog.Click(kSettings);
  CHECK_EQ(menu.View().status, "AP Connecting");
  CHECK_EQ(menu.View().color, "yellow");
  CHECK(menu.View().disconnect);
  CHECK_FALSE(menu.View().connect);

  dialog.Apply(menu.Refresh(1, Character(), "Connecting", Retry::kUnknown));
  CHECK(menu.View().disconnect);

  dialog.Apply(menu.Refresh(1, Character(), "Disconnected", Retry::kStopped));
  CHECK_EQ(menu.View().status, "AP Offline");
  CHECK_EQ(menu.View().color, "red");
  CHECK_FALSE(menu.View().disconnect);
  CHECK_FALSE(menu.View().connect);

  menu.SetServerPresent(true);
  auto request = dialog.Click(kConnect);
  REQUIRE(request.ticket);
  CHECK_EQ(menu.Take(*request.ticket).action, kConnect);
  CHECK_EQ(menu.View().status, "AP Offline");
}

TEST_CASE("inventory menu disables unverified and never submits an unbound draft") {
  InventoryMenu unknown(1, UnverifiedCharacter{});
  CHECK_FALSE(unknown.Refresh(1, UnverifiedCharacter{}, "Connected", Retry::kStopped).ticket);
  CHECK_EQ(unknown.View().character, "Unverified");
  CHECK_FALSE(unknown.View().settings);

  InventoryMenu menu(2, UnboundCharacter{});
  CHECK_FALSE(menu.Refresh(2, UnboundCharacter{}, "Unavailable", Retry::kUnknown).ticket);
  CHECK(menu.Press(kSettings, {1, 2}));
  CHECK(menu.Release(kSettings).consumed);
  CHECK_EQ(menu.View().character, "Unbound");
  CHECK(menu.View().edit_slot);

  CHECK(menu.Press(kSlot, {}));
  CHECK(menu.Release(kSlot).consumed);
  CHECK_EQ(menu.View().focus, kSlot);

  menu.SetServerPresent(true);
  for (auto action : {kConnect, kReconnect, kDisconnect, kYes}) {
    CHECK(menu.Press(action, {}));
    CHECK_FALSE(menu.Release(action).ticket);
  }
}

TEST_CASE("inventory menu accepts only a safe verified prefill and requires entry otherwise") {
  for (const std::string_view endpoint :
       {"room.test:38281", "wss://room.test:38281", "localhost"}) {
    CHECK_EQ(InventoryPrefill(endpoint), endpoint);
  }
  for (const std::string_view unsafe :
       {"", "wss://a:b@host", "user@host", "host?password=a", "host/path", "host#key", "host%40x",
        "bad host", "host:password", "ws://"}) {
    CHECK(InventoryPrefill(unsafe).empty());
  }

  Dialog dialog;
  dialog.Click(kSettings);
  CHECK_FALSE(dialog.Click(kReconnect).ticket);
  dialog.menu.SetServerPresent(!InventoryPrefill("room.test:38281").empty());
  CHECK(dialog.Click(kReconnect).ticket);
}

TEST_CASE("inventory menu stock gestures pass both halves even across a boundary") {
  Dialog dialog;
  auto& menu = dialog.menu;

  CHECK_FALSE(menu.Press(kInventory, {}));
  CHECK_FALSE(menu.Release(kSettings).consumed);
  CHECK_FALSE(menu.View().dimmed);

  CHECK(menu.Press(kSettings, {5, 6}));
  CHECK(menu.Release(kInventory).consumed);
  CHECK_FALSE(menu.View().dimmed);

  CHECK(menu.Press(kSettings, {5, 6}));
  CHECK(menu.Release(kSettings).consumed);
  CHECK(menu.View().dimmed);

  for (auto target : {kInventory, kSettings, kDimmer, kSlot}) {
    CHECK(dialog.Click(target).consumed);
    CHECK(menu.View().dimmed);
    CHECK_FALSE(menu.View().edit_slot);
  }

  dialog.Click(kPassword);
  CHECK(menu.View().mask_password);
  CHECK_EQ(menu.View().focus, kPassword);
  dialog.password = "dummy";

  CHECK(menu.Press(kServer, {}));
  auto close = dialog.Apply(menu.Back());
  REQUIRE(close.restore);
  CHECK_EQ(close.restore.value_or(InventoryFocus{}).selection, 5);
  CHECK_EQ(close.restore.value_or(InventoryFocus{}).focus, 6);
  CHECK(dialog.password.empty());
  CHECK(menu.Release(kInventory).consumed);
  CHECK_FALSE(menu.Back().restore);

  CHECK_FALSE(menu.Press(kInventory, {}));
  CHECK_FALSE(menu.Release(kInventory).consumed);
}

TEST_CASE("inventory menu disconnect defaults to No and needs a new complete Yes") {
  Dialog dialog;
  auto& menu = dialog.menu;
  dialog.Click(kSettings);

  for (auto cancel : {kNo, kBack}) {
    dialog.password = "dummy";
    CHECK_FALSE(dialog.Click(kDisconnect).ticket);
    CHECK(dialog.password.empty());
    CHECK(menu.View().confirm_disconnect);
    CHECK_EQ(menu.View().focus, kNo);
    CHECK_FALSE(dialog.Click(cancel).ticket);
    CHECK(menu.View().dimmed);
    CHECK_FALSE(menu.View().confirm_disconnect);
  }

  dialog.Click(kDisconnect);
  CHECK(menu.Press(kYes, {}));
  CHECK_FALSE(menu.Release(kDimmer).ticket);
  CHECK_FALSE(menu.Release(kYes).ticket);

  auto yes = dialog.Click(kYes);
  REQUIRE(yes.ticket);
  CHECK_FALSE(menu.Release(kYes).ticket);
  CHECK_EQ(menu.Take(*yes.ticket).action, kDisconnect);
  CHECK_FALSE(menu.Take(*yes.ticket).action);
  CHECK_FALSE(dialog.Click(kDisconnect).ticket);

  menu.Finish(*yes.ticket, MenuResult::kAccepted);
  CHECK_EQ(menu.View().status, "AP Online");
}

TEST_CASE("inventory menu retires on owner loss or any changed identity component") {
  for (int change = 0; change < 6; ++change) {
    Dialog dialog;
    auto& menu = dialog.menu;
    dialog.Click(kSettings);
    dialog.password = "dummy";
    CHECK(menu.Press(kDisconnect, {}));

    auto next = Character();
    if (change == 0) next.save_id = "fedcba9876543210";
    if (change == 1) ++next.slot;
    if (change == 2) next.seed += "1";
    if (change == 3) next.slot_name += "1";

    auto lost = dialog.Apply(menu.Refresh(
        change == 4 ? 0 : 1, change == 5 ? MenuIdentity(UnverifiedCharacter{}) : MenuIdentity(next),
        "Connected", Retry::kStopped));
    CHECK_FALSE(lost.restore);
    CHECK(dialog.password.empty());
    CHECK(menu.Release(kInventory).consumed);
    CHECK_FALSE(menu.View().dimmed);
    CHECK(menu.View().slot.empty());
    CHECK(menu.View().seed.empty());

    dialog.Apply(menu.Refresh(1, Character(), "Connected", Retry::kStopped));
    CHECK_FALSE(menu.View().settings);
  }
}

TEST_CASE("inventory menu tickets cannot cross roots even with reused serial") {
  Dialog first;
  auto stale = first.Queue();
  first.Apply(first.menu.Refresh(2, Character(), "Connected", Retry::kStopped));
  CHECK_FALSE(first.menu.Take(stale).action);

  Dialog next(2);
  auto current = next.Queue();
  CHECK_EQ(stale.serial, current.serial);
  CHECK_FALSE(next.menu.Take(stale).action);
  CHECK_EQ(next.menu.Take(current).action, kReconnect);

  next.menu.Finish(stale, MenuResult::kRejected);
  CHECK(next.menu.View().error.empty());
  CHECK_FALSE(next.menu.View().disconnect);

  next.menu.Finish(current, MenuResult::kWrongSeed);
  CHECK_EQ(next.menu.View().error, "Seed mismatch");
  CHECK_EQ(next.menu.View().seed, Character().seed);
}

TEST_CASE("inventory menu cancels unsent work and ignores late rejection after Back") {
  Dialog dialog;
  auto& menu = dialog.menu;
  auto queued = dialog.Queue();
  CHECK_FALSE(dialog.Click(kBack).ticket);
  CHECK_FALSE(menu.Take(queued).action);

  auto sent = dialog.Queue();
  menu.Finish(sent, MenuResult::kAccepted);
  CHECK_EQ(menu.Take(sent).action, kReconnect);
  CHECK_FALSE(menu.Take(sent).action);
  dialog.Click(kBack);

  auto fresh = dialog.Queue();
  menu.Finish(sent, MenuResult::kRejected);
  CHECK(menu.View().error.empty());
  CHECK_EQ(menu.Take(fresh).action, kReconnect);

  menu.Finish(fresh, MenuResult::kPassword);
  CHECK_EQ(menu.View().error, "Check password");
  CHECK_FALSE(menu.View().reconnect);
}

TEST_CASE("inventory menu cannot expose a character without a root") {
  const InventoryMenu menu(0, Character());
  CHECK(menu.View().seed.empty());
  CHECK(menu.View().slot.empty());
}

TEST_CASE("inventory menu freezes edits until one handoff clears credentials") {
  Dialog dialog;
  dialog.Click(kSettings);
  CHECK(dialog.menu.View().edit_credentials);
  dialog.menu.SetServerPresent(true);
  dialog.password = "dummy";

  auto effect = dialog.Click(kReconnect);
  REQUIRE(effect.ticket);
  CHECK_FALSE(dialog.menu.View().edit_credentials);
  CHECK_FALSE(dialog.password.empty());
  auto handoff = dialog.Apply(dialog.menu.Take(*effect.ticket));
  CHECK_EQ(handoff.action, kReconnect);
  CHECK(dialog.password.empty());
  CHECK_FALSE(dialog.menu.View().edit_credentials);

  dialog.menu.Finish(*effect.ticket, MenuResult::kUnreachable);
  CHECK(dialog.menu.View().edit_credentials);
  CHECK_EQ(dialog.menu.View().error, "Server unreachable");
}

TEST_CASE("inventory menu loss of status during confirmation consumes release") {
  Dialog dialog;
  dialog.Click(kSettings);
  dialog.Click(kDisconnect);
  CHECK(dialog.menu.Press(kYes, {}));

  auto close = dialog.Apply(dialog.menu.Refresh(1, Character(), "Unavailable", Retry::kUnknown));
  CHECK(close.clear_drafts);

  auto released = dialog.menu.Release(kYes);
  CHECK(released.consumed);
  CHECK_FALSE(released.ticket);
  CHECK_FALSE(dialog.menu.View().dimmed);
}

TEST_CASE("inventory menu never arms a disabled button across a completion") {
  Dialog dialog;
  auto ticket = dialog.Queue();
  CHECK_EQ(dialog.menu.Take(ticket).action, kReconnect);

  CHECK(dialog.menu.Press(kDisconnect, {}));
  dialog.menu.Finish(ticket, MenuResult::kRejected);
  CHECK(dialog.menu.Release(kDisconnect).consumed);
  CHECK_FALSE(dialog.menu.View().confirm_disconnect);

  CHECK(dialog.menu.Press(kReconnect, {}));
  dialog.menu.SetServerPresent(true);
  CHECK_FALSE(dialog.menu.Release(kReconnect).ticket);
}

TEST_CASE("inventory menu preserves a sent request through connecting and refusal") {
  Dialog dialog;
  auto ticket = dialog.Queue();
  CHECK_EQ(dialog.menu.Take(ticket).action, kReconnect);

  for (const std::string_view link : {"Connecting", "Connection refused"}) {
    auto effect = dialog.Apply(dialog.menu.Refresh(1, Character(), link, Retry::kUnknown));
    CHECK_FALSE(effect.restore);
    CHECK(dialog.menu.View().dimmed);
    CHECK_FALSE(dialog.menu.View().edit_credentials);
    CHECK_FALSE(dialog.menu.Take(ticket).action);
  }

  dialog.menu.Finish(ticket, MenuResult::kPassword);
  CHECK_EQ(dialog.menu.View().error, "Check password");
  CHECK(dialog.menu.View().edit_credentials);
  CHECK_EQ(dialog.menu.View().status, "AP Offline");

  Dialog queued;
  auto stale = queued.Queue();
  queued.Apply(queued.menu.Refresh(1, Character(), "Connecting", Retry::kUnknown));
  CHECK_FALSE(queued.menu.Take(stale).action);
}

TEST_CASE("inventory menu keeps a sent request through a gap in retry evidence") {
  Dialog dialog;
  auto& menu = dialog.menu;
  const auto ticket = dialog.Queue();
  REQUIRE_EQ(menu.Take(ticket).action, kReconnect);

  auto gap = dialog.Apply(menu.Refresh(1, Character(), "Disconnected", Retry::kUnknown));
  CHECK_FALSE(gap.restore);
  CHECK(menu.View().dimmed);
  CHECK_EQ(menu.View().status, "AP Unavailable");
  CHECK_FALSE(menu.View().edit_credentials);
  CHECK_FALSE(menu.View().disconnect);
  CHECK_FALSE(menu.View().reconnect);
  CHECK_FALSE(menu.View().connect);
  CHECK_FALSE(menu.Take(ticket).action);

  SUBCASE("a matching error arrives after the refusal") {
    dialog.Apply(menu.Refresh(1, Character(), "Connection refused", Retry::kUnknown));
    menu.Finish(ticket, MenuResult::kPassword);
    CHECK_EQ(menu.View().error, "Check password");
    CHECK(menu.View().edit_credentials);
  }
  SUBCASE("a matching error arrives before the refusal") {
    menu.Finish(ticket, MenuResult::kWrongSeed);
    CHECK_FALSE(menu.View().edit_credentials);
    dialog.Click(kPassword);
    CHECK_EQ(menu.View().focus, kServer);
    menu.SetServerPresent(true);

    dialog.Apply(menu.Refresh(1, Character(), "Connection refused", Retry::kUnknown));
    CHECK_EQ(menu.View().error, "Seed mismatch");
    CHECK(menu.View().edit_credentials);
    CHECK_FALSE(menu.View().connect);

    menu.SetServerPresent(true);
    CHECK(menu.View().connect);
  }
  SUBCASE("a different owner discards the reply") {
    dialog.Apply(menu.Refresh(2, Character(), "Disconnected", Retry::kUnknown));
    menu.Finish(ticket, MenuResult::kPassword);
    CHECK(menu.View().error.empty());
    CHECK_FALSE(menu.View().dimmed);
  }
  SUBCASE("a failed attachment check closes the dialog") {
    dialog.Apply(menu.Refresh(1, Character(), "Unavailable", Retry::kUnknown));
    menu.Finish(ticket, MenuResult::kPassword);
    CHECK(menu.View().error.empty());
    CHECK_FALSE(menu.View().dimmed);
  }
}

TEST_CASE("inventory menu keeps an early rejection across a later retry gap") {
  Dialog dialog;
  auto& menu = dialog.menu;
  const auto ticket = dialog.Queue();
  REQUIRE_EQ(menu.Take(ticket).action, kReconnect);
  dialog.Apply(menu.Refresh(1, Character(), "Connecting", Retry::kUnknown));
  menu.Finish(ticket, MenuResult::kWrongSeed);
  REQUIRE_EQ(menu.View().error, "Seed mismatch");

  dialog.Apply(menu.Refresh(1, Character(), "Disconnected", Retry::kUnknown));
  CHECK(menu.View().dimmed);
  CHECK_FALSE(menu.View().edit_credentials);
  CHECK_FALSE(menu.View().connect);
  CHECK_FALSE(menu.View().reconnect);
  CHECK_FALSE(menu.View().disconnect);
  CHECK_EQ(menu.View().error, "Seed mismatch");

  SUBCASE("the later refusal keeps the matching explanation") {
    dialog.Apply(menu.Refresh(1, Character(), "Connection refused", Retry::kUnknown));
    CHECK_EQ(menu.View().error, "Seed mismatch");
    CHECK(menu.View().edit_credentials);
  }
  SUBCASE("Back clears the error") {
    CHECK(menu.Back().consumed);
    CHECK(menu.View().error.empty());
  }
  SUBCASE("losing the attachment clears the error") {
    dialog.Apply(menu.Refresh(1, Character(), "Unavailable", Retry::kUnknown));
    CHECK(menu.View().error.empty());
    CHECK_FALSE(menu.View().dimmed);
  }
}

}  // namespace
}  // namespace cvap::ap
