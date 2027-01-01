// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Built into test_ap: the editor is driven by the real ap::InventoryMenu, which cv/ itself never
// includes.
#include "cv/settings_editor.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "doctest/doctest.h"

#include "ap/connection_menu.h"
#include "ap/inventory_menu.h"
#include "base/error.h"
#include "cv/fake_game_thread.h"
#include "cv/fake_settings_editor.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {

using ap::MenuTarget::kReconnect;
using ap::MenuTarget::kSettings;
using test::FakeNatives;

constexpr std::u16string_view kDummyServer = u"wss://dummy.invalid:38281";
constexpr std::u16string_view kDummyPassword = u"dummy-secret";
constexpr std::string_view kSecret = "dummy-secret";

ap::BoundCharacter Character() {
  return {.seed = "85606265051996587371", .slot_name = "Vein", .slot = 1, .save_id = "0123"};
}

void CheckNoSecret(const Result<void>& result) {
  REQUIRE_FALSE(result);
  CHECK_EQ(result.error().message.find(kSecret), std::string::npos);
}

// One open Settings dialog: the real policy, its editor and the natives behind it.
struct Dialog {
  Dialog() : menu(1, Character()) {
    natives.readable = true;
    static_cast<void>(menu.Refresh(1, Character(), "Connected", ap::Retry::kUnknown));
    CHECK(menu.Press(kSettings, {41, 42}));
    static_cast<void>(menu.Release(kSettings));
    test::OnGameThread([&](ue::GameThread thread) {
      auto created = SettingsEditor::Create(thread, natives, ue::Object(0x500));
      REQUIRE(created);
      editor.emplace(std::move(*created));
      REQUIRE(natives.Mount(*editor));
      natives.Type(editor->ServerBox(), kDummyServer);
      natives.Type(editor->PasswordBox(), kDummyPassword);
      REQUIRE(editor->Allow(thread, menu.View().edit_credentials && editor->Available()));
    });
    menu.SetServerPresent(true);
  }

  // Applies the policy's effect as the dialog adapter must: clear on clear_drafts.
  void Apply(const ap::MenuEffect& effect) {
    if (!effect.clear_drafts) return;
    test::OnGameThread([&](ue::GameThread thread) { static_cast<void>(editor->Clear(thread)); });
  }

  ap::MenuEffect Click(ap::MenuTarget target) {
    CHECK(menu.Press(target, {41, 42}));
    return menu.Release(target);
  }

  [[nodiscard]] bool Editable() const {
    return !natives.boxes.at(editor->ServerBox().index).read_only &&
           !natives.boxes.at(editor->PasswordBox().index).read_only;
  }

  void CheckIdentityUnchanged() const {
    CHECK_EQ(menu.View().seed, Character().seed);
    CHECK_EQ(menu.View().slot, Character().slot_name);
    CHECK_FALSE(menu.View().edit_slot);
  }

  ap::InventoryMenu menu;
  FakeNatives natives;
  std::optional<SettingsEditor> editor;
};

TEST_CASE("settings editor masks the password before any mount and starts read-only") {
  FakeNatives natives;
  natives.readable = true;
  test::OnGameThread([&](ue::GameThread thread) {
    const auto editor = SettingsEditor::Create(thread, natives, ue::Object(0x500));
    REQUIRE(editor);
    const auto& password = natives.boxes.at(editor->PasswordBox().index);
    CHECK(password.masked);
    CHECK(password.read_only);
    CHECK_FALSE(password.placed);
    CHECK_FALSE(natives.boxes.at(editor->ServerBox().index).masked);
  });
}

TEST_CASE("settings editor fails as a whole on partial creation or lost masking") {
  test::OnGameThread([](ue::GameThread thread) {
    FakeNatives second;
    second.readable = true;
    second.fail_create = 1;
    CHECK_FALSE(SettingsEditor::Create(thread, second, ue::Object(0x500)));
    CHECK_EQ(second.boxes.size(), 1);
    CHECK_FALSE(second.boxes.at(0).placed);

    FakeNatives unmasked;
    unmasked.readable = true;
    unmasked.drop_mask = true;
    CHECK_FALSE(SettingsEditor::Create(thread, unmasked, ue::Object(0x500)));
  });
}

