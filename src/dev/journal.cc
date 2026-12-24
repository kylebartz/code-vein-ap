// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/journal.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "gml/mod.h"

#include "cv/events.h"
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
