// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "gml/archipelago/items.h"

#include "ap/delivery.h"
#include "base/error.h"
#include "cv/grants.h"
#include "nlohmann/json.hpp"
#include "nlohmann/json_fwd.hpp"

namespace cvap::ap {

namespace archipelago = gml::archipelago;

namespace {

std::size_t Digits(int64_t value) { return std::to_string(value).size(); }

// The bytes a count gains when it moves on by one.
std::size_t CountGrowth(std::size_t count) {
  return Digits(static_cast<int64_t>(count) + 1) - Digits(static_cast<int64_t>(count));
}

// A reason in either held list escapes to at most three bytes per byte, and a version 2 empty
// reason is one byte (archipelago/SPEC.md, "The binding").
constexpr std::size_t kReasonBytes = std::max<std::size_t>(1, 3 * kMaxReasonBytes);

std::size_t PickupGrowth(const archipelago::SaveBinding& binding, int player, int64_t location,
                         int64_t item) {
  // " <player>:<location>:<item>" after the count.
  return 3 + Digits(player) + Digits(location) + Digits(item) + CountGrowth(binding.pickups.size());
}

std::size_t FoundGrowth(const archipelago::SaveBinding& binding, const archipelago::Item& item) {
  const auto held =
      std::ranges::find(binding.held_found, item.location,
                        [](const archipelago::HeldItem& h) { return h.item.location; });
  // A retry may replace the reason: count the new one in full.
  if (held != binding.held_found.end()) {
    return std::max(PickupGrowth(binding, binding.slot, item.location, item.item), kReasonBytes);
  }
  // The specification's bound for a new held Found entry, with the version 2 header if it is
  // the first.
  const std::size_t section =
      binding.held_found.empty() ? 12 + Digits(1) : CountGrowth(binding.held_found.size());
  return std::max(PickupGrowth(binding, binding.slot, item.location, item.item),
                  56 + kReasonBytes + section);
}

std::size_t IndexedGrowth(const archipelago::SaveBinding& binding, const archipelago::Item& item) {
  const bool held = std::ranges::contains(binding.held, item.index, &archipelago::HeldEntry::index);
  if (held) return kReasonBytes;
  // A new entry moves N on, applied or held. " <index>:<t|u>:<reason>" for a hold.
  const std::size_t applied = CountGrowth(static_cast<std::size_t>(binding.applied_count));
  return applied + CountGrowth(binding.held.size()) + 4 + Digits(item.index) + kReasonBytes;
}

}  // namespace

RegenMode ParseRegenMode(std::string_view slot_data) {
  const auto data = nlohmann::json::parse(slot_data, nullptr, false);
  if (data.is_discarded() || !data.is_object()) return RegenMode::kUnknown;
  const auto option = data.find("auto_use_regen_factors");
  if (option == data.end()) return RegenMode::kManual;
  // Archipelago serializes a Toggle option as 0 or 1.
  if (option->is_boolean()) return option->get<bool>() ? RegenMode::kAuto : RegenMode::kManual;
  if (option->is_number_integer()) {
    const auto value = option->get<int64_t>();
    if (value == 0) return RegenMode::kManual;
    if (value == 1) return RegenMode::kAuto;
  }
  return RegenMode::kUnknown;
}

std::size_t DeliveryGrowth(const archipelago::SaveBinding& binding,
                           archipelago::ItemBatch::Mode mode, const archipelago::Item& item) {
  if (mode == archipelago::ItemBatch::Mode::kFound) return FoundGrowth(binding, item);
  return IndexedGrowth(binding, item);
}

Grant Classify(int32_t requested, const Result<cv::GrantResult>& result) {
  if (!result) return Grant::kNotGiven;
  if (result->already_owned || result->added >= requested) return Grant::kApplied;
  return result->added > 0 ? Grant::kPartial : Grant::kNotGiven;
}

}  // namespace cvap::ap
