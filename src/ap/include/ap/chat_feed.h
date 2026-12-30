// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_CHAT_FEED_H_
#define SRC_AP_INCLUDE_AP_CHAT_FEED_H_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <variant>

#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/session.h"

#include "ap/outbound_row.h"

namespace cvap::ap {

enum class ChatStatus : uint8_t {
  kConnected,
  kDisconnected,
  kRefused,
  kMissingSeal,
  kGoalConfirmed
};

struct PlayerChat {
  int slot;
  std::string message;
};

struct ChatHint {
  int receiver;
  int finder;
  int64_t location;
  int64_t item;
  bool found;
  bool operator==(const ChatHint&) const = default;
};

// A recorded outcome. A hold says why the item is still waiting.
enum class DeliveryStatus : uint8_t { kApplied, kNotGiven, kUnknownItem, kRegenMode, kRegenCap };

struct ChatDelivery {
  gml::archipelago::Item item;
  DeliveryStatus status;
};

struct CatchUpSummary {
  std::size_t applied;
};

using ChatEntry =
    std::variant<ChatStatus, PlayerChat, ChatHint, OutboundRow, ChatDelivery, CatchUpSummary>;

// Passive history for one attachment, used by one thread. Reset on detach, even if the
// next character has the same slot. The caller owns event routing and all decisions.
class ChatFeed {
 public:
  using Clock = std::chrono::steady_clock;

  void Reset();
  [[nodiscard]] const std::deque<ChatEntry>& Entries() const { return entries_; }

  // Pass events in poll order for the current attachment only.
  void Observe(const gml::archipelago::Event& event, Clock::time_point now);
  // Once per row consumed by ShowOutbound, including separate sends with identical labels.
  void Sent(const OutboundRow& row);
  // After a successful report. For applied catch-up items pass only the batch summary.
  void Recorded(ChatDelivery delivery);
  void Summarize(CatchUpSummary summary);
  void MissingSeal();
  void GoalConfirmed();

 private:
  void Append(ChatEntry entry);
  void Print(const gml::archipelago::event::PrintJSON& packet, Clock::time_point now);
  std::deque<ChatEntry> entries_;
  std::optional<ChatStatus> connection_;
  int team_ = -1;
  int slot_ = 0;
  Clock::time_point window_;
  int prints_ = 0;
};

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_CHAT_FEED_H_
