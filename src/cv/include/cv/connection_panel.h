// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_
#define SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "base/error.h"
#include "ue/game_thread.h"

#ifdef CVAP_DEV
namespace cvap::cv {

// Only RequestStop runs off the game thread. A queued inspection can outlive the field
// that requested it. After departure it may remove an old panel, never mount one.
class ConnectionPanelWatch {
 public:
  [[nodiscard]] bool PreviewTick(bool shown, bool in_field, uint64_t tick);
  [[nodiscard]] bool Tick(bool in_field, uint64_t tick);
  enum class Work : uint8_t { kInspect, kRemove, kSkip };
  [[nodiscard]] Work Begin();
  void RequestStop() { stopping_.store(true); }
  [[nodiscard]] bool Stopping() const { return stopping_.load(); }
  void Stop();

 private:
  std::atomic<bool> stopping_ = false;
  bool pending_ = false;
  bool leaving_ = false;
  bool stopped_ = false;
  bool in_field_ = false;
  uint64_t next_ = 0;
};

enum class PanelTint : uint8_t { kNeutral, kGreen, kYellow, kRed };

// "current" rechecks the full identity once before publishing a new widget, after
// the game calls that built it. Only "held" runs on subsequent inspections. It
// checks the character lifecycle without touching the carrier or server.
struct PanelCaption {
  std::u16string text;
  PanelTint tint = PanelTint::kNeutral;
  std::function<bool(ue::GameThread)> current;
  std::function<bool(ue::GameThread)> held;
};
using ReadPanelText = PanelCaption (*)(ue::GameThread);

[[nodiscard]] bool PreviewFits(float width, float height, float scale, float text_width,
                               float text_height);
// Installed before starting the game thread. Only the dev command can mount a preview.
void SetPreviewReader(ReadPanelText read);
[[nodiscard]] Result<void> PreviewConnectionPanel(ue::GameThread game_thread);
// After the flow tick, queue at most one inspection while shown. The menu owns input and Back.
void OnConnectionPanelTick(ue::GameThread game_thread);
// From shutdown before the game thread stops. Removes only the panel we mounted.
void RemoveConnectionPanel();

}  // namespace cvap::cv
#endif

#endif  // SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_
