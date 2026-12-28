// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/flow.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

template <>
struct cvap::ue::GameEnum<cvap::cv::RescueSignalState> {
  using State = cv::RescueSignalState;
  static constexpr auto kName = "ERescueSignalState";
  static constexpr std::array kValues{
      ue::EnumValueName{State::kIdle, "Idle"},
      ue::EnumValueName{State::kSendingRescueSignal, "SendingRescueSignal"},
      ue::EnumValueName{State::kReceivingRescueSignal, "ReceivingRescueSignal"},
      ue::EnumValueName{State::kCooperativeMode, "CooperativeMode"},
      ue::EnumValueName{State::kEndOfCooperativeMode, "EndOfCooperativeMode"}};
};

namespace cvap::cv {

namespace {

// The states as the game names them (research/engine.md, "The progress flags: setters and loads").
constexpr std::string_view kField = "FieldAsHost";
constexpr std::string_view kTitle = "Title";
constexpr std::string_view kAvatarCreation = "AvatarCreation";
constexpr std::string_view kBetween = "None";
// MainGame holds this transition until the first character save succeeds (research/save.md).
constexpr std::string_view kNewGameSaved = "StartGameWithNewlySavedata";
// Continue and Load use this transition after the title screen (research/engine.md).
constexpr std::string_view kLoadFromTitle = "ToFieldAsHost_FromTitle_ViaDecidedSavedataToLoad";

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

  struct AppFlowTransition : ue::Bind {
    explicit AppFlowTransition(ue::Declarations& g) : Bind(g, "AppFlowTransition") {}
    // MainGame passes a transition event independently of the object name (research/save.md).
    ue::MemberFunction<ue::FName()> get_transition_event{*this, "GetTransitionEvent", {}};
  } transition{group};
};

struct OnlineTypes {
  ue::Declarations group{"online"};

  // The game's Blueprint-visible online-mode query (Dumper-7 SDK, Extensions).
  struct AppOnlineWrapper : ue::Bind {
    explicit AppOnlineWrapper(ue::Declarations& g) : Bind(g, "AppOnlineWrapper") {}
    ue::StaticFunction<bool(ue::Object)> is_online{*this, "BPIsOnlineMode", {"WorldContextObject"}};
  } online{group};
};

// Its own group, so that the network mode's query keeps working if these fail to resolve.
struct SessionTypes {
  ue::Declarations group{"session"};

  // Static Blueprint-visible queries on the online wrapper and its session manager (Dumper-7
  // SDK, Extensions; research/engine.md, "Network mode and sessions").
  struct AppOnlineWrapper : ue::Bind {
    explicit AppOnlineWrapper(ue::Declarations& g) : Bind(g, "AppOnlineWrapper") {}
    ue::StaticFunction<bool(ue::Object)> multiplay{
        *this, "IsOnlineMultiplay", {"WorldContextObject"}};
    ue::StaticFunction<int32_t(ue::Object)> other_players{
        *this, "GetOnlineOtherPlayerNum", {"WorldContextObject"}};
  } wrapper{group};

