// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/chat_hud.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "gml/archipelago/client.h"

#include "ap/chat_feed.h"
#include "ap/delivery.h"
#include "ap/outbound_row.h"
#include "ue/ue.h"

namespace cvap::ap {
namespace {

constexpr std::size_t kRows = 3;
constexpr int kRoomRows = 2;
constexpr auto kLifetime = std::chrono::seconds(8);
constexpr auto kFade = std::chrono::seconds(2);

// Leave the final UTF-16 unit for the ellipsis. The feed already validated the text.
std::u16string Clip(std::string_view text, std::size_t limit) {
  auto wide = ue::ToUtf16(text);
  if (wide.size() <= limit) return wide;

  wide.resize(limit - 1);
  if (wide.back() >= 0xd800 && wide.back() <= 0xdbff) wide.pop_back();
  wide.push_back(u'…');
  return wide;
}

std::string_view HoldReason(DeliveryStatus status) {
  switch (status) {
    case DeliveryStatus::kNotGiven:
      return kNotGivenReason;
    case DeliveryStatus::kUnknownItem:
      return kUnknownItemReason;
    case DeliveryStatus::kRegenMode:
      return kRegenModeReason;
    case DeliveryStatus::kRegenCap:
      return kRegenCapReason;
    case DeliveryStatus::kApplied:
      return {};
  }
  return {};
}

struct Caption {
  int slot;
  const gml::archipelago::Client* client = nullptr;

  bool missing = false;

  std::string Label(std::string_view value, std::string_view fallback) {
    auto name = ChatLabel(value);
    if (!name.empty()) return name;
    missing = true;
    return std::string(fallback);
  }

  std::string Player(int player, std::string_view fallback) {
    if (client == nullptr) return std::string(fallback);
    return Label(client->PlayerName(player), fallback);
  }

  // An empty game means the local game to the library. Never use that
  // default for an unknown foreign slot, even if the numeric IDs coincide.
  [[nodiscard]] std::optional<std::string> Game(int player) const {
    if (player == slot) return std::string{};
    auto game = client->PlayerGame(player);
    if (game.empty()) return std::nullopt;
    return game;
  }

  std::string Item(int64_t item, int receiver, std::string_view fallback) {
    if (client == nullptr) return std::string(fallback);
    const auto game = Game(receiver);
    if (!game) return std::string(fallback);
    return Label(client->ItemName(item, *game).value_or(""), fallback);
  }

  std::string Location(const ChatHint& hint) {
    constexpr std::string_view kUnknown = "an unknown location";
    if (client == nullptr) return std::string(kUnknown);
    const auto game = Game(hint.finder);
    if (!game) return std::string(kUnknown);
    return Label(client->LocationName(hint.location, *game).value_or(""), kUnknown);
  }

  std::u16string operator()(ChatStatus status) const {
    switch (status) {
      case ChatStatus::kConnected:
        return u"Connected";
      case ChatStatus::kDisconnected:
        return u"Disconnected";
      case ChatStatus::kRefused:
        return u"Connection refused";
      case ChatStatus::kMissingSeal:
        return u"Missing Oliver's Seal";
      case ChatStatus::kGoalConfirmed:
        return u"Goal complete";
    }
    return {};
  }

  std::u16string operator()(const PlayerChat& chat) {
    const auto player = Clip(Player(chat.slot, "Player"), 20);
    return player + u": " + Clip(chat.message, 70 - player.size());
  }

  std::u16string operator()(const ChatHint& hint) {
    const auto receiver = hint.receiver == slot ? "you" : Player(hint.receiver, "another player");
    auto world = std::string("your world");
    if (hint.finder != slot) {
      const auto finder = Player(hint.finder, "");
      world = finder.empty() ? "another world" : finder + "'s world";
    }
    return Clip(
        std::format("{}: {} for {} at {} in {}", hint.found ? "Found" : "Hint",
                    Item(hint.item, hint.receiver, "an item"), receiver, Location(hint), world),
        72);
  }

