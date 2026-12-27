// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The title screen's label: "Archipelago <version> · Mod loaded" in native text, mounted on the
// title background menu's canvas in the free lower-left space above its version bar
// (research/connection-ui.md, "Title screen label"). It is passive: it takes no input and claims
// no connection. The menu owns it, so it leaves with the title and is mounted again on each
// return; the mod removes it before it unloads.
#ifndef SRC_CV_INCLUDE_CV_TITLE_H_
#define SRC_CV_INCLUDE_CV_TITLE_H_

#include <cstdint>
#include <string>

namespace cvap::cv {

// When to try to mount the label (pure: the unit tests drive it). Once a tick it is told whether
// the game is settled at the title; it asks for one attempt per visit to the title, and again
// kRetryTicks after an attempt that found the menu not open yet.
class TitleLabelWatch {
 public:
  static constexpr uint64_t kRetryTicks = 30;  // half a second at the title's 60 ticks a second

  // Whether to queue an attempt now. Leaving the title starts a new visit.
  [[nodiscard]] bool Tick(bool at_title, uint64_t tick);
  // Whether the queued attempt may run: not once the mod has stopped, which can come after the
  // attempt was queued.
  [[nodiscard]] bool Begin() const;
  // What the attempt found: it is over for this visit (the label is up, or it failed for good),
  // or the menu isn't open yet.
  void Attempted();
  void NotReady(uint64_t tick);
  // No attempt after this: the mod is unloading.
  void Stop();

 private:
  bool done_ = false;     // mounted, or given up, this visit
  bool pending_ = false;  // an attempt is queued
  bool stopped_ = false;
  uint64_t next_ = 0;  // the first tick a new attempt may be queued
};

// Sets the label's text, from OnInit before the game thread starts.
void SetTitleLabel(std::u16string text);

// Removes the label from the title, if it is up, and stops mounting it: from OnShutdown, before
// the game thread stops. Waits for the game thread; without one there is nothing to remove.
void RemoveTitleLabel();

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_TITLE_H_
