// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_CHAT_HUD_H_
#define SRC_AP_INCLUDE_AP_CHAT_HUD_H_

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "gml/archipelago/client.h"

#include "ap/chat_feed.h"
#include "ue/game_thread.h"

namespace cvap::ap {

// The field owner supplies visibility. Unknown clearance holds the display.
enum class ChatSurface : uint8_t { kAbsent, kHidden, kObstructed, kClear };

struct ChatLine {
  std::u16string text;
  float opacity;
  bool room;
  uint64_t entry_id;
  bool needs_names;
  ChatFeed::Clock::duration age{};
};

// Single-threaded projection of one ChatFeed across its Reset calls.
class ChatHud {
 public:
  using Clock = ChatFeed::Clock;

  // Supply snapshots of that feed in order, monotonic time and each visibility edge.
  // Older generations return no rows and leave the current state alone. Return the current
  // visible rows in reading order. The span lasts until the next update.
  [[nodiscard]] std::span<const ChatLine> Update(const ChatFeed& feed, ChatSurface surface,
                                                 Clock::time_point now);

  // Read the active attachment under its lock. Resolve names only on visible
  // lines in the accepted room. No client or game reference survives this call.
  [[nodiscard]] std::span<const ChatLine> UpdateAttached(ue::GameThread game_thread,
                                                         ChatSurface surface,
                                                         Clock::time_point now);

 private:
  void Resolve(const ChatFeed& feed, const gml::archipelago::Client& client);

  uint64_t generation_ = 0;
  uint64_t revision_ = 0;
  Clock::time_point last_;
  ChatSurface surface_ = ChatSurface::kClear;
  std::vector<ChatLine> lines_;
};

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_CHAT_HUD_H_
