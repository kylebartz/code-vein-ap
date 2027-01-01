// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/title_probe.h"

#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "gml/mod.h"

#include "base/error.h"
#include "cv/flow.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "cv/ui.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

void TitleProbe::Arm(uint64_t tick) {
  armed_ = true;
  pending_ = false;
  ++token_;
  armed_at_ = tick;
  end_ = End::kNone;
  visits_ = 0;
  in_visit_ = false;
  reported_ = false;
  menu_ = 0;
  last_menu_ = 0;
}

void TitleProbe::Finish(End end) {
  if (!armed_) return;
  armed_ = false;
  pending_ = false;
  ++token_;
  end_ = end;
}

std::optional<uint64_t> TitleProbe::Tick(bool at_title, uint64_t tick) {
  if (!armed_) return std::nullopt;
  if (!at_title) {
    Finish(End::kDeparted);
    return std::nullopt;
  }
  if (tick - armed_at_ >= kLimitTicks) {
    Finish(End::kExpired);
    return std::nullopt;
  }
  if (pending_) return std::nullopt;
  pending_ = true;
  return token_;
}

TitleProbe::End TitleProbe::TakeEnd() {
  const End end = end_;
  end_ = End::kNone;
  return end;
}

bool TitleProbe::Begin(uint64_t token) {
  if (!armed_ || token != token_) return false;  // its window ended: a new one has its own look
  pending_ = false;
  return true;
}

TitleProbe::Visit TitleProbe::Report(First first, uint64_t tick) {
  reported_ = true;
  return Visit{.number = visits_,
               .same_address = visits_ > 1 && menu_ == last_menu_,
               .replacement = replacement_,
               .first = first,
               .opening_ticks = first == First::kEarly ? tick - first_tick_ : 0};
}

TitleProbe::Seen TitleProbe::See(uint64_t menu, Menu state, uint64_t tick) {
  Seen seen;
  if (!armed_) return seen;
  const bool gone = state == Menu::kAbsent || state == Menu::kClosing;
  // The end of a visit: gone, closing, or another address in its place.
  if (in_visit_ && (gone || menu != menu_)) {
    in_visit_ = false;
    const std::optional<Visit> ended =
        reported_ ? std::nullopt : std::optional(Report(First::kUnknown, tick));
    seen.ended = ended;
    seen.ended_by_replacement = menu != 0 && menu != menu_;  // closing or not
    if (visits_ >= kMaxVisits) Finish(End::kVisits);
    if (gone || !armed_) return seen;
    replacement_ = true;  // and this reading begins the replacement's visit below
  } else if (!in_visit_) {
    replacement_ = false;
  }
  if (!in_visit_) {
    if (gone) return seen;
    in_visit_ = true;
    reported_ = false;
    ++visits_;
    last_menu_ = visits_ > 1 ? menu_ : 0;
    menu_ = menu;
    first_tick_ = tick;
    if (state == Menu::kOpen) seen.visit = Report(First::kLate, tick);
    if (state == Menu::kUnknown) seen.visit = Report(First::kUnknown, tick);
    seen.sample_pieces = state == Menu::kOpening;  // early once it reads open
    seen.sample_visit = seen.sample_pieces ? visits_ : 0;
    seen.details = seen.visit && seen.visit->first != First::kUnknown;
    return seen;
  }
  if (reported_) return seen;
  if (state == Menu::kOpen) seen.visit = Report(First::kEarly, tick);
  if (state == Menu::kUnknown) seen.visit = Report(First::kUnknown, tick);
  seen.details = seen.visit && seen.visit->first != First::kUnknown;
  return seen;  // else still opening
}

void TitleProbe::Stop() { Finish(End::kStopped); }

