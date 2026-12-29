// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/journal.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "gml/mod.h"

#include "cv/events.h"
#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap::dev {

namespace {

bool IsControl(char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }

bool NeedsQuotes(std::string_view value) {
  return value.empty() || std::ranges::any_of(value, [](char c) {
           return c == ' ' || c == '"' || c == '\\' || c == '=' || IsControl(c);
         });
}

std::string Quoted(std::string_view value) {
  std::string out = "\"";
  for (const char c : value) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (IsControl(c)) {
          out += std::format("\\x{:02X}", static_cast<unsigned char>(c));
        } else {
          out += c;
        }
    }
  }
  return out + '"';
}

// A line being written: the prefix, the event's name, then its fields.
class Line {
 public:
  Line(std::string_view name, uint64_t tick) : text_(std::format("journal {}", name)) {
    Add("tick", std::to_string(tick));
  }
  void Add(std::string_view key, std::string_view value) {
    text_ += std::format(" {}={}", key, NeedsQuotes(value) ? Quoted(value) : std::string(value));
  }
  [[nodiscard]] std::string Text() && { return std::move(text_); }

 private:
  std::string text_;
};

// Each event's name and fields: one overload per kind of cv::EventData.
std::string Describe(uint64_t tick, const cv::PlayerDied& died) {
  Line line("PlayerDied", tick);
  line.Add("character", died.character);
  line.Add("level", died.level);
  return std::move(line).Text();
}

std::string Describe(uint64_t tick, const cv::ItemGained& gained) {
  Line line("ItemGained", tick);
  line.Add("article", gained.article);
  line.Add("count", std::to_string(gained.count));
  line.Add("owner", gained.owner);
  return std::move(line).Text();
}

std::string Describe(uint64_t tick, const cv::ShopPurchase& purchase) {
  Line line("ShopPurchase", tick);
  line.Add("vendor", purchase.vendor);
  line.Add("slot", purchase.slot);
  line.Add("article", purchase.article);
  line.Add("count", std::to_string(purchase.count));
  line.Add("limited", purchase.limited ? "1" : "0");
  line.Add("haze", std::to_string(purchase.haze));
  line.Add("trade_points", std::to_string(purchase.trade_points));
  line.Add("materials_count", std::to_string(purchase.materials.size()));
  for (std::size_t index = 0; index < purchase.materials.size(); ++index) {
    const auto& material = purchase.materials.at(index);
    const std::string key = std::format("materials_{}", index);
    line.Add(key + "_article", material.article);
    line.Add(key + "_count", std::to_string(material.count));
  }
  return std::move(line).Text();
}

template <typename Reward>
void AddRewards(Line& line, std::string_view key, const std::vector<Reward>& rewards) {
  line.Add(std::format("{}_count", key), std::to_string(rewards.size()));
  for (std::size_t index = 0; index < rewards.size(); ++index) {
    const auto& reward = rewards.at(index);
    const std::string entry = std::format("{}_{}", key, index);
    line.Add(entry + "_article", reward.article);
    line.Add(entry + "_count", std::to_string(reward.count));
    if constexpr (std::is_same_v<Reward, cv::BossReward>) {
      line.Add(entry + "_gain_only_once", reward.gain_only_once ? "1" : "0");
      line.Add(entry + "_once_symbol", reward.once_symbol);
    }
  }
}

std::string Describe(uint64_t tick, const cv::BossRewards& rewards) {
  Line line("BossRewards", tick);
  line.Add("actor", rewards.actor);
  line.Add("level", rewards.level);
  line.Add("package", rewards.package);
  line.Add("area_id", rewards.area_id);
  line.Add("defeat_symbol", rewards.defeat_symbol);
  line.Add("append_defeat_symbol", rewards.append_defeat_symbol);
  line.Add("phase", std::to_string(rewards.phase));
  line.Add("not_goal", rewards.not_goal ? "1" : "0");
  line.Add("last_boss", rewards.last_boss ? "1" : "0");
  line.Add("award_withheld", rewards.award_withheld ? "1" : "0");
  AddRewards(line, "host", rewards.host);
  AddRewards(line, "guest", rewards.guest);
  AddRewards(line, "co_op_host", rewards.co_op_host);
  AddRewards(line, "co_op_guest", rewards.co_op_guest);
  return std::move(line).Text();
}

std::string_view MapName(cv::FlagMap map) {
  return map == cv::FlagMap::kBool ? "BoolMap" : "ValMap";
}
std::string_view SetterName(cv::Setter setter) {
  switch (setter) {
    case cv::Setter::kSetGameProgress:
      return "SetGameProgress";
    case cv::Setter::kSetGameProgressInt:
      return "SetGameProgressInt";
    case cv::Setter::kNone:
      break;
  }
  return "none";
}
// A value before or after a change; "none" when the key wasn't there.
std::string Value(const std::optional<int32_t>& value) {
  return value ? std::to_string(*value) : "none";
}

