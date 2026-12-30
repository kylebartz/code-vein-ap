// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/chat_feed.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "gml/archipelago/client.h"
#include "gml/archipelago/session.h"

#include "ap/outbound_row.h"
#include "ue/ue.h"

namespace cvap::ap {
namespace {

namespace ev = gml::archipelago::event;

constexpr int kRoomHistory = 8;
constexpr int kPrintsPerSecond = 4;
constexpr std::size_t kTextBytes = 256;

bool RoomMessage(const ChatEntry& entry) {
  return std::holds_alternative<PlayerChat>(entry) || std::holds_alternative<ChatHint>(entry);
}

constexpr std::u16string_view kSpaces =
    u" \u00a0\u1680\u2000\u2001\u2002\u2003\u2004\u2005\u2006\u2007\u2008\u2009\u200a\u202f\u205f"
    u"\u3000";

// An invisible prefix can precede the marker. Check the command word itself, allowing
// ordinary punctuation such as "Good luck!" and numeric fractions such as "1/2".
bool ContainsCommand(std::u16string_view text) {
  for (auto i = text.find_first_of(u"!/"); i != std::u16string_view::npos;
       i = text.find_first_of(u"!/", i + 1)) {
    if (i + 1 < text.size() && text[i + 1] >= u'a' && text[i + 1] <= u'z') return true;
  }
  return false;
}

bool Sensitive(std::u16string text, bool speech) {
  // A copied endpoint can contain user info even without a URL scheme.
  const auto colon = text.find(u':');
  if (colon != std::u16string::npos && text.find(u'@', colon + 1) != std::u16string::npos) {
    return true;
  }

  for (char16_t& c : text) {
    if (c >= u'A' && c <= u'Z') c = static_cast<char16_t>(c + (u'a' - u'A'));
  }
  if (speech && ContainsCommand(text)) return true;

  // Compare labels independently of spelling separators, including quotes in pasted JSON.
  std::erase_if(text, [](char16_t c) {
    return (c < u'a' || c > u'z') && c != u'!' && c != u'/' && c != u':' && c != u'=';
  });
  constexpr auto kSensitive = std::to_array<std::u16string_view>(
      {u"!admin",     u"/login",     u"://",        u"password",      u"passwd", u"passphrase",
       u"apikey",     u"secret",     u"credential", u"authorization", u"bearer", u"privatekey",
       u"token=",     u"token:",     u"pwd=",       u"pwd:",          u"auth=",  u"auth:",
       u"sessionid=", u"sessionid:", u"pass=",      u"pass:"});
  return std::ranges::any_of(kSensitive, [&](auto label) { return text.contains(label); });
}

bool Control(char16_t c) {
  return c < 0x20 || c == 0x00ad || c == 0x061c || (c >= 0x7f && c <= 0x9f) ||
         (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) ||
         (c >= 0x2060 && c <= 0x206f) || c == 0xfeff;
}

// Unicode 17 Default_Ignorable_Code_Point ranges outside Control, checked with the
// dev shell's Node Unicode property escapes (research/archipelago-chat.md).
bool Ignorable(char32_t c) {
  return c == 0x034f || (c >= 0x115f && c <= 0x1160) || (c >= 0x17b4 && c <= 0x17b5) ||
         (c >= 0x180b && c <= 0x180f) || c == 0x3164 || (c >= 0xfe00 && c <= 0xfe0f) ||
         c == 0xffa0 || (c >= 0xfff0 && c <= 0xfff8) || (c >= 0x1bca0 && c <= 0x1bca3) ||
         (c >= 0x1d173 && c <= 0x1d17a) || (c >= 0xe0000 && c <= 0xe0fff);
}

// Text has passed the UTF-8 round trip. Skip whole code points for the prefix check
// only, keeping variation selectors inside the original message.
char32_t FirstVisible(std::u16string_view text) {
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (kSpaces.contains(text[i]) || text[i] == 0x2800) continue;
    char32_t c = text[i];
    if (c >= 0xd800 && c < 0xdc00 && i + 1 < text.size()) {
      c = 0x10000 + ((c - 0xd800) << 10) + (text[++i] - 0xdc00);
    }
    if (!Ignorable(c)) return c;
  }
  return 0;
}

// Bound work before transcoding. Cut before a partial UTF-8 sequence, then reject malformed
// input, embedded line breaks and invisible controls in the retained portion.
std::string DisplayText(std::string_view text, bool speech) {
  if (text.size() > kTextBytes) {
    auto end = kTextBytes;
    while (end != 0 && (static_cast<unsigned char>(text[end]) & 0xc0U) == 0x80U) --end;
    text = text.substr(0, end);
    // The discarded suffix could contain the at sign of a copied endpoint.
    if (text.contains(':')) return {};
  }
  const auto wide = ue::ToUtf16(text);
  if (ue::ToUtf8(wide) != text) return {};
  if (std::ranges::any_of(wide, Control) || Sensitive(wide, speech)) return {};

  // MultiServer broadcasts commands as Chat too (research/archipelago-chat.md).
  const auto first = FirstVisible(wide);
  if (first == 0) return {};
  if (speech && (first == U'!' || first == U'/')) return {};
  return std::string(text);
}

bool Relevant(const ev::PrintJSON& packet, int slot) {
  return packet.type == "Hint" && packet.receiving && *packet.receiving > 0 && packet.item &&
         packet.item->player > 0 && packet.item->location > 0 && packet.found.has_value() &&
         (*packet.receiving == slot || packet.item->player == slot);
}

bool SameReceipt(const gml::archipelago::Item& a, const gml::archipelago::Item& b) {
  if (a.index >= 0 && b.index >= 0) return a.index == b.index;
  // A Found hold can gain its index before the next retry.
  return a.location > 0 && a.location == b.location && a.player == b.player && a.item == b.item;
}

}  // namespace