namespace {

// The choice menu as WDT_TitleIdleMenu_C and OnEulaConfirm open it, and its two pieces by the
// names MenuBase:GetPieceByName is given; each piece's Type must then read the same, since what
// that lookup matches on is unverified (cooked bytecode, Steam 1.53.93354; research/engine.md).
constexpr std::u16string_view kTopMenu = u"TitleTopMenu";
constexpr std::string_view kTopMenuClass = "WDT_TitleTopMenu_C";
constexpr std::u16string_view kOnline = u"Online";
constexpr std::u16string_view kOffline = u"Offline";
constexpr std::string_view kSetSelectable = "SetSelectable";
constexpr int kMaxSupers =
    16;  // a bound on the piece's class chain (about 6: UMG to the Blueprint)

// Native classes only (Extensions, UMG; Steam 1.53.93354 SDK). Read-only: nothing here changes
// the game.
struct ProbeTypes {
  ue::Declarations group{"title probe"};

  struct MenuBase : ue::Bind {
    explicit MenuBase(ue::Declarations& g) : Bind(g, "MenuBase") {}
    ue::MemberFunction<bool()> is_opening{*this, "IsMenuOpening", {}};
    ue::MemberFunction<bool()> is_open{*this, "IsMenuOpen", {}};
    ue::MemberFunction<bool()> is_closing{*this, "IsMenuClosing", {}};
    ue::MemberFunction<ue::Object()> selected{*this, "GetSelectedMenuPiece", {}};
    ue::MemberFunction<ue::Object(ue::FName)> piece_by_name{*this, "GetPieceByName", {"PieceName"}};
  } menu{group};

  struct MenuPieceBase : ue::Bind {
    explicit MenuPieceBase(ue::Declarations& g) : Bind(g, "MenuPieceBase") {}
    ue::Field<ue::FName> type{*this, "Type"};
  } piece{group};

  struct Widget : ue::Bind {
    explicit Widget(ue::Declarations& g) : Bind(g, "Widget") {}
    ue::Field<SlateVisibility> visibility{*this, "Visibility"};
  } widget{group};

  // Apart, so that its failure leaves the rest: the evidence then says the dispatch is unknown.
  // Declared for its reflection only: the probe never calls it.
  ue::Declarations dispatch_group{"title probe dispatch"};
  struct SelectableInterface : ue::Bind {
    explicit SelectableInterface(ue::Declarations& g) : Bind(g, "SelectableInterface") {}
    ue::MemberFunction<void(bool)> set_selectable{*this, kSetSelectable, {"SelectableFlag"}};
  } selectable{dispatch_group};
};

ProbeTypes& Types() {
  static auto& types = *new ProbeTypes;
  return types;
}

struct Probe {
  TitleProbe watch;
  std::optional<ue::FName> menu_name, online_name, offline_name;
};

Probe& State() {
  static auto& probe = *new Probe;
  return probe;
}

[[nodiscard]] Result<ue::FName> Name(ue::GameThread game_thread, std::optional<ue::FName>& cached,
                                     std::u16string_view text) {
  if (!cached) {
    const Result<ue::FName> name = StringToName(game_thread, text);
    if (!name) return name;
    cached = *name;
  }
  return *cached;
}

// The choice menu the UI manager names now, or an empty handle.
[[nodiscard]] Result<ue::Object> FindMenu(ue::GameThread game_thread) {
  const UiTypes& ui = Ui();
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance || !*instance) return instance;
  const ue::Object manager = ui.ui_helper.get_ui_manager.Call(game_thread, *instance);
  if (!ui.ui_manager.Is(manager)) return ue::Object();
  const Result<ue::FName> name = Name(game_thread, State().menu_name, kTopMenu);
  if (!name) return std::unexpected(name.error());
  const ue::Object menu = ui.ui_manager.get_menu.Call(game_thread, manager, *name);
  return Types().menu.Is(menu) ? menu : ue::Object();
}

// A reading, and for an unknown one why: the only thing logged of an unknown visit.
struct Reading {
  TitleProbe::Menu state = TitleProbe::Menu::kAbsent;
  std::string_view why;
};

[[nodiscard]] Reading ReadMenu(ue::GameThread game_thread, ue::Object menu) {
  if (!menu) return {};
  if (ue::ClassName(menu) != kTopMenuClass) {
    return {.state = TitleProbe::Menu::kUnknown, .why = "another class"};
  }
  const auto& types = Types().menu;
  const bool closing = types.is_closing.Call(game_thread, menu);
  const bool open = types.is_open.Call(game_thread, menu);
  const bool opening = types.is_opening.Call(game_thread, menu);
  if (closing) return {.state = TitleProbe::Menu::kClosing, .why = {}};
  if (open && opening) return {.state = TitleProbe::Menu::kUnknown, .why = "open and opening"};
  if (open) return {.state = TitleProbe::Menu::kOpen, .why = {}};
  if (opening) return {.state = TitleProbe::Menu::kOpening, .why = {}};
  return {};  // closed but still named
}

