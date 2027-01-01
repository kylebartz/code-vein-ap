// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_SETTINGS_EDITOR_H_
#define SRC_CV_INCLUDE_CV_SETTINGS_EDITOR_H_

#ifdef CVAP_DEV
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "base/error.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// One private widget and its object-array slot, checked before every use.
struct EditorBox {
  ue::Object widget;
  int index = -1;
  bool operator==(const EditorBox&) const = default;
};

// The longest draft. A reader writes only into a fixed buffer of this many characters.
inline constexpr std::size_t kDraftLimit = 256;

// The server and password handed over once. Neither copyable nor movable, and never formatted.
// Wipe and the destructor overwrite both fixed buffers through volatile stores, which the
// compiler keeps. They reach only these buffers: copies inside the engine (the boxes'
// own text, freed Slate strings) are out of reach, and so is any copy a caller converts the
// drafts into (the request's UTF-8 MenuEdits).
class SettingsDrafts {
 public:
  SettingsDrafts() = default;
  SettingsDrafts(const SettingsDrafts&) = delete;
  SettingsDrafts& operator=(const SettingsDrafts&) = delete;
  SettingsDrafts(SettingsDrafts&&) = delete;
  SettingsDrafts& operator=(SettingsDrafts&&) = delete;
  ~SettingsDrafts() { Wipe(); }

  [[nodiscard]] std::u16string_view Server() const { return {server_.data(), server_length_}; }
  [[nodiscard]] std::u16string_view Password() const {
    return {password_.data(), password_length_};
  }
  void Wipe();

 private:
  friend class SettingsEditor;
  std::array<char16_t, kDraftLimit> server_{};
  std::array<char16_t, kDraftLimit> password_{};
  std::size_t server_length_ = 0;
  std::size_t password_length_ = 0;
};

// The game calls behind the editor. Errors are fixed strings that never contain draft text.
class EditorNatives {
 public:
  EditorNatives() = default;
  EditorNatives(const EditorNatives&) = delete;
  EditorNatives& operator=(const EditorNatives&) = delete;
  EditorNatives(EditorNatives&&) = delete;
  EditorNatives& operator=(EditorNatives&&) = delete;
  virtual ~EditorNatives() = default;

  // A fresh private AppEditableTextBox inside `tree`, read-only, in no panel yet. With `masked`
  // its IsPassword is set and read back first, so the Slate widget is built masked.
  [[nodiscard]] virtual Result<EditorBox> Create(ue::GameThread thread, ue::Object tree,
                                                 bool masked) = 0;
  // Fails unless the box is still ours and, for a password, still masked.
  [[nodiscard]] virtual Result<void> SetReadOnly(ue::GameThread thread, EditorBox box, bool masked,
                                                 bool read_only) = 0;
  // Takes the box out of its panel, its draft with it. Success also when the slot no longer
  // holds the box. Fails while the box is busy or still has a slot afterwards.
  [[nodiscard]] virtual Result<void> Detach(ue::GameThread thread, EditorBox box) = 0;
  // Whether Read is supported. Without it neither box is made editable or read.
  [[nodiscard]] virtual bool CanRead() const = 0;
  // Writes at most into.size() characters of the box's text into `into` and returns how many it
  // wrote. Fails, writing nothing it keeps, for a longer text.
  [[nodiscard]] virtual Result<std::size_t> Read(ue::GameThread thread, EditorBox box,
                                                 std::span<char16_t> into) = 0;
};

// Whether the game's natives read drafts. kOff is the mod's: CanRead is false, so Create spawns
// nothing, no dialog mounts draft fields and no real credentials are read. kDummyTextTests opts a
// second instance into the checked reader (ue/text_read.h) for the fake-engine tests and the
// development command settings-dummy-read. Both use fixed dummy text.
enum class DraftReads : uint8_t { kOff, kDummyTextTests };

// The game's natives. With kDummyTextTests, CanRead needs the draft finder installed and the
// editor's declarations resolved; Read then copies the box's text through ue::WithText and
// ue::CopyText (research/connection-ui.md, "Text entry and ownership").
[[nodiscard]] EditorNatives& GameEditorNatives(DraftReads reads = DraftReads::kOff);

// What the one-shot dummy read (development command `settings-dummy-read`) can report. Each has one
// fixed line (DummyReadText); no error text, draft text or length is ever reported.
enum class DummyRead : uint8_t { kMatched, kMismatched, kUnavailable, kFailed, kCleanupFailed };
[[nodiscard]] std::string_view DummyReadText(DummyRead result);

