// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_
#define SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_

#include <cstdint>
#include <functional>
#include <string>

#include "ue/game_thread.h"

namespace cvap::cv {

// Only the game thread drives this watch. A queued inspection can outlive the field
// that requested it. After departure it may remove an old panel, never mount one.
class ConnectionPanelWatch {
 public:
  [[nodiscard]] bool Tick(bool in_field, uint64_t tick);
  enum class Work : uint8_t { kInspect, kRemove, kSkip };
  [[nodiscard]] Work Begin();
  void Stop();

 private:
  bool pending_ = false;
  bool leaving_ = false;
  bool stopped_ = false;
  bool in_field_ = false;
  uint64_t next_ = 0;
};

// The guard revalidates the original snapshot in a queued inspection. It never
// refreshes the server link. An empty guard means no identity was displayed.
struct PanelCaption {
  std::u16string text;
  std::function<bool(ue::GameThread)> current;
};
using ReadPanelText = PanelCaption (*)(ue::GameThread);

// After the flow tick, queue at most one inspection. The menu owns input and Back.
void OnConnectionPanelTick(ue::GameThread game_thread, ReadPanelText read);
// From shutdown before the game thread stops. Removes only the panel we mounted.
void RemoveConnectionPanel();

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_