// "type <Type>, visibility <n>", or why the piece can't be described.
[[nodiscard]] std::string DescribePiece(ue::Object piece) {
  const ProbeTypes& types = Types();
  if (!types.piece.Is(piece)) return "none";
  return std::format("type {}, visibility {}", types.piece.type.Read(piece).Text(),
                     static_cast<int>(types.widget.visibility.Read(piece)));
}

[[nodiscard]] ue::Object Piece(ue::GameThread game_thread, ue::Object menu,
                               std::optional<ue::FName>& cached, std::u16string_view name) {
  const Result<ue::FName> fname = Name(game_thread, cached, name);
  if (!fname) return {};
  const ue::Object piece = Types().menu.piece_by_name.Call(game_thread, menu, *fname);
  if (!Types().piece.Is(piece) ||
      ue::NameIs(Types().piece.type.Read(piece), ue::ToUtf8(name)) != true) {
    return {};  // not the piece of that Type: unverified
  }
  return piece;
}

// SelectableInterface:SetSelectable's UFunction as reflection resolved it, and any function of
// that name on the piece's own class chain: what a call would reach, read, never called.
[[nodiscard]] std::string DescribeDispatch(ue::Object piece) {
  const ProbeTypes& types = Types();
  std::string text;
  if (const Result<void> ready = types.dispatch_group.Ready(); !ready) {
    text = std::format("unknown ({})", ready.error().message);
  } else {
    const ue::FunctionInfo info =
        ue::ReadFunctionInfo(ue::Function(types.selectable.set_selectable.Found().Address()));
    text = std::format("interface flags 0x{:x}, func 0x{:x}, native 0x{:x}", info.flags, info.func,
                       info.native);
  }
  if (!piece) return text + "; overrides unknown (no verified Online piece)";
  std::string overrides;
  ue::Class owner = ue::ClassOf(piece);
  for (int depth = 0; owner && depth < kMaxSupers; ++depth, owner = ue::SuperClass(owner)) {
    for (const ue::Function function : ue::Functions(owner)) {
      if (ue::ObjectName(function) != kSetSelectable) continue;
      const ue::FunctionInfo info = ue::ReadFunctionInfo(function);
      overrides += std::format(" {} (flags 0x{:x}, func 0x{:x})", ue::ObjectName(owner), info.flags,
                               info.func);
    }
  }
  return text + "; on the piece's classes:" + (overrides.empty() ? " none" : overrides);
}

[[nodiscard]] std::string_view FirstName(TitleProbe::First first) {
  switch (first) {
    case TitleProbe::First::kEarly:
      return "early (opening, not open, not closing)";
    case TitleProbe::First::kLate:
      return "late (first seen open): not a pass";
    case TitleProbe::First::kUnknown:
      break;
  }
  return "unknown: not a pass";
}

void LogEnd(TitleProbe::End end) {
  std::string_view why;
  switch (end) {
    case TitleProbe::End::kNone:
      return;
    case TitleProbe::End::kDeparted:
      why = "the game left the title";
      break;
    case TitleProbe::End::kExpired:
      why = "its time limit";
      break;
    case TitleProbe::End::kVisits:
      why = "its last visit";
      break;
    case TitleProbe::End::kStopped:
      why = "the mod stopped";
      break;
  }
  gml::mod::CurrentHost().Info("title probe: ended at {}", why);
}

// The pieces as they are now: logged when a visit begins with the menu opening, apart from the
// report at open, so that what existed before OnOpen is told from what exists after it.
void SamplePieces(ue::GameThread game_thread, ue::Object menu, int visit) {
  Probe& probe = State();
  const ue::Object online = Piece(game_thread, menu, probe.online_name, kOnline);
  const ue::Object offline = Piece(game_thread, menu, probe.offline_name, kOffline);
  gml::mod::CurrentHost().Info("title probe: visit {} opening sample: Online: {}; Offline: {}",
                               visit, DescribePiece(online), DescribePiece(offline));
}

