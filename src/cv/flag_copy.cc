// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/flag_copy.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ue/containers.h"
#include "ue/ue.h"

namespace cvap::cv {

void FlagCopy::Drop() {
  bools_ = {};
  values_ = {};
  taken_ = false;
  pass_.reset();
  unresolved_.clear();
}

FlagCopy::Slot* FlagCopy::SlotAt(MapCopy& copy, int slot) {
  if (slot < 0 || std::cmp_greater_equal(slot, copy.slots.size())) return nullptr;
  return &copy.slots[static_cast<std::size_t>(slot)];
}

FlagCopy::Compared FlagCopy::Compare(const ProgressMaps& maps, const Write& write,
                                     std::vector<FlagSet>& changes) {
  MapCopy& copy = Of(write.map);
  const auto known = copy.index.find(write.symbol);
  // During a pass that moved keys, the index can be behind the slots, or past them once a map that
  // shrank has ended: trust it only if they agree.
  Slot* stored = known == copy.index.end() ? nullptr : SlotAt(copy, known->second);
  if (stored == nullptr || !stored->occupied || stored->key != write.symbol) {
    unresolved_.insert_or_assign(std::u16string(write.symbol), write.setter);
    return Compared::kUnknown;
  }

  const int slot = known->second;
  std::optional<int32_t> now;
  const auto read = [&](const auto& table) {
    if (slot < table.Slots() && table.Occupied(slot)) {
      const auto entry = table.At(slot);
      if (entry.key.Is(stored->key)) now = static_cast<int32_t>(entry.value);
    }
  };
  if (write.map == FlagMap::kBool) {
    read(maps.bools);
  } else {
    read(maps.values);
  }
  if (!now) {  // the table moved it: the next pass finds where
    unresolved_.insert_or_assign(std::u16string(write.symbol), write.setter);
    return Compared::kUnknown;
  }
  if (*now == stored->value) return Compared::kUnchanged;

  changes.push_back({.name = ue::ToUtf8(stored->key),
                     .map = write.map,
                     .old = stored->value,
                     .now = *now,
                     .setter = write.setter});
  stored->value = *now;
  return Compared::kChanged;
}

void FlagCopy::StartPass(bool report) {
  if (pass_) {
    pass_->report = pass_->report || report;
    return;
  }
  pass_.emplace().report = report;
}

bool FlagCopy::PassStep(const ProgressMaps& maps, int slots, std::vector<FlagSet>& changes) {
  for (int left = slots; left > 0;) {
    if (!pass_) return true;
    Pass& pass = *pass_;
    const bool bools = pass.map == FlagMap::kBool;
    const int table_slots = bools ? maps.bools.Slots() : maps.values.Slots();
    // Past the table's slots too, while the copy has more: those keys went.
    const int end = std::max(table_slots, static_cast<int>(Of(pass.map).slots.size()));
    if (pass.slot >= end) {
      Of(pass.map).slots.resize(static_cast<std::size_t>(table_slots));
      EndOfMap(pass, changes);  // which may end the pass
      continue;
    }
    if (bools) {
      PassSlot(pass, maps.bools, changes);
    } else {
      PassSlot(pass, maps.values, changes);
    }
    ++pass.slot;
    --left;
  }
  return !pass_.has_value();
}

template <typename V>
void FlagCopy::PassSlot(Pass& pass, const ue::TMap<ue::FString, V>& table,
                        std::vector<FlagSet>& changes) {
  const int slot = pass.slot;
  MapCopy& copy = Of(pass.map);
  if (copy.slots.size() <= static_cast<std::size_t>(slot)) {
    copy.slots.resize(static_cast<std::size_t>(slot) + 1);
  }
  Slot& stored = copy.slots[static_cast<std::size_t>(slot)];
  const auto leave = [&] {
    if (!stored.occupied) return;
    pass.left.insert_or_assign(std::move(stored.key), stored.value);
    stored = {};
    pass.restructured = true;
  };

  if (slot >= table.Slots() || !table.Occupied(slot)) {
    leave();
    return;
  }
  const auto entry = table.At(slot);
  const auto now = static_cast<int32_t>(entry.value);
  if (stored.occupied && entry.key.Is(stored.key)) {  // the usual case: the same key
    if (stored.value != now) {
      Report(pass, stored.key, stored.value, now, changes);
      stored.value = now;
    }
    return;
  }

  // Another key, or a slot that was free: the key is new, or moved here.
  leave();
  pass.restructured = true;
  std::u16string key = entry.key.Wide();
  std::optional<int32_t> old;
  if (const auto went = pass.left.find(key); went != pass.left.end()) {  // from an earlier slot
    old = went->second;
    pass.left.erase(went);
  } else if (const auto at = copy.index.find(key); at != copy.index.end()) {  // from a later one
    Slot* from = SlotAt(copy, at->second);
    if (from != nullptr && from->occupied && from->key == key) {
      old = from->value;
      *from = {};  // so that the pass doesn't find it gone there
    }
  }
  if (old != now) Report(pass, key, old, now, changes);
  stored = {.occupied = true, .key = std::move(key), .value = now};
}

void FlagCopy::EndOfMap(Pass& pass, std::vector<FlagSet>& changes) {
  for (const auto& [key, value] : pass.left) Report(pass, key, value, std::nullopt, changes);
  pass.left.clear();
  if (pass.map == FlagMap::kBool) {
    pass.map = FlagMap::kValue;
    pass.slot = 0;
    return;
  }

  if (pass.restructured || !taken_) {
    for (MapCopy* copy : {&bools_, &values_}) {
      copy->index.clear();
      for (std::size_t slot = 0; slot < copy->slots.size(); ++slot) {
        if (copy->slots[slot].occupied) {
          copy->index.insert_or_assign(copy->slots[slot].key, static_cast<int>(slot));
        }
      }
    }
  }
  taken_ = true;
  unresolved_.clear();
  pass_.reset();
}

Setter FlagCopy::SetterOf(std::u16string_view key) const {
  const auto written = unresolved_.find(key);
  return written == unresolved_.end() ? Setter::kNone : written->second;
}

void FlagCopy::Report(const Pass& pass, std::u16string_view key, std::optional<int32_t> old,
                      std::optional<int32_t> now, std::vector<FlagSet>& changes) const {
  if (!pass.report) return;
  changes.push_back(
      {.name = ue::ToUtf8(key), .map = pass.map, .old = old, .now = now, .setter = SetterOf(key)});
}

}  // namespace cvap::cv
