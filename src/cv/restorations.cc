// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/restorations.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/events.h"
#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "cv/modules.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

namespace cvap::cv {

namespace {

struct RestorationTypes {
  ue::Declarations group{"restorations"};

  // The native lookup called by the restoration widget (research/restorations.md).
  struct BCRestorationUIComponent : ue::Bind {
    explicit BCRestorationUIComponent(ue::Declarations& g) : Bind(g, "BCRestorationUIComponent") {}
    ue::MemberFunction<ue::FName(ue::Object)> get_memory_residue_name{
        *this, "GetMemoryResidueName", {"Vestige"}};
  } component{group};
};

RestorationTypes& Types() {
  static auto& types = *new RestorationTypes;
  return types;
}

struct Lookup {
  memory::Address article = 0;
  int slot = 0;
  ue::FName memory;
  bool gained = false;
};

struct Batch {
  std::array<Lookup, 32> lookups{};
  std::size_t size = 0;
  uint64_t tick = 0;
};

// Only the game thread touches these, including while an old detour finishes on unload.
constinit thread_local Batch recorded;
constinit thread_local int dropped = 0;

struct RestorationObservations {
  std::unordered_map<uint64_t, std::vector<FlagSet>> flags;
  uint64_t save = 0;
};

RestorationObservations& Observations() {
  static auto& observations = *new RestorationObservations;
  return observations;
}

void RecordLookup(ue::FName memory, ue::Object /*component*/, ue::Object article) {
  if (!article || !ue::IsGameThread()) return;
  if (recorded.size == recorded.lookups.size()) {
    ++dropped;
    return;
  }
  recorded.lookups.at(recorded.size++) = {
      .article = article.Address(), .slot = ue::ObjectIndex(article), .memory = memory};
  recorded.tick = ue::TickCount();
}

using LookupHook =
    ue::NativeHook<decltype(RestorationTypes::BCRestorationUIComponent::get_memory_residue_name),
                   &RecordLookup>;

void ObserveFlags(ue::GameThread /*game_thread*/, const Event& event) {
  auto& observations = Observations();
  if (std::holds_alternative<SaveLoaded>(event.data) ||
      std::holds_alternative<SaveUnloaded>(event.data) ||
      std::holds_alternative<NewGame>(event.data)) {
    ++observations.save;
    return;
  }
  const auto* flag = std::get_if<FlagSet>(&event.data);
  if (flag == nullptr) return;
  const auto entry = observations.flags.find(event.tick);
  if (entry != observations.flags.end()) {
    entry->second.push_back(*flag);
  } else if (event.tick == ue::TickCount()) {
    // A table pass can report before a repair later in this engine tick.
    observations.flags[event.tick].push_back(*flag);
  }
}

[[nodiscard]] Result<void> EmitRestoration(ue::GameThread game_thread, uint64_t tick,
                                           const Lookup& lookup,
                                           const std::vector<FlagSet>& flags) {
  const auto article = ue::StillAt(game_thread, lookup.slot, ue::Object(lookup.article));
  if (!article) return Fail("the restored article was gone before its job ran");

  const std::string memory = lookup.memory.Text();
  const std::string_view row = std::string_view(memory).substr(0, memory.find('.'));
  constexpr std::string_view kMemoryPrefix = "Memory_";  // research/restorations.md
  const bool has_row = row.starts_with(kMemoryPrefix);
  Emit(game_thread,
       {.tick = tick,
        .data = VestigeRestored{
            .article = ue::ObjectName(article),
            .article_path = ue::Path(article),
            .count = 1,
            .article_flag = ArticleFlag(game_thread, article),
            .memory = memory,
            .memory_row = has_row ? std::string(row) : std::string{},
            .symbol = has_row ? std::string(row.substr(kMemoryPrefix.size())) : std::string{},
            .flags = flags}});
  return {};
}

}  // namespace

ue::Declarations& RestorationDeclarations() { return Types().group; }

Result<void> InstallRestorationHooks(const gml::mod::Host& host) {
  const auto hooked = LookupHook::Install(host, Types().component.get_memory_residue_name);
  if (!hooked) return std::unexpected(hooked.error());
  Subscribe(&ObserveFlags);
  host.Info("restorations: hooked GetMemoryResidueName at {:016X}", *hooked);
  return {};
}

void MatchRestorationGain(uint64_t tick, memory::Address article, int32_t count) {
  if (recorded.size == 0 || recorded.tick != tick || count != 1) return;
  // The Blueprint can look up the name twice. The one matching gain elects the first lookup.
  const auto lookups = std::span(recorded.lookups).first(recorded.size);
  const auto found = std::ranges::find(lookups, article, &Lookup::article);
  if (found != lookups.end()) found->gained = true;
}

static ue::Step ReadRestorations(ue::GameThread game_thread, const Batch& batch, uint64_t save,
                                 std::size_t& next) {
  auto& observations = Observations();
  if (save != observations.save) {
    observations.flags.erase(batch.tick);
    return ue::Step::kDone;
  }
  if (ProgressWritesPending(game_thread)) return ue::Step::kMore;

  const auto done = EmitRestoration(game_thread, batch.tick, batch.lookups.at(next++),
                                    observations.flags.at(batch.tick));
  if (!done) gml::mod::CurrentHost().Error("restorations: {}", done.error().message);
  if (next < batch.size) return ue::Step::kMore;
  observations.flags.erase(batch.tick);
  return ue::Step::kDone;
}

static void DiscardUnmatchedFlags() {
  const auto tick = ue::TickCount();
  if (tick == 0) return;
  auto unused = Observations().flags.extract(tick - 1);
  if (unused.empty() || unused.mapped().empty()) return;

  // Discard a table pass's strings through the queue so the tick has bounded work.
  const auto queued = ue::QueueOnGameThread(
      "restorations: discard flags",
      [flags = std::move(unused.mapped())](ue::GameThread /*game_thread*/) mutable {
        flags.pop_back();
        return flags.empty() ? ue::Step::kDone : ue::Step::kMore;
      });
  if (!queued) return;  // the queue is closing
}

void OnRestorationTick(ue::GameThread game_thread) {
  game_thread.Check();
  if (LookupHook::Target() == 0) return;
  if (dropped != 0) {
    gml::mod::CurrentHost().Error("restorations: dropped {} memory lookups",
                                  std::exchange(dropped, 0));
  }
  const auto lookups = std::span(recorded.lookups).first(std::exchange(recorded.size, 0));
  const auto unmatched =
      std::ranges::remove_if(lookups, [](const Lookup& lookup) { return !lookup.gained; });
  const auto size = static_cast<std::size_t>(unmatched.begin() - lookups.begin());
  if (size == 0) {
    DiscardUnmatchedFlags();
    return;
  }

  auto& observations = Observations();
  const Batch batch{.lookups = recorded.lookups, .size = size, .tick = recorded.tick};
  observations.flags.try_emplace(batch.tick);
  if (!ue::QueueOnGameThread(
          "restorations: VestigeRestored",
          [batch, save = observations.save, next = std::size_t{0}](ue::GameThread thread) mutable {
            return ReadRestorations(thread, batch, save, next);
          })) {
    observations.flags.erase(batch.tick);
  }
}

void ForgetRestorationHooks() {
  Unsubscribe(&ObserveFlags);
  Observations() = {};  // the game-thread queue has stopped
  LookupHook::Forget();
}

#ifdef CVAP_DEV
memory::Address RestorationLookupImplementation() { return LookupHook::Target(); }

Result<void> CallRestorationLookupIdle(ue::GameThread game_thread, int calls) {
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return ready;
  const ue::Object component = types.component.DefaultObject();
  if (!component) return Fail("no restoration UI component default object");
  const auto before = LookupHook::ObserverTime().Peek().count;
  for (int i = 0; i < calls; ++i) {
    const ue::FName name = types.component.get_memory_residue_name.Call(game_thread, component, {});
    if (name != ue::FName{}) {
      return Fail("the idle memory lookup did not return None");
    }
  }
  const auto seen = LookupHook::ObserverTime().Peek().count - before;
  if (std::cmp_not_equal(seen, calls)) {
    return Fail("idle calls did not reach the memory lookup hook");
  }
  return {};
}
#endif

}  // namespace cvap::cv