  std::u16string operator()(const OutboundRow& row) const {
    return Clip(row.destination, 35) + u" · " + Clip(row.item, 34);
  }

  std::u16string operator()(const ChatDelivery& delivery) {
    const auto reason = HoldReason(delivery.status);
    if (reason.empty()) return u"Received " + Clip(Item(delivery.item.item, slot, "an item"), 63);
    return u"Held " + Clip(Item(delivery.item.item, slot, "item"), 25) + u": " +
           ue::ToUtf16(reason);
  }

  std::u16string operator()(CatchUpSummary summary) const {
    return ue::ToUtf16(std::format("Caught up: {} applied", summary.applied));
  }
};

void Advance(std::vector<ChatLine>& lines, ChatFeed::Clock::duration elapsed) {
  for (auto& line : lines) {
    line.age += std::min(elapsed, kLifetime - line.age);
    const std::chrono::duration<float> remaining = kLifetime - line.age;
    line.opacity = std::min(1.F, remaining.count() / std::chrono::duration<float>(kFade).count());
  }
  std::erase_if(lines, [](const auto& line) { return line.age >= kLifetime; });
}

void Append(std::vector<ChatLine>& lines, const ChatFeed& feed, std::size_t index) {
  const auto& entry = feed.Entries()[index];
  const bool room =
      std::holds_alternative<PlayerChat>(entry) || std::holds_alternative<ChatHint>(entry);
  if (room && std::ranges::count(lines, true, &ChatLine::room) == kRoomRows) {
    lines.erase(std::ranges::find(lines, true, &ChatLine::room));
  }
  if (lines.size() == kRows) lines.erase(lines.begin());
  lines.push_back({.text = std::visit(Caption{.slot = feed.Slot()}, entry),
                   .opacity = 1.F,
                   .room = room,
                   .entry_id = feed.EntryId(index),
                   .needs_names = room || std::holds_alternative<ChatDelivery>(entry)});
}

bool Suppressed(ChatSurface surface) {
  return surface == ChatSurface::kAbsent || surface == ChatSurface::kHidden;
}

}  // namespace

void ChatHud::Resolve(const ChatFeed& feed, const gml::archipelago::Client& client) {
  std::size_t index = 0;
  for (auto& line : lines_) {
    if (!line.needs_names || !feed.InCurrentRoom(line.entry_id)) continue;
    while (index < feed.Entries().size() && feed.EntryId(index) < line.entry_id) ++index;
    if (index == feed.Entries().size()) break;
    if (feed.EntryId(index) == line.entry_id) {
      Caption caption{.slot = feed.Slot(), .client = &client};
      line.text = std::visit(caption, feed.Entries()[index]);
      line.needs_names = caption.missing;
    }
  }
}

std::span<const ChatLine> ChatHud::Update(const ChatFeed& feed, ChatSurface surface,
                                          Clock::time_point now) {
  if (feed.Generation() < generation_) return {};
  if (feed.Generation() != generation_) {
    lines_.clear();
    generation_ = feed.Generation();
    revision_ = 0;
  }
  const auto& entries = feed.Entries();
  const auto newest = entries.empty() ? 0 : feed.EntryId(entries.size() - 1);
  if (newest < revision_) return {};

  // A silent read still advances time. A menu pauses it. Consume both edges of a
  // hidden interval so messages accumulated out of sight never play on return.
  if (Suppressed(surface) || Suppressed(surface_)) {
    lines_.clear();
  } else {
    if (surface_ == ChatSurface::kClear && !lines_.empty()) Advance(lines_, now - last_);
    auto first = entries.size();
    while (first > 0 && feed.EntryId(first - 1) > revision_) --first;
    for (auto i = first; i < entries.size(); ++i) Append(lines_, feed, i);
  }
  revision_ = newest;
  last_ = now;
  if (surface != ChatSurface::kObstructed || !Suppressed(surface_)) surface_ = surface;
  if (surface != ChatSurface::kClear) return {};
  return lines_;
}

}  // namespace cvap::ap
