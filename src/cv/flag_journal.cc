// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/flag_journal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "cv/events.h"
#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "ue/containers.h"
#include "ue/game_thread.h"

namespace cvap::cv {

namespace {

void AddChanges(uint64_t tick, std::vector<FlagSet>& changes, std::vector<Event>& events) {
  for (FlagSet& change : changes) events.push_back({.tick = tick, .data = std::move(change)});
  changes.clear();
}

}  // namespace

FlagJournal::FlagJournal() {
  pending_.reserve(kMaxPending);
  batch_.reserve(kMaxPending);
}

void FlagJournal::Record(ue::FString symbol, FlagMap map, Setter setter, uint64_t tick) {
  const std::scoped_lock lock(mutex_);
  if (pending_.size() >= kMaxPending) {
    ++dropped_;
    return;
  }
  RecordedWrite& write = pending_.emplace_back();
  write.length = symbol.Copy(write.symbol);
  write.map = map;
  write.setter = setter;
  write.tick = tick;
  ++recorded_;
}

FlagJournal::Jobs FlagJournal::OnTick(const std::optional<FlowChange>& change, bool in_field,
                                      uint64_t tick) {
  if (change) Apply(change->copy);
  if (in_field && copy_.Taken() && !copy_.Passing() && tick - last_pass_ >= kTicksBetweenPasses) {
    copy_.StartPass(true);
  }

  bool recorded = false;
  {
    const std::scoped_lock lock(mutex_);
    recorded = !pending_.empty();  // a write is dropped only when some are pending
  }
  const Jobs wanted{.writes = !queued_.writes && recorded,
                    .pass = !queued_.pass && copy_.Passing()};
  queued_.writes = queued_.writes || wanted.writes;
  queued_.pass = queued_.pass || wanted.pass;
  return wanted;
}

void FlagJournal::Apply(CopyAction action) {
  switch (action) {
    case CopyAction::kKeep:
      break;
    case CopyAction::kDrop:
      copy_.Drop();
      break;
    case CopyAction::kRetake:
      copy_.Drop();
      copy_.StartPass(false);
      break;
    case CopyAction::kCompare:  // reports only against a copy: else takes one
      copy_.StartPass(copy_.Taken());
      break;
  }
}

bool FlagJournal::TakeBatch() {
  batch_.clear();
  next_ = 0;
  const std::scoped_lock lock(mutex_);
  std::swap(batch_, pending_);  // both keep their reserved buffers
  seen_.recorded = recorded_;
  seen_.dropped = dropped_;
  return !batch_.empty();
}

ue::Step FlagJournal::CompareWrites(const std::optional<ProgressMaps>& maps, bool in_field,
                                    std::vector<Event>& events) {
  if (CompareSome(maps, in_field, events)) return ue::Step::kMore;
  queued_.writes = false;
  return ue::Step::kDone;
}

bool FlagJournal::CompareSome(const std::optional<ProgressMaps>& maps, bool in_field,
                              std::vector<Event>& events) {
  if (next_ >= batch_.size()) {
    const int64_t dropped_before = seen_.dropped;
    const bool more = TakeBatch();
    // What a dropped write changed, a pass finds (against a copy: else one is being taken).
    if (seen_.dropped != dropped_before && copy_.Taken()) copy_.StartPass(true);
    if (!more) return false;
  }

  if (!maps || !in_field || !copy_.Taken()) {  // a load or a new game replaces the table
    seen_.outside += static_cast<int64_t>(batch_.size() - next_);
    next_ = batch_.size();
    return true;
  }
  Compare(*maps, events);
  return true;
}

void FlagJournal::Compare(const ProgressMaps& maps, std::vector<Event>& events) {
  struct Unchanged {
    int count = 0;
    uint64_t tick = 0;  // the first's
  };
  std::array<Unchanged, 3> unchanged{};  // by Setter
  std::vector<FlagSet> changes;
  const std::size_t end = std::min(batch_.size(), next_ + kWritesPerStep);
  for (; next_ < end; ++next_) {
    const RecordedWrite& write = batch_[next_];
    if (std::cmp_greater(write.length, kSymbolChars)) {  // cut: the pass compares it
      ++seen_.unknown;
      copy_.StartPass(true);
      continue;
    }
    const FlagCopy::Write compared{
        .symbol = std::u16string_view(write.symbol.data(), static_cast<std::size_t>(write.length)),
        .map = write.map,
        .setter = write.setter};
    switch (copy_.Compare(maps, compared, changes)) {
      case FlagCopy::Compared::kChanged:
        ++seen_.changed;
        AddChanges(write.tick, changes, events);
        break;
      case FlagCopy::Compared::kUnchanged: {
        ++seen_.unchanged;
        Unchanged& counted = unchanged.at(static_cast<std::size_t>(write.setter));
        if (counted.count++ == 0) counted.tick = write.tick;
        break;
      }
      case FlagCopy::Compared::kUnknown:
        ++seen_.unknown;
        copy_.StartPass(true);
        break;
    }
  }
  for (std::size_t setter = 0; setter < unchanged.size(); ++setter) {
    if (unchanged.at(setter).count == 0) continue;
    events.push_back({.tick = unchanged.at(setter).tick,
                      .data = FlagWritesUnchanged{.count = unchanged.at(setter).count,
                                                  .setter = static_cast<Setter>(setter)}});
  }
}

ue::Step FlagJournal::PassStep(const std::optional<ProgressMaps>& maps, bool in_field,
                               uint64_t tick, std::vector<Event>& events) {
  // The writes all run on the game thread (research/engine.md, "The progress flags: setters and
  // loads"), so none is recorded during the step: once they are compared, the slots come.
  if (CompareSome(maps, in_field, events)) return ue::Step::kMore;
  if (!copy_.Passing() || !maps) {
    if (copy_.Passing()) copy_.Drop();  // no table: nothing to copy
    queued_.pass = false;
    return ue::Step::kDone;
  }

  std::vector<FlagSet> changes;
  const bool done = copy_.PassStep(*maps, kSlotsPerStep, changes);
  seen_.found += static_cast<int64_t>(changes.size());
  AddChanges(tick, changes, events);
  if (!done) return ue::Step::kMore;
  ++seen_.passes;
  last_pass_ = tick;
  queued_.pass = false;
  return ue::Step::kDone;
}

FlagWrites FlagJournal::Seen() {
  FlagWrites seen = seen_;
  {
    const std::scoped_lock lock(mutex_);
    seen.recorded = recorded_;
    seen.dropped = dropped_;
  }
  seen.taken = copy_.Taken();
  seen.bools = copy_.Size(FlagMap::kBool);
  seen.values = copy_.Size(FlagMap::kValue);
  return seen;
}

}  // namespace cvap::cv