// Makes the trial's box in `outer`. The mod's: GameEditorNatives(DraftReads::kDummyTextTests)'s
// Create with the mask, a fresh AppEditableTextBox, masked and read-only, in no panel.
using DummyBoxMaker = Result<EditorBox> (*)(ue::GameThread thread, ue::Object outer);
[[nodiscard]] Result<EditorBox> MakeDummyBox(ue::GameThread thread, ue::Object outer);

// Sets a fixed dummy text, never a draft or anything the player typed, on one fresh box and reads
// it back through the checked reader (research/connection-ui.md, "Dummy draft read"). Makes
// nothing unless the opted-in natives can read, the trial's and the names' declarations resolved
// and `outer` is live. Before each write and read the box must still be ours, of `outer`, in no
// panel, masked and read-only. Each source text is owned and released once; the read buffer is
// wiped on every exit. After any write the box is blanked and must read back empty; a box in a
// panel is detached. kCleanupFailed replaces every other result when that cleanup didn't finish.
// The box is never mounted and is left to garbage collection.
[[nodiscard]] DummyRead RunDummyRead(ue::GameThread thread, ue::Object outer,
                                     DummyBoxMaker make = &MakeDummyBox);

// The private server and masked password editors of one Settings dialog. Owns no policy: the
// caller follows ap::InventoryMenu (Allow from View().edit_credentials, Clear on clear_drafts,
// Back and retirement, Take on a handoff). There is no slot or seed editor. A cleared editor is
// retired; editing again needs a new editor and new boxes.
//
// Caller rule: mount the boxes only from a successful Create. While the natives can't read, Create
// fails without spawning anything, so the dialog shows no draft fields at all (and the policy
// keeps no server present). Read-only doesn't keep keyboard focus out of a mounted box
// (research/connection-ui.md, "Single field edit box"); never rely on it for focus.
class SettingsEditor {
 public:
  // Both boxes, read-only, the password masked, neither in a panel. Fails before spawning either
  // while the natives can't read. Fails as a whole: a box already spawned was never mounted and
  // is left unreferenced.
  [[nodiscard]] static Result<SettingsEditor> Create(ue::GameThread thread, EditorNatives& natives,
                                                     ue::Object tree);

  SettingsEditor(const SettingsEditor&) = delete;
  SettingsEditor& operator=(const SettingsEditor&) = delete;
  SettingsEditor(SettingsEditor&&) = default;
  SettingsEditor& operator=(SettingsEditor&&) = default;
  ~SettingsEditor() = default;

  [[nodiscard]] EditorBox ServerBox() const { return server_; }
  [[nodiscard]] EditorBox PasswordBox() const { return password_; }
  [[nodiscard]] bool Retired() const { return retired_; }
  // Whether a draft can still be handed over. Without it the boxes never become editable.
  [[nodiscard]] bool Available() const { return natives_->CanRead(); }
  // True once both boxes are out of their panels.
  [[nodiscard]] bool Cleared() const { return server_detached_ && password_detached_; }

  // Editable only while Available: otherwise both stay read-only and Allow(true) fails without
  // retiring. Any other failure clears both drafts.
  [[nodiscard]] Result<void> Allow(ue::GameThread thread, bool editable);
  // Retires the editor and detaches both boxes. Call again while Cleared is false.
  [[nodiscard]] Result<void> Clear(ue::GameThread thread);
  // Freezes both boxes and rechecks the mask before reading either, then fills `into` only if
  // both were read and then detached; otherwise wipes it and fails. Without native reading it
  // fails before reading either box. Clears both drafts either way.
  [[nodiscard]] Result<void> Take(ue::GameThread thread, SettingsDrafts& into);

 private:
  SettingsEditor(EditorNatives& natives, EditorBox server, EditorBox password)
      : natives_(&natives), server_(server), password_(password) {}
  [[nodiscard]] Result<void> Freeze(ue::GameThread thread);
  [[nodiscard]] Result<void> ReadBoth(ue::GameThread thread, SettingsDrafts& into);

  EditorNatives* natives_;
  EditorBox server_;
  EditorBox password_;
  bool retired_ = false;
  bool server_detached_ = false;
  bool password_detached_ = false;
};

}  // namespace cvap::cv
#endif  // CVAP_DEV

#endif  // SRC_CV_INCLUDE_CV_SETTINGS_EDITOR_H_
