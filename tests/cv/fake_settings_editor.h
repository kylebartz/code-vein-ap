// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// cv::EditorNatives faked for tests of the Settings editor and of the dialog that forwards the
// menu policy's effects to it. Box handles are made-up addresses, never dereferenced.
#ifndef TESTS_CV_FAKE_SETTINGS_EDITOR_H_
#define TESTS_CV_FAKE_SETTINGS_EDITOR_H_

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "base/error.h"
#include "cv/settings_editor.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::test {

// The widget state the natives would leave in the game, per box.
struct FakeBox {
  bool masked = false;
  bool read_only = false;
  bool placed = false;
  std::u16string text;
};

class FakeNatives final : public cv::EditorNatives {
 public:
  Result<cv::EditorBox> Create(ue::GameThread /*thread*/, ue::Object /*tree*/,
                               bool masked) override {
    if (fail_create == boxes.size()) return Fail("could not create a Settings editor box");
    const cv::EditorBox box{.widget = ue::Object(0x1000 + (boxes.size() * 0x100)),
                            .index = static_cast<int>(boxes.size())};
    boxes[box.index] = {
        .masked = masked && !drop_mask, .read_only = true, .placed = false, .text = {}};
    if (masked && !boxes[box.index].masked) return Fail("Settings password unmasked");
    return box;
  }

  Result<void> SetReadOnly(ue::GameThread /*thread*/, cv::EditorBox box, bool masked,
                           bool read_only) override {
    if (stale.contains(box.index)) return Fail("stale Settings editor box");
    auto& state = boxes.at(box.index);
    if (masked && !state.masked) return Fail("Settings password unmasked");
    state.read_only = read_only;
    return {};
  }

  Result<void> Detach(ue::GameThread /*thread*/, cv::EditorBox box) override {
    ++detaches;
    if (busy.contains(box.index)) return Fail("Settings editor box busy");
    boxes.at(box.index).placed = false;
    return {};
  }

  [[nodiscard]] bool CanRead() const override { return readable; }

  // Follows the contract: never writes past `into`, fails for a longer text.
  Result<std::size_t> Read(ue::GameThread /*thread*/, cv::EditorBox box,
                           std::span<char16_t> into) override {
    ++reads;
    const auto& text = boxes.at(box.index).text;
    if (text.size() > into.size()) return Fail("Settings draft too long");
    std::ranges::copy(text, into.begin());
    return text.size() + overcount;
  }

  // What the dialog's mount does with both boxes. Fails unless both are still read-only.
  [[nodiscard]] bool Mount(const cv::SettingsEditor& editor) {
    bool read_only = true;
    for (const auto box : {editor.ServerBox(), editor.PasswordBox()}) {
      read_only = read_only && boxes.at(box.index).read_only;
      boxes.at(box.index).placed = true;
    }
    return read_only;
  }
  // What the player types; the fake ignores read-only, so a test checks it first.
  void Type(cv::EditorBox box, std::u16string_view text) { boxes.at(box.index).text = text; }

  [[nodiscard]] bool Placed(cv::EditorBox box) const { return boxes.at(box.index).placed; }

  std::map<int, FakeBox> boxes;
  std::optional<std::size_t> fail_create;
  bool drop_mask = false;
  // The game's natives can't read yet (cv::GameEditorNatives), so neither can the default fake.
  bool readable = false;
  // Breaks the Read contract by claiming more characters than it wrote.
  std::size_t overcount = 0;
  std::map<int, bool> stale;
  std::map<int, bool> busy;
  int detaches = 0;
  int reads = 0;
};

}  // namespace cvap::test

#endif  // TESTS_CV_FAKE_SETTINGS_EDITOR_H_