TEST_CASE("settings editor follows the policy's edit grant and freezes while a ticket waits") {
  Dialog dialog;
  CHECK(dialog.Editable());

  const auto queued = dialog.Click(kReconnect);
  REQUIRE(queued.ticket);
  REQUIRE_FALSE(dialog.menu.View().edit_credentials);
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(dialog.editor->Allow(thread, dialog.menu.View().edit_credentials));
  });
  CHECK_FALSE(dialog.Editable());
  dialog.CheckIdentityUnchanged();
}

TEST_CASE("settings editor spawns no draft control while native reading is unavailable") {
  FakeNatives natives;
  test::OnGameThread([&](ue::GameThread thread) {
    const auto editor = SettingsEditor::Create(thread, natives, ue::Object(0x500));
    REQUIRE_FALSE(editor);
    CHECK_EQ(editor.error().message, "Settings editing unavailable");
  });
  CHECK(natives.boxes.empty());
}

TEST_CASE("settings editor keeps both boxes read-only once native reading is lost") {
  Dialog dialog;
  REQUIRE(dialog.Editable());
  dialog.natives.readable = false;
  CHECK_FALSE(dialog.editor->Available());
  REQUIRE(dialog.menu.View().edit_credentials);

  test::OnGameThread([&](ue::GameThread thread) {
    CheckNoSecret(dialog.editor->Allow(thread, dialog.menu.View().edit_credentials));
    CHECK_FALSE(dialog.Editable());
    CHECK_FALSE(dialog.editor->Retired());
    CHECK(dialog.editor->Allow(thread, false));
  });
}

TEST_CASE("settings editor handoff fails closed before reading without native support") {
  Dialog dialog;
  dialog.natives.readable = false;
  const auto queued = dialog.Click(kReconnect);
  REQUIRE(queued.ticket);
  const auto handoff = dialog.menu.Take(*queued.ticket);
  REQUIRE(handoff.clear_drafts);

  SettingsDrafts drafts;
  test::OnGameThread(
      [&](ue::GameThread thread) { CheckNoSecret(dialog.editor->Take(thread, drafts)); });
  CHECK_EQ(dialog.natives.reads, 0);
  CHECK(drafts.Password().empty());
  CHECK(dialog.editor->Cleared());
  CHECK_FALSE(dialog.natives.Placed(dialog.editor->PasswordBox()));
  CHECK_FALSE(dialog.natives.Placed(dialog.editor->ServerBox()));
  dialog.CheckIdentityUnchanged();
}

TEST_CASE("settings editor hands drafts over only after both boxes are cleared") {
  Dialog dialog;
  dialog.natives.busy[dialog.editor->PasswordBox().index] = true;

  SettingsDrafts drafts;
  test::OnGameThread([&](ue::GameThread thread) {
    CheckNoSecret(dialog.editor->Take(thread, drafts));
    CHECK(drafts.Password().empty());
    CHECK(drafts.Server().empty());
    CHECK_FALSE(dialog.editor->Cleared());

    // The retry finishes clearing, but the editor is retired: nothing is handed over late.
    dialog.natives.busy.clear();
    REQUIRE(dialog.editor->Clear(thread));
    CHECK(dialog.editor->Cleared());
    CheckNoSecret(dialog.editor->Take(thread, drafts));
  });
  CHECK(drafts.Password().empty());

  Dialog ready;
  SettingsDrafts taken;
  test::OnGameThread([&](ue::GameThread thread) { REQUIRE(ready.editor->Take(thread, taken)); });
  CHECK_EQ(taken.Server(), kDummyServer);
  CHECK_EQ(taken.Password(), kDummyPassword);
  CHECK(ready.editor->Cleared());
  taken.Wipe();
  CHECK(taken.Password().empty());
}

TEST_CASE("settings editor rechecks the mask before reading a handoff") {
  Dialog dialog;
  REQUIRE(dialog.Editable());
  dialog.natives.boxes.at(dialog.editor->PasswordBox().index).masked = false;

  SettingsDrafts drafts;
  test::OnGameThread(
      [&](ue::GameThread thread) { CheckNoSecret(dialog.editor->Take(thread, drafts)); });
  CHECK_EQ(dialog.natives.reads, 0);
  CHECK(drafts.Password().empty());
  CHECK(dialog.editor->Cleared());
}