std::string Describe(uint64_t tick, const cv::FlagSet& set) {
  Line line("FlagSet", tick);
  line.Add("name", set.name);
  line.Add("map", MapName(set.map));
  const auto prefix = std::string_view(set.name).substr(0, cv::kSaveRecordPrefix.size());
  if (!std::ranges::equal(prefix, cv::kSaveRecordPrefix)) {
    line.Add("old", Value(set.old));
    line.Add("new", Value(set.now));
  }
  line.Add("setter", SetterName(set.setter));
  return std::move(line).Text();
}

std::string FlagNames(const std::vector<cv::FlagSet>& changes) {
  std::string names;
  for (const cv::FlagSet& flag : changes) {
    if (!names.empty()) names += ' ';
    names += flag.name;
  }
  return names;
}

std::string Describe(uint64_t tick, const cv::VestigeRestored& restored) {
  Line line("VestigeRestored", tick);
  line.Add("article", restored.article);
  line.Add("article_path", restored.article_path);
  line.Add("count", std::to_string(restored.count));
  line.Add("article_flag", restored.article_flag);
  line.Add("memory", restored.memory);
  line.Add("memory_row", restored.memory_row);
  line.Add("symbol", restored.symbol);
  line.Add("flags", FlagNames(restored.flags));
  return std::move(line).Text();
}

std::string Describe(uint64_t tick, const cv::ChestOpened& opened) {
  Line line("ChestOpened", tick);
  line.Add("actor", opened.actor);
  line.Add("level", opened.level);
  line.Add("package", opened.package);
  line.Add("hold_name", opened.hold_name);
  line.Add("hold_value",
           opened.hold_value ? std::to_string(static_cast<int>(*opened.hold_value)) : "none");
  line.Add("contents", std::to_string(opened.contents.size()));
  for (std::size_t i = 0; i < opened.contents.size(); ++i) {
    const cv::ChestContent& content = opened.contents.at(i);
    line.Add(std::format("article_{}", i), content.article);
    line.Add(std::format("count_{}", i), std::to_string(content.count));
    line.Add(std::format("grind_{}", i), std::to_string(content.grind));
  }
  line.Add("flags", FlagNames(opened.flags));
  line.Add("withheld", opened.award_withheld ? "1" : "0");
  return std::move(line).Text();
}

std::string Describe(uint64_t tick, const cv::PickupEvidence& pickup) {
  Line line("PickupEvidence", tick);
  line.Add("actor", pickup.actor);
  line.Add("level", pickup.level);
  return std::move(line).Text();
}

std::string Describe(uint64_t tick, const cv::LocationTaken& taken) {
  Line line("LocationTaken", tick);
  line.Add("actor", taken.actor);
  line.Add("level", taken.level);
  line.Add("package", taken.package);
  line.Add("article", taken.article);
  line.Add("count", std::to_string(taken.count));
  line.Add("article_flag", taken.article_flag);
  line.Add("gained", taken.gained ? "1" : "0");
  line.Add("hold_name", taken.hold_name);
  line.Add("hold_tick", taken.hold_tick ? std::to_string(*taken.hold_tick) : "none");
  line.Add("hold_value",
           taken.hold_value ? std::to_string(static_cast<int>(*taken.hold_value)) : "none");
  line.Add("hold_persistent",
           taken.hold_tick ? std::to_string(static_cast<int>(taken.hold_persistent)) : "none");
  line.Add("flags", FlagNames(taken.flags));
  return std::move(line).Text();
}

std::string Describe(uint64_t tick, const cv::FlagWritesUnchanged& unchanged) {
  Line line("FlagWritesUnchanged", tick);
  line.Add("count", std::to_string(unchanged.count));
  line.Add("setter", SetterName(unchanged.setter));
  return std::move(line).Text();
}

std::string Describe(uint64_t tick, const cv::SaveLoaded& loaded) {
  Line line("SaveLoaded", tick);
  line.Add("via", loaded.via);
  return std::move(line).Text();
}

std::string Describe(uint64_t tick, const cv::SaveUnloaded& unloaded) {
  Line line("SaveUnloaded", tick);
  line.Add("via", unloaded.via);
  return std::move(line).Text();
}

std::string Describe(uint64_t tick, const cv::NewGame& /*new_game*/) {
  return Line("NewGame", tick).Text();
}

std::string Describe(uint64_t tick, const cv::NewGameSaved& /*saved*/) {
  return Line("NewGameSaved", tick).Text();
}

void Log(ue::GameThread /*game_thread*/, const cv::Event& event) {
  gml::mod::CurrentHost().Info("{}", JournalLine(event));
}

}  // namespace

std::string JournalLine(const cv::Event& event) {
  return std::visit([&](const auto& data) { return Describe(event.tick, data); }, event.data);
}

void StartJournal() { cv::Subscribe(&Log); }
void StopJournal() { cv::Unsubscribe(&Log); }

}  // namespace cvap::dev