void Report(ue::GameThread game_thread, ue::Object menu, const TitleProbe::Visit& visit) {
  Probe& probe = State();
  const ue::Object online = Piece(game_thread, menu, probe.online_name, kOnline);
  const ue::Object offline = Piece(game_thread, menu, probe.offline_name, kOffline);
  const ue::Object selected = Types().menu.selected.Call(game_thread, menu);
  std::string_view selection = "another piece";
  if (!selected) {
    selection = "none";
  } else if (selected == offline) {
    selection = "Offline";
  } else if (selected == online) {
    selection = "Online";
  }
  gml::mod::CurrentHost().Info(
      "title probe: visit {} ({}{}) {}: first seen {}, open after {} ticks; selected {}; "
      "Online: {}; Offline: {}; SetSelectable: {}. Seen opening says nothing of input order "
      "before OnOpen",
      visit.number, visit.same_address ? "same address again" : "new address",
      visit.replacement ? ", a replacement: not a pass" : "", ue::Path(menu),
      FirstName(visit.first), visit.opening_ticks, selection, DescribePiece(online),
      DescribePiece(offline), DescribeDispatch(online));
}

void Look(ue::GameThread game_thread, uint64_t token) {
  Probe& probe = State();
  if (!probe.watch.Begin(token)) return;  // its window ended since it was queued
  const Result<ue::Object> menu = FindMenu(game_thread);
  const Reading reading = menu ? ReadMenu(game_thread, *menu)
                               : Reading{.state = TitleProbe::Menu::kUnknown, .why = "unreadable"};
  const uint64_t address = menu ? menu->Address() : 0;
  const TitleProbe::Seen seen = probe.watch.See(address, reading.state, ue::TickCount());
  auto& host = gml::mod::CurrentHost();
  if (seen.ended) {  // its menu is not the one just read: nothing of it is queried
    host.Info("title probe: visit {}: unknown: {} before it read open", seen.ended->number,
              seen.ended_by_replacement ? "replaced at another address" : "gone or closing");
  }
  if (seen.sample_pieces && menu && *menu) {  // read opening, of the right class
    SamplePieces(game_thread, *menu, seen.sample_visit);
  }
  if (seen.details && menu && *menu) {
    Report(game_thread, *menu, *seen.visit);  // read open, of the right class, this look
  } else if (seen.visit) {
    host.Info("title probe: visit {}: unknown: {}", seen.visit->number,
              menu ? reading.why : std::string_view(menu.error().message));
  }
  LogEnd(probe.watch.TakeEnd());
}

}  // namespace

Result<void> ArmTitleProbe(ue::GameThread game_thread) {
  if (const Result<void> ready = Types().group.Ready(); !ready) return ready;
  if (const Result<void> ready = Ui().group.Ready(); !ready) return ready;
  if (!AtTitle(game_thread)) return Fail("not settled at the title");
  State().watch.Arm(ue::TickCount());
  gml::mod::CurrentHost().Info("title probe: armed for {} engine ticks or {} visits",
                               TitleProbe::kLimitTicks, TitleProbe::kMaxVisits);
  return {};
}

ue::Declarations& TitleProbeDeclarations() { return Types().group; }
ue::Declarations& TitleProbeDispatchDeclarations() { return Types().dispatch_group; }

void OnTitleProbeTick(ue::GameThread game_thread) {
  Probe& probe = State();
  if (!probe.watch.Armed()) return;
  const std::optional<uint64_t> token = probe.watch.Tick(AtTitle(game_thread), ue::TickCount());
  LogEnd(probe.watch.TakeEnd());
  if (!token) return;
  const Result<void> queued =
      ue::QueueOnGameThread("title probe", [token = *token](ue::GameThread thread) {
        Look(thread, token);
        return ue::Step::kDone;
      });
  if (!queued) (void)probe.watch.Begin(*token);  // the queue is closing: release the look
}

void StopTitleProbe() { State().watch.Stop(); }

}  // namespace cvap::cv
