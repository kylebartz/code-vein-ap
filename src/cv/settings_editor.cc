// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/settings_editor.h"

#include <cstddef>
#include <expected>
#include <span>
#include <tuple>
#include <utility>

#include "base/error.h"
#include "cv/connection_panel.h"
#include "cv/inventory_cursor.h"
#include "cv/modules.h"
#include "cv/ui.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/text_read.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {

// Steam 1.53.93354 SDK: UMG.EditableTextBox's IsReadOnly, IsPassword, SetIsReadOnly and GetText,
// Engine.KismetTextLibrary's Conv_TextToString, and Extensions.AppEditableTextBox. Setting
// IsPassword and SetIsReadOnly(true) before mounting masked and blanked a dummy key on Steam
// (research/connection-ui.md, "Single field edit box").
struct EditorTypes {
  ue::Declarations group{"settings editor"};
  ue::Bind box{group, "AppEditableTextBox"};
  struct EditableTextBox : ue::Bind {
    explicit EditableTextBox(ue::Declarations& g) : Bind(g, "EditableTextBox") {}
    ue::Field<bool> is_password{*this, "IsPassword"};
    ue::Field<bool> is_read_only{*this, "IsReadOnly"};
    ue::MemberFunction<void(bool)> set_read_only{*this, "SetIsReadOnly", {"bReadOnly"}};
    ue::MemberFunction<ue::FText()> get_text{*this, "GetText", {}};
  } text_box{group};
  struct KismetTextLibrary : ue::Bind {
    explicit KismetTextLibrary(ue::Declarations& g) : Bind(g, "KismetTextLibrary") {}
    ue::StaticFunction<ue::FString(ue::FText)> to_string{*this, "Conv_TextToString", {"InText"}};
  } library{group};
};

EditorTypes& Types() {
  static auto& types = *new EditorTypes;
  return types;
}

[[nodiscard]] Result<void> Ready() {
  for (const auto* group : {&Types().group, &Ui().group, &Ui().settings_group}) {
    if (const auto ready = group->Ready(); !ready) return ready;
  }
  return {};
}

// Our box: still in its slot, of the spawned class and no template.
[[nodiscard]] bool Ours(ue::GameThread thread, EditorBox box) {
  const auto live = ue::StillAt(thread, box.index, box.widget);
  return live && ue::ClassOf(live) == Types().box.Type() && !ue::IsTemplate(live);
}

class GameNatives final : public EditorNatives {
 public:
  explicit GameNatives(DraftReads reads) : reads_(reads) {}

  Result<EditorBox> Create(ue::GameThread thread, ue::Object tree, bool masked) override {
    if (const auto ready = Ready(); !ready) return std::unexpected(ready.error());
    const auto& types = Types();
    const auto widget =
        Ui().statics.spawn_object.Call(thread, ue::Class(types.box.Type().Address()), tree);
    if (!widget || !ue::LiveObject(thread, widget.Address()) ||
        ue::ClassOf(widget) != types.box.Type() || ue::IsTemplate(widget) ||
        ue::Outer(widget) != tree) {
      return Fail("could not create a Settings editor box");
    }
    const EditorBox box{.widget = widget, .index = ue::ObjectIndex(widget)};
    if (masked) {
      const auto set = SetBoolPropertyByName(thread, widget,
                                             ue::NameOf(types.text_box.is_password.Found()), true);
      if (!set) return std::unexpected(set.error());
    }
    if (const auto read_only = SetReadOnly(thread, box, masked, true); !read_only) {
      return std::unexpected(read_only.error());
    }
    return box;
  }

  Result<void> SetReadOnly(ue::GameThread thread, EditorBox box, bool masked,
                           bool read_only) override {
    const auto& type = Types().text_box;
    if (!Ours(thread, box)) return Fail("stale Settings editor box");
    if (masked && !type.is_password.Read(box.widget)) return Fail("Settings password unmasked");
    type.set_read_only.Call(thread, box.widget, read_only);
    if (type.is_read_only.Read(box.widget) != read_only) {
      return Fail("Settings editor read-only state mismatch");
    }
    return {};
  }

  Result<void> Detach(ue::GameThread thread, EditorBox box) override {
    if (const auto ready = Ready(); !ready) return ready;
    switch (ProbeRecorded(thread, box.index, box.widget)) {
      case RecordedSlot::kGone:
        return {};
      case RecordedSlot::kBusy:
        return Fail("Settings editor box busy");
      case RecordedSlot::kLive:
        break;
    }
    if (!Ours(thread, box)) return {};
    Ui().widget.remove_from_parent.Call(thread, box.widget);
    if (Ui().settings_widget.slot.Read(box.widget)) return Fail("Settings editor box still placed");
    return {};
  }