  struct AppSessionManager : ue::Bind {
    explicit AppSessionManager(ue::Declarations& g) : Bind(g, "AppSessionManager") {}
    ue::StaticFunction<RescueSignalState(ue::Object)> rescue{
        *this, "GetRescueSignalState", {"WorldContextObject"}};
  } manager{group};
};

SessionTypes& Session() {
  static auto& types = *new SessionTypes;
  return types;
}

OnlineTypes& Online() {
  static auto& types = *new OnlineTypes;
  return types;
}

FlowTypes& Types() {
  static auto& types = *new FlowTypes;
  return types;
}

struct FlowState {
  ue::FName name;
  ue::Object transition;
};

FlowState ReadFlow(ue::Object instance) {
  const FlowTypes& types = Types();
  const ue::Object manager = types.instance.flow_manager.Read(instance);
  if (!manager) return {};
  return {.name = types.manager.current_flow_state.Read(manager),
          .transition = types.manager.active_transition.Read(manager)};
}

[[nodiscard]] Result<bool> IsHostField(ue::Object instance) {
  if (const auto ready = Types().group.Ready(); !ready) return std::unexpected(ready.error());
  if (!instance) return false;
  const auto [name, transition] = ReadFlow(instance);
  return !transition && name.Text() == kField;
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

std::optional<FlowChange> FlowWatch::See(std::string_view state, std::string_view transition,
                                         std::string_view event) {
  if (!transition.empty() || state == kBetween) {
    if (!transition.empty()) {
      via_ = transition;
      new_game_transition_ = event == kNewGameSaved;
    }
    moved_ = true;
    in_field_ = false;
    return std::nullopt;
  }

  const bool moved = std::exchange(moved_, false);
  const bool new_game_transition = std::exchange(new_game_transition_, false);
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
      change.event = SaveLoaded{.via = change.via, .from_title = change.via == kLoadFromTitle};
      change.copy = CopyAction::kRetake;
    } else if (before.empty() || before == kAvatarCreation) {  // a hot reload; a new game's world
      if (before == kAvatarCreation && new_game_transition) change.event = NewGameSaved{};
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

bool FlowWatch::AtTitle() const { return !moved_ && settled_ == kTitle; }

std::optional<FlowChange> WatchFlow(ue::GameThread game_thread) {
  const FlowTypes& types = Types();
  if (!types.group.Ready()) return std::nullopt;  // the first tick logged why
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance || !*instance) return std::nullopt;

  const auto [state, transition] = ReadFlow(*instance);

  Seen& last = Last();
  if (last.read && state == last.state && transition.Address() == last.transition) {
    return std::nullopt;
  }
  last.read = true;
  last.state = state;
  last.transition = transition.Address();
  // An FName of index 0 is None: also what a missing manager reads as.
  if (!transition) return last.watch.See(state.Text(), {});
  const auto event = types.transition.Is(transition)
                         ? types.transition.get_transition_event.Call(game_thread, transition)
                         : ue::FName{};
  return last.watch.See(state.Text(), ue::ObjectName(transition), event.Text());
}

bool InField(ue::GameThread game_thread) {
  game_thread.Check();
  return Last().watch.InField();
}

bool AtTitle(ue::GameThread game_thread) {
  game_thread.Check();
  return Last().watch.AtTitle();
}

Result<bool> InFieldNow(ue::GameThread game_thread) {
  const auto instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  return IsHostField(*instance);
}

ue::Declarations& OnlineDeclarations() { return Online().group; }

Result<bool> IsOffline(ue::GameThread game_thread) {
  const OnlineTypes& types = Online();
  const auto ready = types.group.Ready();
  if (!ready) return std::unexpected(ready.error());
  const auto instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  return *instance && !types.online.is_online.Call(game_thread, *instance);
}

ue::Declarations& SessionDeclarations() { return Session().group; }

// What each guard says when the game isn't Offline: the player chose Online at the title.
constexpr std::string_view kOnlineMode =
    "the game is in Online mode: return to the title, choose Offline";

Result<void> CheckSession(const SessionReading& session) {
  if (session.online) return Fail(std::string(kOnlineMode));
  switch (session.rescue) {
    case RescueSignalState::kIdle:
      break;
    case RescueSignalState::kSendingRescueSignal:
      return Fail("a rescue signal is being sent: cancel it to resume Archipelago");
    case RescueSignalState::kReceivingRescueSignal:
      return Fail("rescue signals are being received: stop receiving them to resume Archipelago");
    case RescueSignalState::kCooperativeMode:
    case RescueSignalState::kEndOfCooperativeMode:
      return Fail("a co-op session is active: Archipelago resumes once it has ended");
    default:
      return Fail(std::format("the game's rescue signal state {} is unknown to the mod",
                              static_cast<int>(session.rescue)));
  }
  if (session.multiplay || session.other_players != 0) {
    return Fail("another player is in the session: Archipelago resumes once they have left");
  }
  return {};
}

namespace {

// The game instance, required to exist.
[[nodiscard]] Result<ue::Object> LiveInstance(ue::GameThread game_thread) {
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return Fail("the game instance is gone");
  return *instance;
}

// Requires the settled host field: the part every field guard shares.
[[nodiscard]] Result<void> RequireHostField(ue::Object instance) {
  const auto field = IsHostField(instance);
  if (!field) return std::unexpected(field.error());
  if (!*field) return Fail("load an offline save first");
  return {};
}

// The four queries' cost, listed by `perf` (docs/standards/performance.md); a reading is four
// ProcessEvent calls.
timing::Timing session_read_time{std::chrono::microseconds(20)};

#ifdef CVAP_DEV
// Development builds only: a refusal the tester asked for (`session-refuse`), never a reading.
// Game thread only; made again, off, on each load of the DLL, and reset by cv::Stop.
bool synthetic_refusal = false;
#endif

// Reads the network mode and the session once each, through their resolved queries.
[[nodiscard]] Result<SessionReading> ReadSessionOf(ue::GameThread game_thread,
                                                   ue::Object instance) {
  const OnlineTypes& online = Online();
  if (const Result<void> ready = online.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  const SessionTypes& types = Session();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  static const bool kRegistered = [] {
    timing::Register("session read", &session_read_time);
    return true;
  }();
  (void)kRegistered;
  const timing::Scope measured(session_read_time);
  return SessionReading{
      .online = online.online.is_online.Call(game_thread, instance),
      .rescue = types.manager.rescue.Call(game_thread, instance),
      .multiplay = types.wrapper.multiplay.Call(game_thread, instance),
      .other_players = types.wrapper.other_players.Call(game_thread, instance),
  };
}

// The real reading decides first; a synthetic refusal can only add a refusal after it.
[[nodiscard]] Result<void> CheckSessionOf(ue::GameThread game_thread, ue::Object instance) {
  const Result<SessionReading> reading = ReadSessionOf(game_thread, instance);
  if (!reading) return std::unexpected(reading.error());
  if (const Result<void> real = CheckSession(*reading); !real) return real;
#ifdef CVAP_DEV
  if (synthetic_refusal) {
    return Fail("synthetic refusal (development `session-refuse`): the real session reads quiet");
  }
#endif
  return {};
}

}  // namespace

Result<SessionReading> ReadSession(ue::GameThread game_thread) {
  return LiveInstance(game_thread).and_then([&](ue::Object instance) {
    return ReadSessionOf(game_thread, instance);
  });
}

#ifdef CVAP_DEV
void SetSyntheticRefusal(ue::GameThread game_thread, bool refuse) {
  game_thread.Check();
  synthetic_refusal = refuse;
}

bool SyntheticRefusal(ue::GameThread game_thread) {
  game_thread.Check();
  return synthetic_refusal;
}

void ForgetSyntheticRefusal() { synthetic_refusal = false; }
#endif

Result<void> RequireQuietSession(ue::GameThread game_thread) {
  return LiveInstance(game_thread).and_then([&](ue::Object instance) {
    return CheckSessionOf(game_thread, instance);
  });
}

Result<void> RequireOfflineHostField(ue::GameThread game_thread) {
  const OnlineTypes& online = Online();
  if (const Result<void> ready = online.group.Ready(); !ready) return ready;
  const Result<ue::Object> instance = LiveInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (const Result<void> field = RequireHostField(*instance); !field) return field;
  if (online.online.is_online.Call(game_thread, *instance)) return Fail(std::string(kOnlineMode));
  return {};
}

Result<void> RequireOfflineField(ue::GameThread game_thread) {
  const Result<ue::Object> instance = LiveInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (const Result<void> field = RequireHostField(*instance); !field) return field;
  return CheckSessionOf(game_thread, *instance);
}

}  // namespace cvap::cv
