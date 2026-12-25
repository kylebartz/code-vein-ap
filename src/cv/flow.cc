// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/flow.h"

#ifdef CVAP_DEV
#include <expected>
#endif
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/error.h"
#include "base/memory.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

namespace {

// The states as the game names them (research/engine.md, "The progress flags: setters and loads").
constexpr std::string_view kField = "FieldAsHost";
constexpr std::string_view kTitle = "Title";
constexpr std::string_view kAvatarCreation = "AvatarCreation";
constexpr std::string_view kBetween = "None";

// Made on first use and never destroyed (ue/declare.h).
struct FlowTypes {
  ue::Declarations group{"flow"};

  struct AppGameInstance : ue::Bind {
    explicit AppGameInstance(ue::Declarations& g) : Bind(g, "AppGameInstance") {}
    ue::Field<ue::Object> flow_manager{*this, "FlowManager"};
  } instance{group};

  struct AppFlowManager : ue::Bind {
    explicit AppFlowManager(ue::Declarations& g) : Bind(g, "AppFlowManager") {}
    ue::Field<ue::FName> current_flow_state{*this, "CurrentFlowState"};
    ue::Field<ue::Object> active_transition{*this, "ActiveTransition"};
  } manager{group};
};

#ifdef CVAP_DEV
struct OnlineTypes {
  ue::Declarations group{"online"};

  // The game's Blueprint-visible online-mode query (Dumper-7 SDK, Extensions).
  struct AppOnlineWrapper : ue::Bind {
    explicit AppOnlineWrapper(ue::Declarations& g) : Bind(g, "AppOnlineWrapper") {}
    ue::StaticFunction<bool(ue::Object)> is_online{*this, "BPIsOnlineMode", {"WorldContextObject"}};
  } online{group};
};

OnlineTypes& Online() {
  static auto& types = *new OnlineTypes;
  return types;
}
#endif

FlowTypes& Types() {
  static auto& types = *new FlowTypes;
  return types;
}

// The game thread's: what the last tick read, and the watch.
struct Seen {
  ue::FName state;
  memory::Address transition = 0;
  bool read = false;  // anything yet, this load of the DLL
  FlowWatch watch;
};
Seen& Last() {
  static auto& seen = *new Seen;
  return seen;
}

}  // namespace

ue::Declarations& FlowDeclarations() { return Types().group; }

std::optional<FlowChange> FlowWatch::See(std::string_view state, std::string_view transition) {
  if (!transition.empty() || state == kBetween) {
    if (!transition.empty()) via_ = transition;
    moved_ = true;
    in_field_ = false;
    return std::nullopt;
  }

  const bool moved = std::exchange(moved_, false);
  FlowChange change{
      .state = std::string(state), .via = std::exchange(via_, {}), .event = std::nullopt};
  in_field_ = state == kField;
  if (state == settled_) {  // back where it was, through a transition
    if (!moved) return std::nullopt;
    change.copy = in_field_ ? CopyAction::kCompare : CopyAction::kKeep;
    return change;
  }

  const std::string before = std::exchange(settled_, std::string(state));
  if (state == kField) {
    if (before == kTitle || (before.empty() && moved)) {  // a load (the first tick comes in one)
      change.event = SaveLoaded{.via = change.via};
      change.copy = CopyAction::kRetake;
    } else if (before.empty() || before == kAvatarCreation) {  // a hot reload; a new game's world
      change.copy = CopyAction::kRetake;
    } else {  // from a state not studied: report what changed meanwhile
      change.copy = CopyAction::kCompare;
    }
  } else if (state == kTitle) {
    if (before == kField) change.event = SaveUnloaded{.via = change.via};
    change.copy = CopyAction::kDrop;
  } else if (state == kAvatarCreation) {
    change.event = NewGame{};
    change.copy = CopyAction::kDrop;
  }
  return change;
}

std::optional<FlowChange> WatchFlow(ue::GameThread game_thread) {
  const FlowTypes& types = Types();
  if (!types.group.Ready()) return std::nullopt;  // the first tick logged why
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance || !*instance) return std::nullopt;

  const ue::Object manager = types.instance.flow_manager.Read(*instance);
  const ue::FName state = manager ? types.manager.current_flow_state.Read(manager) : ue::FName{};
  const ue::Object transition =
      manager ? types.manager.active_transition.Read(manager) : ue::Object();

  Seen& last = Last();
  if (last.read && state == last.state && transition.Address() == last.transition) {
    return std::nullopt;
  }
  last.read = true;
  last.state = state;
  last.transition = transition.Address();
  // An FName of index 0 is None: also what a missing manager reads as.
  return last.watch.See(state.Text(), transition ? ue::ObjectName(transition) : std::string());
}

bool InField(ue::GameThread game_thread) {
  game_thread.Check();
  return Last().watch.InField();
}

#ifdef CVAP_DEV
ue::Declarations& OnlineDeclarations() { return Online().group; }

Result<void> RequireOfflineField(ue::GameThread game_thread) {
  const OnlineTypes& types = Online();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  if (!InField(game_thread)) return Fail("load an offline save first");
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance || types.online.is_online.Call(game_thread, *instance)) {
    return Fail("load an offline save first");
  }
  return {};
}
#endif

}  // namespace cvap::cv
