// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/pickup_preview.h"

#include <array>
#include <cstddef>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>

#include "base/error.h"
#include "cv/grants.h"
#include "ue/ue.h"

namespace cvap::dev {
namespace {

// Undo only the escapes produced by tools/host.py. Never interpret an escape
// in the decoded output a second time.
[[nodiscard]] Result<std::string> Decode(std::string_view word) {
  std::string name;
  while (!word.empty()) {
    if (word.starts_with("%20") || word.starts_with("%25")) {
      name += word[2] == '0' ? ' ' : '%';
      word.remove_prefix(3);
    } else {
      if (word.front() == '%') return Fail("invalid preview name escape");
      name += word.front();
      word.remove_prefix(1);
    }
  }
  // Diagnostic limit only. Never shorten the supplied name.
  if (name.size() > 256 || name.find_first_not_of(' ') == std::string::npos) {
    return Fail("preview names need visible text and at most 256 UTF-8 bytes each");
  }
  return name;
}

struct Sample {
  std::string_view item;
  std::string_view recipient;
};

[[nodiscard]] Result<void> Show(const PreviewRow& submit, const Sample& sample) {
  const auto label = cv::SendLabel(sample.item, sample.recipient);
  const auto text = ue::ToUtf16(label);
  if (ue::ToUtf8(text) != label) return Fail("invalid UTF-8 in preview");
  for (const char16_t ch : text) {
    if (ch < 32 || (ch >= 127 && ch <= 159) || ch == u'\u2028' || ch == u'\u2029') {
      return Fail("preview names must be single-line text");
    }
  }
  return submit(text, 1);
}

// A stock entry has no replacement text. Its count identifies the submission
// in the native page captures (research/pickup-ui.md, #126).
[[nodiscard]] Result<void> Series(const PreviewRow& submit, std::span<const Sample> samples) {
  int ordinal = 0;
  for (const Sample& sample : samples) {
    ++ordinal;
    const auto shown = sample.item.empty() ? submit({}, (ordinal + 1) / 2) : Show(submit, sample);
    if (!shown) {
      return Fail(std::format("preview stopped at row {} of {}: {}", ordinal, samples.size(),
                              shown.error().message));
    }
  }
  return {};
}

}  // namespace

Result<void> PreviewSend(std::string_view item, std::string_view player, const PreviewRow& submit) {
  const auto name = Decode(item);
  if (!name) return std::unexpected(name.error());
  const auto recipient = Decode(player);
  if (!recipient) return std::unexpected(recipient.error());
  return Show(submit, {.item = *name, .recipient = *recipient});
}

Result<void> PreviewBurst(int count, const PreviewRow& submit) {
  if (count != 8 && count != 12) return Fail("preview-burst needs 8 or 12 rows");
  // Duplicate Alice's send across the first four-row page boundary (#126).
  constexpr std::array<Sample, 12> kMixed{{{},
                                           {.item = "Hookshot", .recipient = "Alice"},
                                           {},
                                           {.item = "Bow", .recipient = "Bob"},
                                           {},
                                           {.item = "Titanite Shard", .recipient = "Éva"},
                                           {},
                                           {.item = "Hookshot", .recipient = "Alice"},
                                           {},
                                           {.item = "Map Height", .recipient = "Script"},
                                           {},
                                           {.item = "Awake MJ018", .recipient = "Claire"}}};
  return Series(submit, std::span(kMixed).first(static_cast<std::size_t>(count)));
}

Result<void> PreviewLengths(const PreviewRow& submit) {
  constexpr std::array<Sample, 8> kLengths = {
      {{.item = "Hookshot", .recipient = "Alice"},
       {.item = "Titanite Shard", .recipient = "Alice"},
       {.item = "Progressive Hookshot", .recipient = "Alice"},
       {.item = "Titanite Shard", .recipient = "雪"},
       {.item = "Hookshot", .recipient = "iiiiiiiiiiiiiiii"},
       {.item = "Hookshot", .recipient = "WWWWWWWWWWWWWWWW"},
       {.item = "Progressive Hookshot", .recipient = "Bartholomew_1234"},
       {.item = "Progressive Bow of Light and Shadow Upgrade", .recipient = "Bartholomew_1234"}}};
  return Series(submit, kLengths);
}

}  // namespace cvap::dev