std::string ChatLabel(std::string_view label) {
  if (label.size() > kTextBytes) return {};
  auto number = label;
  for (const std::string_view prefix : {"Item ", "Location ", "Player "}) {
    if (label.starts_with(prefix)) number = label.substr(prefix.size());
  }
  if (number.find_first_not_of(" 0123456789") == std::string_view::npos) return {};
  return DisplayText(label, true);
}

void ChatFeed::Reset() {
  // Release the attachment without constructing a new deque during shutdown.
  entries_.clear();
  ++generation_;
  next_id_ = 1;
  connection_.reset();
  team_ = -1;
  slot_ = 0;
  prints_ = 0;
}

void ChatFeed::Append(ChatEntry entry) {
  auto evict = entries_.end();
  if (RoomMessage(entry) && (entries_.size() == kHistory ||
                             std::ranges::count_if(entries_, RoomMessage) >= kRoomHistory)) {
    evict = std::ranges::find_if(entries_, RoomMessage);
  }
  if (evict == entries_.end() && entries_.size() == kHistory) evict = entries_.begin();
  if (evict != entries_.end()) {
    // Room traffic can evict an entry in the middle. Keep each survivor's identity.
    const auto id = ids_.begin() + (evict - entries_.begin());
    std::move(id + 1, ids_.end(), id);
    entries_.erase(evict);
  }
  ids_.at(entries_.size()) = next_id_++;
  entries_.push_back(std::move(entry));
}

void ChatFeed::Observe(const gml::archipelago::Event& event, Clock::time_point now) {
  ChatStatus status{};
  if (const auto* connected = std::get_if<ev::Connected>(&event)) {
    if (connected->slot <= 0 || connected->team < 0) return;
    room_start_ = next_id_;
    team_ = connected->team;
    slot_ = connected->slot;
    status = ChatStatus::kConnected;
  } else if (std::holds_alternative<ev::Disconnected>(event)) {
    status = ChatStatus::kDisconnected;
  } else if (std::holds_alternative<ev::Refused>(event)) {
    status = ChatStatus::kRefused;
  } else {
    const auto* packet = std::get_if<ev::PrintJSON>(&event);
    if (packet != nullptr && connection_ == ChatStatus::kConnected) Print(*packet, now);
    return;
  }

  if (connection_ == status) return;
  connection_ = status;
  Append(status);
}

void ChatFeed::Print(const ev::PrintJSON& packet, Clock::time_point now) {
  if (packet.team && *packet.team != team_) return;
  if (prints_ == 0 || now - window_ >= std::chrono::seconds(1)) {
    window_ = now;
    prints_ = 0;
  }
  if (prints_ >= kPrintsPerSecond) return;

  if (packet.type == "Chat" && packet.team && packet.slot && *packet.slot > 0) {
    auto message = DisplayText(packet.message, true);
    if (message.empty()) return;
    Append(PlayerChat{.slot = *packet.slot, .message = std::move(message)});
  } else if (Relevant(packet, slot_)) {
    const auto& item = *packet.item;
    const ChatHint hint{.receiver = *packet.receiving,
                        .finder = item.player,
                        .location = item.location,
                        .item = item.item,
                        .found = *packet.found};
    for (const auto& entry : entries_) {
      const auto* old = std::get_if<ChatHint>(&entry);
      if (old != nullptr && *old == hint) return;
    }
    Append(hint);
  } else {
    return;
  }
  ++prints_;
}

void ChatFeed::Sent(const OutboundRow& row) {
  OutboundRow bounded{.item = DisplayText(row.item, false),
                      .destination = DisplayText(row.destination, false)};
  // Both names were resolved before consumption. Withhold only the label that failed.
  if (bounded.item.empty()) bounded.item = "Item";
  if (bounded.destination.empty()) bounded.destination = "Sent to another player";
  Append(std::move(bounded));
}

void ChatFeed::Recorded(ChatDelivery delivery) {
  for (const auto& entry : entries_) {
    const auto* old = std::get_if<ChatDelivery>(&entry);
    if (old != nullptr && SameReceipt(old->item, delivery.item) &&
        (old->status == delivery.status || old->status == DeliveryStatus::kApplied)) {
      return;
    }
  }
  Append(delivery);
}

void ChatFeed::Summarize(CatchUpSummary summary) {
  if (summary.applied != 0) Append(summary);
}

void ChatFeed::MissingSeal() { Append(ChatStatus::kMissingSeal); }

void ChatFeed::GoalConfirmed() { Append(ChatStatus::kGoalConfirmed); }

}  // namespace cvap::ap