TEST_CASE("settings editor refuses a draft longer than its buffer") {
  Dialog dialog;
  dialog.natives.Type(dialog.editor->PasswordBox(), std::u16string(kDraftLimit + 1, u'x'));

  SettingsDrafts drafts;
  test::OnGameThread(
      [&](ue::GameThread thread) { CheckNoSecret(dialog.editor->Take(thread, drafts)); });
  CHECK(drafts.Server().empty());
  CHECK(drafts.Password().empty());
  CHECK(dialog.editor->Cleared());
}

TEST_CASE("settings editor refuses a reader that claims more than it wrote") {
  Dialog dialog;
  dialog.natives.overcount = kDraftLimit;

  SettingsDrafts drafts;
  test::OnGameThread(
      [&](ue::GameThread thread) { CheckNoSecret(dialog.editor->Take(thread, drafts)); });
  CHECK(drafts.Server().empty());
  CHECK(drafts.Password().empty());
  CHECK(dialog.editor->Cleared());
}

TEST_CASE("settings drafts overwrite their buffers on destruction") {
  Dialog dialog;
  alignas(SettingsDrafts) std::array<std::byte, sizeof(SettingsDrafts)> storage{};
  auto* drafts = new (storage.data()) SettingsDrafts;
  test::OnGameThread([&](ue::GameThread thread) { REQUIRE(dialog.editor->Take(thread, *drafts)); });
  REQUIRE_EQ(drafts->Password(), kDummyPassword);
  drafts->~SettingsDrafts();

  // The storage outlives the object, so its bytes may still be read.
  CHECK(std::ranges::all_of(storage, [](std::byte b) { return b == std::byte{0}; }));
}

TEST_CASE("settings editor clears drafts on Back and on retirement") {
  Dialog back;
  back.Apply(back.menu.Back());
  CHECK(back.editor->Retired());
  CHECK(back.editor->Cleared());
  CHECK_FALSE(back.natives.Placed(back.editor->PasswordBox()));
  test::OnGameThread([&](ue::GameThread thread) { CHECK_FALSE(back.editor->Allow(thread, true)); });

  Dialog replaced;
  replaced.Apply(replaced.menu.Refresh(2, Character(), "Connected", ap::Retry::kUnknown));
  CHECK(replaced.editor->Cleared());
  CHECK_FALSE(replaced.natives.Placed(replaced.editor->ServerBox()));
  CHECK_FALSE(replaced.menu.View().edit_credentials);
  CHECK_FALSE(replaced.menu.View().edit_slot);
}

TEST_CASE("settings editor clears both drafts when a box goes stale") {
  Dialog dialog;
  dialog.natives.stale[dialog.editor->ServerBox().index] = true;
  test::OnGameThread(
      [&](ue::GameThread thread) { CheckNoSecret(dialog.editor->Allow(thread, true)); });
  CHECK(dialog.editor->Retired());
  CHECK_FALSE(dialog.natives.Placed(dialog.editor->PasswordBox()));
}

TEST_CASE("settings editor keeps a failed cleanup retryable") {
  Dialog dialog;
  dialog.natives.stale[dialog.editor->ServerBox().index] = true;
  dialog.natives.busy[dialog.editor->PasswordBox().index] = true;
  test::OnGameThread([&](ue::GameThread thread) {
    CheckNoSecret(dialog.editor->Allow(thread, true));
    CHECK(dialog.editor->Retired());
    CHECK_FALSE(dialog.editor->Cleared());
    CHECK(dialog.natives.Placed(dialog.editor->PasswordBox()));

    dialog.natives.busy.clear();
    REQUIRE(dialog.editor->Clear(thread));
  });
  CHECK(dialog.editor->Cleared());
  CHECK_FALSE(dialog.natives.Placed(dialog.editor->PasswordBox()));
}

TEST_CASE("the game's natives cannot read a draft and fail without resolved declarations") {
  auto& natives = GameEditorNatives();
  CHECK_FALSE(natives.CanRead());
  test::OnGameThread([&](ue::GameThread thread) {
    CHECK_FALSE(SettingsEditor::Create(thread, natives, ue::Object(0x500)));
    std::array<char16_t, 4> into{};
    CHECK_FALSE(natives.Read(thread, {.widget = ue::Object(0x1000), .index = 0}, into));
    CHECK_FALSE(natives.Detach(thread, {.widget = ue::Object(0x1000), .index = 0}));
  });
}

}  // namespace
}  // namespace cvap::cv
