// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_CHAT_FEED_H_
#define SRC_AP_INCLUDE_AP_CHAT_FEED_H_

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/session.h"

#include "ap/outbound_row.h"

namespace cvap::ap {

// An unusable name is empty. Apply before composing any caption.
[[nodiscard]] std::string ChatLabel(std::string_view label);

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

  // Reset starts a new generation. Entry IDs increase within it, including for
  // identical rows. The index must be in Entries() for this read.
  [[nodiscard]] uint64_t Generation() const { return generation_; }
  [[nodiscard]] uint64_t EntryId(std::size_t index) const { return ids_.at(index); }

  // A later handshake must never supply names for earlier entries, even if
  // the slot and numeric IDs are reused.
  [[nodiscard]] bool InCurrentRoom(uint64_t id) const {
    return connection_ == ChatStatus::kConnected && id >= room_start_;
  }
  [[nodiscard]] int Slot() const { return slot_; }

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
  static constexpr std::size_t kHistory = 32;
  std::deque<ChatEntry> entries_;
  std::array<uint64_t, kHistory> ids_{};
  uint64_t generation_ = 0;
  uint64_t next_id_ = 1;
  uint64_t room_start_ = 0;
  std::optional<ChatStatus> connection_;
  int team_ = -1;
  int slot_ = 0;
  Clock::time_point window_;
  int prints_ = 0;
};

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_CHAT_FEED_H_
