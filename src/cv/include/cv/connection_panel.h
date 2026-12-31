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
#include "ue/ue.h"

#ifdef CVAP_DEV
namespace cvap::cv {

struct StatsOwner {
  ue::Object tree;
  ue::Object selected;
  bool operator==(const StatsOwner&) const = default;
};

// Only RequestStop runs off the game thread. A queued inspection can outlive the field
// that requested it. After departure it may remove an old panel, never mount one.
class ConnectionPanelWatch {
 public:
  void SetAutomatic(bool enabled);
  [[nodiscard]] bool Automatic() const { return automatic_; }
  // Hidden inspections only. One attempt per settled selection, then wait for
  // two absent samples before considering a new selection.
  [[nodiscard]] bool ShouldMount(StatsOwner owner, uint64_t tick);
  [[nodiscard]] bool PreviewTick(bool shown, bool in_field, uint64_t tick);
  [[nodiscard]] bool Tick(bool in_field, uint64_t tick);
  enum class Work : uint8_t { kInspect, kRemove, kSkip };
  [[nodiscard]] Work Begin();
  void RequestStop() { stopping_.store(true); }
  [[nodiscard]] bool Stopping() const { return stopping_.load(); }
  void Stop();

 private:
  std::atomic<bool> stopping_ = false;
  StatsOwner candidate_;
  bool automatic_ = false;
  bool suppressed_ = false;
  bool absent_ = false;
  bool cancelled_ = false;
  bool pending_ = false;
  bool leaving_ = false;
  bool stopped_ = false;
  bool in_field_ = false;
  uint64_t next_ = 0;
};

// Dev-only visual experiment. A toggle must follow an observed primary hold
// with native mouse capture. Sampled state never authorizes a client request.
struct SettingsSample {
  bool pressed = false;
  bool captured = false;
  bool hovered = false;
  bool checked = false;
  bool focused = false;
  bool dimmer_hovered = false;
};

class SettingsWatch {
 public:
  enum class Change : uint8_t { kNone, kToggleHover, kDimmerHover, kShow, kHide, kRetire };
  [[nodiscard]] Change Observe(SettingsSample sample);

 private:
  bool held_ = false;
  bool visible_ = false;
  bool toggle_seen_ = false;
  bool dimmer_seen_ = false;
};

// Mount only on explicit request in settled Stats. Disable removes this probe alone.
[[nodiscard]] Result<void> PreviewSettings(ue::GameThread game_thread, bool enabled);
[[nodiscard]] bool SettingsFit(float card_width, float card_height, float control_width,
                               float control_height, float dialog_width, float dialog_height);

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
// Installed before starting the game thread. Previews require explicit opt-in.
void SetPreviewReader(ReadPanelText read);
[[nodiscard]] Result<void> PreviewConnectionPanel(ue::GameThread game_thread);
// Enable only in a quiet Offline field with no explicit preview. Field departure or reload
// clears the opt-in. Disabling removes only an automatic card and leaves the menu open.
[[nodiscard]] Result<void> SetAutomaticStats(ue::GameThread game_thread, bool enabled);
// Queue at most one inspection while armed or shown. The menu owns input and Back.
void OnConnectionPanelTick(ue::GameThread game_thread);
// From shutdown before the game thread stops. Removes only the panel we mounted.
void RemoveConnectionPanel();

}  // namespace cvap::cv
#endif

#endif  // SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_
