// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/chat_hud.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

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

  std::u16string operator()(const PlayerChat& chat) const {
    return Clip(std::format("Player {}: {}", chat.slot, chat.message), 72);
  }

  std::u16string operator()(const ChatHint& hint) const {
    return Clip(std::format("{}: item {} for {} at {} in world {}", hint.found ? "Found" : "Hint",
                            hint.item, hint.receiver, hint.location, hint.finder),
                72);
  }

  std::u16string operator()(const OutboundRow& row) const {
    return Clip(row.destination, 35) + u" · " + Clip(row.item, 34);
  }

  std::u16string operator()(const ChatDelivery& delivery) const {
    const auto reason = HoldReason(delivery.status);
    if (reason.empty()) return ue::ToUtf16(std::format("Received item {}", delivery.item.item));
    return ue::ToUtf16(std::format("Held {}: {}", delivery.item.item, reason));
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

void Append(std::vector<ChatLine>& lines, const ChatEntry& entry) {
  const bool room =
      std::holds_alternative<PlayerChat>(entry) || std::holds_alternative<ChatHint>(entry);
  if (room && std::ranges::count(lines, true, &ChatLine::room) == kRoomRows) {
    lines.erase(std::ranges::find(lines, true, &ChatLine::room));
  }
  if (lines.size() == kRows) lines.erase(lines.begin());
  lines.push_back({.text = std::visit(Caption{}, entry), .opacity = 1.F, .room = room});
}

bool Suppressed(ChatSurface surface) {
  return surface == ChatSurface::kAbsent || surface == ChatSurface::kHidden;
}

}  // namespace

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
    for (auto i = first; i < entries.size(); ++i) Append(lines_, entries[i]);
  }
  revision_ = newest;
  last_ = now;
  if (surface != ChatSurface::kObstructed || !Suppressed(surface_)) surface_ = surface;
  if (surface != ChatSurface::kClear) return {};
  return lines_;
}

}  // namespace cvap::ap
