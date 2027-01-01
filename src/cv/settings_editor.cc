// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/settings_editor.h"

#include <array>
#include <cstddef>
#include <expected>
#include <span>
#include <string_view>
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

// Steam 1.53.93354 SDK: UMG.Widget's Slot and UMG.EditableTextBox's SetText (InText at 0, frame
// 0x18). Unmounted, SetText only assigns the Text property and GetText returns it; the thunk
// borrows its argument (research/connection-ui.md, "Dummy draft read"). Apart from the editor's
// group, so a missing one leaves the editor as it was. Slot is also the Settings control's, whose
// group the trial doesn't need.
struct TrialTypes {
  ue::Declarations group{"settings dummy trial"};
  struct Widget : ue::Bind {
    explicit Widget(ue::Declarations& g) : Bind(g, "Widget") {}
    ue::Field<ue::Object> slot{*this, "Slot"};
  } widget{group};
  struct EditableTextBox : ue::Bind {
    explicit EditableTextBox(ue::Declarations& g) : Bind(g, "EditableTextBox") {}
    ue::MemberFunction<void(ue::FText)> set_text{*this, "SetText", {"InText"}};
  } text_box{group};
};

TrialTypes& Trial() {
  static auto& types = *new TrialTypes;
  return types;
}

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

// The trial's fixed text: no draft, nothing the player typed, nothing shaped like a credential.
constexpr std::u16string_view kDummyText = u"cvap-dummy-0417";

// A read buffer, wiped on every exit.
class DummyBuffer {
 public:
  DummyBuffer() = default;
  DummyBuffer(const DummyBuffer&) = delete;
  DummyBuffer& operator=(const DummyBuffer&) = delete;
  DummyBuffer(DummyBuffer&&) = delete;
  DummyBuffer& operator=(DummyBuffer&&) = delete;
  ~DummyBuffer() { ue::WipeText(units_); }

  [[nodiscard]] std::span<char16_t> Units() { return units_; }

 private:
  std::array<char16_t, kDraftLimit> units_{};
};

// One dummy read on one box made for it.
class DummyTrial {
 public:
  DummyTrial(ue::GameThread thread, EditorNatives& natives, EditorBox box, ue::Object outer)
      : thread_(thread), natives_(natives), box_(box), outer_(outer) {}

  // Writes the dummy text and reads it back.
  [[nodiscard]] DummyRead Run() {
    if (const auto set = Set(kDummyText); !set) return DummyRead::kFailed;
    const auto read = Read();
    if (!read) return DummyRead::kFailed;
    return *read == kDummyText ? DummyRead::kMatched : DummyRead::kMismatched;
  }

  // After a write, blanks the box and checks it reads empty; detaches a box in a panel. False
  // unless all of that was done.
  [[nodiscard]] bool Dispose() {
    bool clean = true;
    if (written_) {
      const auto blanked = Set(u"");
      const auto read = blanked ? Read() : Result<std::u16string_view>(Fail("not blanked"));
      clean = read && read->empty();
    }
    if (Ours(thread_, box_) && Trial().widget.slot.Read(box_.widget)) {
      clean = natives_.Detach(thread_, box_).has_value() && clean;
    }
    return clean;
  }

 private:
  // Ours, of the outer, in no panel, masked and read-only.
  [[nodiscard]] bool Dedicated() const {
    const auto& type = Types().text_box;
    return Ours(thread_, box_) && ue::Outer(box_.widget) == outer_ &&
           !Trial().widget.slot.Read(box_.widget) && type.is_password.Read(box_.widget) &&
           type.is_read_only.Read(box_.widget);
  }

  [[nodiscard]] Result<void> Set(std::u16string_view text) {
    if (!Dedicated()) return Fail("not the trial's box");
    return ue::WithStringText(thread_, TextConversion(), text,
                              [&](const ue::FText& owned) -> Result<void> {
                                if (!Dedicated()) return Fail("not the trial's box");
                                written_ = true;
                                Trial().text_box.set_text.Call(thread_, box_.widget, owned);
                                return {};
                              });
  }

  // The box's text, in the wiped buffer.
  [[nodiscard]] Result<std::u16string_view> Read() {
    if (!Dedicated()) return Fail("not the trial's box");
    const auto read = natives_.Read(thread_, box_, buffer_.Units());
    if (!read) return std::unexpected(read.error());
    return std::u16string_view(buffer_.Units().data(), *read);
  }

  ue::GameThread thread_;
  EditorNatives& natives_;
  EditorBox box_;
  ue::Object outer_;
  DummyBuffer buffer_;
  bool written_ = false;
};

}  // namespace

ue::Declarations& SettingsEditorDeclarations() { return Types().group; }

ue::Declarations& SettingsDummyTrialDeclarations() { return Trial().group; }

std::string_view DummyReadText(DummyRead result) {
  switch (result) {
    case DummyRead::kMatched:
      return "settings dummy read: matched";
    case DummyRead::kMismatched:
      return "settings dummy read: mismatched";
    case DummyRead::kUnavailable:
      return "settings dummy read: unavailable, nothing made";
    case DummyRead::kFailed:
      return "settings dummy read: failed";
    case DummyRead::kCleanupFailed:
      return "settings dummy read: failed, cleanup incomplete";
  }
  return "settings dummy read: failed";
}

Result<EditorBox> MakeDummyBox(ue::GameThread thread, ue::Object outer) {
  return GameEditorNatives(DraftReads::kDummyTextTests).Create(thread, outer, true);
}

DummyRead RunDummyRead(ue::GameThread thread, ue::Object outer, DummyBoxMaker make) {
  thread.Check();
  auto& natives = GameEditorNatives(DraftReads::kDummyTextTests);
  if (!natives.CanRead() || !Trial().group.Ready() || !NameDeclarations().Ready() || !outer ||
      ue::LiveObject(thread, outer.Address()) != outer || ue::IsTemplate(outer)) {
    return DummyRead::kUnavailable;
  }
  const auto box = make(thread, outer);
  if (!box) return DummyRead::kFailed;

  DummyTrial trial(thread, natives, *box, outer);
  const DummyRead result = trial.Run();
  return trial.Dispose() ? result : DummyRead::kCleanupFailed;
}

EditorNatives& GameEditorNatives(DraftReads reads) {
  static auto& off = *new GameNatives(DraftReads::kOff);
  static auto& dummy_text_tests = *new GameNatives(DraftReads::kDummyTextTests);
  return reads == DraftReads::kDummyTextTests ? dummy_text_tests : off;
}

void SettingsDrafts::Wipe() {
  ue::WipeText(server_);
  ue::WipeText(password_);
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