  [[nodiscard]] bool CanRead() const override {
    return reads_ == DraftReads::kDummyTextTests && ue::HasTextReadFinder() &&
           Types().group.Ready().has_value();
  }

  Result<std::size_t> Read(ue::GameThread thread, EditorBox box,
                           std::span<char16_t> into) override {
    if (!CanRead()) return Fail("reading a Settings draft is unsupported");
    if (!Ours(thread, box)) return Fail("stale Settings editor box");
    const auto& types = Types();
    const ue::TextToString convert(types.library.to_string);
    Result<std::size_t> read = Fail("Settings draft unread");
    const auto with = ue::WithText(thread, ue::TextGetter(types.text_box.get_text), box.widget,
                                   [&](const ue::FText& text) -> Result<void> {
                                     read = ue::CopyText(thread, convert, text, into);
                                     if (!read) return std::unexpected(read.error());
                                     return {};
                                   });
    if (!with) return std::unexpected(with.error());
    return read;
  }

 private:
  DraftReads reads_;
};

}  // namespace

ue::Declarations& SettingsEditorDeclarations() { return Types().group; }

EditorNatives& GameEditorNatives(DraftReads reads) {
  static auto& off = *new GameNatives(DraftReads::kOff);
  static auto& dummy_text_tests = *new GameNatives(DraftReads::kDummyTextTests);
  return reads == DraftReads::kDummyTextTests ? dummy_text_tests : off;
}

void SettingsDrafts::Wipe() {
  // Volatile stores: the destructor's wipe is a dead store the compiler could otherwise drop.
  for (auto* text : {&server_, &password_}) {
    for (volatile char16_t& c : std::span<volatile char16_t>(text->data(), text->size())) {
      c = u'\0';
    }
  }
  server_length_ = 0;
  password_length_ = 0;
}

Result<SettingsEditor> SettingsEditor::Create(ue::GameThread thread, EditorNatives& natives,
                                              ue::Object tree) {
  thread.Check();
  if (!natives.CanRead()) return Fail("Settings editing unavailable");
  const auto server = natives.Create(thread, tree, false);
  if (!server) return std::unexpected(server.error());
  const auto password = natives.Create(thread, tree, true);
  if (!password) return std::unexpected(password.error());
  return SettingsEditor(natives, *server, *password);
}

Result<void> SettingsEditor::Allow(ue::GameThread thread, bool editable) {
  thread.Check();
  if (retired_) return Fail("Settings editor retired");
  const bool open = editable && Available();
  auto allowed = natives_->SetReadOnly(thread, server_, false, !open);
  if (allowed) allowed = natives_->SetReadOnly(thread, password_, true, !open);
  if (!allowed) {
    // The first failure is reported; Cleared() tells the caller whether to retry the clear.
    [[maybe_unused]] const auto cleared = Clear(thread);
    return allowed;
  }
  if (editable && !open) return Fail("Settings editing unavailable");
  return {};
}

Result<void> SettingsEditor::Freeze(ue::GameThread thread) {
  if (auto frozen = natives_->SetReadOnly(thread, server_, false, true); !frozen) return frozen;
  return natives_->SetReadOnly(thread, password_, true, true);
}

Result<void> SettingsEditor::Clear(ue::GameThread thread) {
  thread.Check();
  retired_ = true;
  Result<void> result;
  for (const auto& [box, detached] :
       {std::pair{server_, &server_detached_}, std::pair{password_, &password_detached_}}) {
    if (*detached) continue;
    const auto detach = natives_->Detach(thread, box);
    *detached = detach.has_value();
    if (!detach && result) result = detach;
  }
  return result;
}

Result<void> SettingsEditor::ReadBoth(ue::GameThread thread, SettingsDrafts& into) {
  if (!Available()) return Fail("reading a Settings draft is unsupported");
  // No typing between the reads, and no read of a password that lost its mask.
  if (const auto frozen = Freeze(thread); !frozen) return frozen;
  for (const auto& [box, text, length] :
       {std::tuple{server_, std::span(into.server_), &into.server_length_},
        std::tuple{password_, std::span(into.password_), &into.password_length_}}) {
    const auto read = natives_->Read(thread, box, text);
    if (!read) return std::unexpected(read.error());
    if (*read > text.size()) return Fail("Settings draft too long");
    *length = *read;
  }
  return {};
}

Result<void> SettingsEditor::Take(ue::GameThread thread, SettingsDrafts& into) {
  thread.Check();
  into.Wipe();
  if (retired_) return Fail("Settings editor retired");
  // Neither box is read once the support check fails, and both are cleared either way.
  auto taken = ReadBoth(thread, into);
  const auto cleared = Clear(thread);
  if (taken && !cleared) taken = cleared;
  if (!taken) into.Wipe();
  return taken;
}

}  // namespace cvap::cv
