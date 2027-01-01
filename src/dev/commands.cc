// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/commands.h"

#include <windows.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/timing.h"
#include "build/build.h"
#include "cv/approach.h"
#include "cv/button_events.h"
#include "cv/checkpoints.h"
#include "cv/connection_panel.h"
#include "cv/cv.h"
#include "cv/death.h"
#include "cv/display_item.h"
#include "cv/flag_journal.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "cv/instance.h"
#include "cv/inventory.h"
#include "cv/items.h"
#include "cv/partner.h"
#include "cv/pickup_texture.h"
#include "cv/player.h"
#include "cv/positioning.h"
#include "cv/progress.h"
#include "cv/settings_editor.h"
#include "cv/title_probe.h"
#include "dev/game_tests.h"
#include "dev/pickup_preview.h"
#include "dev/registry.h"
#include "ue/declare.h"
#include "ue/dump.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

// static rather than an anonymous namespace: the commands' lambdas go into std::function, whose
// type names end up in the DLL, and anonymous namespaces put a hash of the build folder in them
// (README, "Releases").
namespace cvap::dev {

static Result<void> ShowEngine(const Call& call) {
  const gml::mod::Host& host = call.Host();
  const gml::mod::Reply& reply = call.Reply();

  const build::Build* build = build::Detect();
  const Result<build::Engine> found = build::FindEngine(host);
  const Result<bool> checked = found ? build::CheckEngine(host, *found) : Result<bool>(false);
  if (!found) host.Error("{}", found.error().message);
  if (!checked) host.Error("{}", checked.error().message);

  const char* state = "not all found (see `log`)";
  if (found && checked && *checked) {
    state = "checked against the live engine";
  } else if (found) {
    state = "found, but the live check failed (see `log`)";
  }

  const build::Engine engine = found.value_or(build::Engine{});
  reply.Print(
      "build {}\ngnames {:016X}\nguobjectarray {:016X}\nprocess_event {:016X}\n{}\n{}\n",
      build != nullptr ? build->name : "unknown", engine.gnames, engine.guobjectarray,
      engine.process_event, state,
      ue::Ticked() ? "the engine ticks (game-thread hook in place)" : "no engine tick seen yet");
  return {};
}

static Result<void> ListClasses(const Call& call) {
  std::string lines;
  int classes = 0;
  int skipped = 0;

  const Result<void> ran = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) {
        skipped = ue::ForEachObject(game_thread, [&](ue::Object object) {
          if (ue::IsClass(object)) {
            lines += ue::Path(object);
            lines += '\n';
            ++classes;
          }
          return true;
        });
      },
      std::chrono::seconds(30));
  if (!ran) return ran;

  call.Reply().Print("{} classes; the load guard left out {} objects\n", classes, skipped);
  call.Reply().Text(lines.c_str());
  return {};
}

static Result<void> Dump(const Call& call) {
  std::string text;
  const Result<void> ran =
      ue::RunOnGameThread([&](ue::GameThread game_thread) { text = ue::DumpTypes(game_thread); },
                          std::chrono::seconds(60));
  if (!ran) return ran;
  call.Reply().Text(text.c_str());
  return {};
}

static Result<void> ListTypes(const Call& call) {
  std::string text;
  const Result<void> ran = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) {
        text = ue::DumpDeclarations(game_thread, cv::Declarations());
      },
      std::chrono::seconds(30));
  if (!ran) return ran;
  call.Reply().Text(text.c_str());
  return {};
}

// Whether the partner reading is in the Underground, as the command prints it.
static const char* UndergroundText(std::optional<bool> underground) {
  if (!underground) return "unknown";
  return *underground ? "yes" : "no";
}

// The partner as the mod reads it (cv/partner.h), and the Underground's other partner symbols
// (research/story-order.md, "Partner"), which the mod doesn't use: read-only, for checking the
// option live.
static Result<void> ShowPartner(const Call& call) {
  Result<std::optional<cv::PartnerReading>> reading = std::nullopt;
  std::string actor = "none";
  constexpr std::array kSymbols = {u"e01300", u"e01500", u"e01700", u"e01806"};
  std::array<int, kSymbols.size()> story{};
  Result<void> story_read;
  const Result<void> ran = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) {
        reading = cv::ReadPartner(game_thread);
        if (!reading || !*reading) return;
        if ((*reading)->instance) actor = ue::Path((*reading)->instance);
        const Result<ue::Object> instance = cv::GameInstance(game_thread);
        if (!instance) {
          story_read = std::unexpected(instance.error());
          return;
        }
        for (std::size_t i = 0; i < kSymbols.size(); ++i) {
          const Result<bool> set = cv::CheckProgress(game_thread, *instance, kSymbols.at(i));
          if (!set) {
            story_read = std::unexpected(set.error());
            return;
          }
          story.at(i) = *set ? 1 : 0;
        }
      },
      std::chrono::seconds(30));
  if (!ran) return ran;
  if (!reading) return std::unexpected(reading.error());
  if (!*reading) return Fail("no player character (load a save)");
  if (!story_read) return story_read;

  const cv::PartnerReading& now = **reading;
  constexpr std::array kRoles = {"none", "story", "chosen"};
  const cv::PartnerRole role = cv::ClassifyPartner(now.buddy, now.lane_ended);
  call.Reply().Print(
      "partner {} ({}), actor {}, underground {}, e02100 {} (e01300 {} e01500 {} e01700 {} "
      "e01806 {}), {} SetBuddy call(s) since the hook\n",
      now.buddy, kRoles.at(static_cast<std::size_t>(role)), actor, UndergroundText(now.underground),
      now.lane_ended ? 1 : 0, story[0], story[1], story[2], story[3], cv::PartnerChanges());
  return {};
}

// The player character (cv::Player), and what the death and item hooks have seen since this load
// hooked them.
static Result<void> ShowPlayer(const Call& call) {
  Result<cv::Player> player = cv::Player();
  std::string path;
  const Result<void> ran = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) {
        player = cv::Player::Find(game_thread);
        if (player && *player) path = ue::Path(player->Character());
      },
      std::chrono::seconds(30));
  if (!ran) return ran;
  if (!player) return std::unexpected(player.error());
  if (!*player) return Fail("no player character (load a save)");

  const gml::mod::Reply& reply = call.Reply();
  reply.Print("player {}\n", path);
  const cv::DeathsSeen deaths = cv::SeenDeaths();
  if (deaths.implementation == 0) {
    reply.Print("AIDataManager:OnPlayerDeath's implementation isn't hooked (see `log`)\n");
  } else {
    reply.Print(
        "AIDataManager:OnPlayerDeath's implementation at {:016X}: {} death(s) since the hook\n",
        deaths.implementation, deaths.deaths);
  }
  const cv::GainsSeen gains = cv::SeenGains();
  if (gains.implementation == 0) {
    reply.Print("ItemComponent:RPCServer_GainItem's implementation isn't hooked (see `log`)\n");
  } else {
    reply.Print(
        "ItemComponent:RPCServer_GainItem's implementation at {:016X}: {} item(s) given since "
        "the hook\n",
        gains.implementation, gains.gains);
  }
  return {};
}

// What the flag journal saw since the load (cv/progress.h), and where the flow is.
static Result<void> ShowFlags(const Call& call) {
  cv::FlagWrites seen;
  bool in_field = false;
  const Result<void> ran = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) {
        seen = cv::SeenFlagWrites(game_thread);
        in_field = cv::InField(game_thread);
      },
      std::chrono::seconds(30));
  if (!ran) return ran;

  const gml::mod::Reply& reply = call.Reply();
  if (seen.set_game_progress == 0) {
    reply.Print("the progress hooks aren't installed (see `log`)\n");
    return {};
  }
  reply.Print(
      "SetGameProgress's implementation at {:016X}, SetGameProgressInt's at {:016X}\n"
      "{} write(s) recorded, {} dropped: {} changed, {} unchanged, {} unknown, {} outside the "
      "world or before the copy\n"
      "{} pass(es), which found {} change(s); the copy {} ({} flags, {} values); {}\n",
      seen.set_game_progress, seen.set_game_progress_int, seen.recorded, seen.dropped, seen.changed,
      seen.unchanged, seen.unknown, seen.outside, seen.passes, seen.found,
      seen.taken ? "is taken" : "isn't taken", seen.bools, seen.values,
      in_field ? "in the world" : "not in the world");
  return {};
}

template <typename T, typename Work>
[[nodiscard]] static Result<T> RunCommand(Work work) {
  Result<T> result;
  const Result<void> ran = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) { result = work(game_thread); }, std::chrono::seconds(30));
  if (!ran) return std::unexpected(ran.error());
  return result;
}

[[nodiscard]] static Result<void> Give(const Call& call) {
  const std::string_view path = call.Arguments().Word(0);
  const int count = call.Arguments().Integer(1);
  const auto level =
      call.Arguments().Size() == 3 ? std::optional{call.Arguments().Integer(2)} : std::nullopt;
  const auto given = RunCommand<cv::GrantResult>(
      [&](ue::GameThread game_thread) { return cv::Give(game_thread, path, count, level); });
  if (!given) return std::unexpected(given.error());
  if (given->already_owned) {
    call.Reply().Print("{} already owned\n", path);
  } else {
    call.Reply().Print("{}: added {} of {} ({} sent to storage)\n", path, given->added, count,
                       given->stored);
    if (!given->notice) call.Reply().Print("Pickup notice: {}\n", given->notice.error().message);
  }
  return {};
}

[[nodiscard]] static Result<void> Inventory(const Call& call) {
  const std::string_view path = call.Arguments().Word(0);
  const auto owned = RunCommand<cv::InventoryCount>(
      [&](ue::GameThread game_thread) { return cv::ReadInventory(game_thread, path); });
  if (!owned) return std::unexpected(owned.error());
  call.Reply().Print("{}: {} carried, {} stored\n", path, owned->carried, owned->stored);
  return {};
}

[[nodiscard]] static Result<void> EnsureRegeneration(const Call& call) {
  const auto path = call.Arguments().Word(0);
  const int level = call.Arguments().Integer(1);
  const auto given = RunCommand<cv::GrantResult>(
      [&](ue::GameThread thread) { return cv::EnsureRegeneration(thread, path, level); });
  if (!given) return std::unexpected(given.error());
  if (given->already_owned) {
    call.Reply().Print("Regeneration already at level {} or higher\n", level);
  } else {
    call.Reply().Print("Regeneration: added {} levels toward {}\n", given->added, level);
    if (!given->notice) call.Reply().Print("Pickup notice: {}\n", given->notice.error().message);
  }
  return {};
}

[[nodiscard]] static Result<void> GiveHaze(const Call& call) {
  const int amount = call.Arguments().Integer(0);
  const auto added = RunCommand<int>(
      [&](ue::GameThread game_thread) { return cv::GiveHaze(game_thread, amount); });
  if (!added) return std::unexpected(added.error());
  call.Reply().Print("Haze: added {} of {}\n", *added, amount);
  return {};
}

[[nodiscard]] static Result<void> SetFlag(const Call& call) {
  const std::string_view symbol = call.Arguments().Word(0);
  const bool value = call.Arguments().Integer(1) != 0;
  const Result<void> set = RunCommand<void>(
      [&](ue::GameThread game_thread) { return cv::SetFlag(game_thread, symbol, value); });
  if (!set) return set;
  call.Reply().Print("{} = {}\n", symbol, value);
  return {};
}

[[nodiscard]] static Result<void> ShowFlag(const Call& call) {
  const std::string_view symbol = call.Arguments().Word(0);
  const Result<bool> value = RunCommand<bool>(
      [&](ue::GameThread game_thread) { return cv::CheckFlag(game_thread, symbol); });
  if (!value) return std::unexpected(value.error());
  call.Reply().Print("{} = {}\n", symbol, *value);
  return {};
}

[[nodiscard]] static Result<void> ReloadProgress(const Call& call) {
  const Result<int> reloaded = RunCommand<int>(&cv::ReloadProgress);
  if (!reloaded) return std::unexpected(reloaded.error());
  call.Reply().Print("reload called on {} scenario progress loader(s)\n", *reloaded);
  return {};
}

[[nodiscard]] static Result<void> Teleport(const Call& call) {
  const int field = call.Arguments().Integer(0);
  const int point = call.Arguments().Integer(1);
  const Result<void> requested = RunCommand<void>(
      [&](ue::GameThread game_thread) { return cv::Teleport(game_thread, field, point); });
  if (!requested) return requested;
  call.Reply().Print("requested checkpoint spawn at field {}, point {}\n", field, point);
  return {};
}

static std::string FormatVector(cv::Vector v) {
  return std::format("({:.1f}, {:.1f}, {:.1f})", v.x, v.y, v.z);
}

[[nodiscard]] static Result<void> ShowPosition(const Call& call) {
  const auto position = RunCommand<cv::PlayerPosition>(&cv::ReadPlayerPosition);
  if (!position) return std::unexpected(position.error());
  call.Reply().Print("{} in {}: location {}, yaw {:.1f}\n", position->character, position->world,
                     FormatVector(position->location), position->rotation.yaw);
  return {};
}

// At most this many placements, so the reply stays short.
static constexpr std::size_t kNearestLimit = 10;

[[nodiscard]] static Result<void> ShowNearest(const Call& call) {
  const auto radius = static_cast<float>(call.Arguments().Integer(0));
  const auto nearby = RunCommand<std::vector<cv::Placement>>([&](ue::GameThread game_thread) {
    return cv::NearbyPlacements(game_thread, radius, kNearestLimit);
  });
  if (!nearby) return std::unexpected(nearby.error());
  if (nearby->empty()) call.Reply().Print("no ground item or chest within {:.0f}\n", radius);
  for (const cv::Placement& placement : *nearby) {
    call.Reply().Print("{:7.0f} {} {} at {}: {}\n", placement.distance,
                       placement.kind == cv::PlacementKind::kChest ? "chest " : "ground",
                       placement.key, FormatVector(placement.location),
                       cv::Describe(placement.state));
  }
  return {};
}

[[nodiscard]] static Result<void> Goto(const Call& call) {
  const Result<const cv::ApproachPoint*> point = cv::FindApproachPoint(call.Arguments().Word(0));
  if (!point) return std::unexpected(point.error());
  const auto moved = RunCommand<cv::ApproachResult>(
      [&](ue::GameThread game_thread) { return cv::Approach(game_thread, **point); });
  if (!moved) return std::unexpected(moved.error());
  call.Reply().Print(
      "{}: moved from {} to {} (asked {}); anchor {} at {}; target {} before, {} after\n",
      (*point)->name, FormatVector(moved->before), FormatVector(moved->after),
      FormatVector(moved->destination), moved->anchor, FormatVector(moved->anchor_location),
      cv::Describe(moved->target_before), cv::Describe(moved->target_after));
  return {};
}

[[nodiscard]] static Result<void> AutoStats(const Call& call) {
  const bool enabled = call.Arguments().Integer(0) == 1;
  const auto set = RunCommand<void>(
      [enabled](ue::GameThread thread) { return cv::SetAutomaticStats(thread, enabled); });
  if (!set) return set;
  call.Reply().Print("automatic Stats preview {}\n", enabled ? "on" : "off");
  return {};
}

[[nodiscard]] static Result<void> CheckPickupLabel(const Call& call) {
  const auto checked = RunCommand<void>(&cv::CheckPickupLabel);
  if (!checked) return checked;
  call.Reply().Text("display item label and texture checked\n");
  return {};
}

[[nodiscard]] static Result<void> CheckDisplayItem(const Call& call) {
  const auto checked = RunCommand<void>([](ue::GameThread thread) -> Result<void> {
    if (const auto ready = cv::GrantReady(thread); !ready) return ready;
    const auto instance = cv::GameInstance(thread);
    if (!instance) return std::unexpected(instance.error());
    return cv::CheckDisplayItem(thread, *instance);
  });
  if (!checked) return checked;
  call.Reply().Text("display item construction checked\n");
  return {};
}

// Reads only: no display, grant or reference kept (research/native-ui.md, "A texture package").
[[nodiscard]] static Result<void> CheckPickupTexture(const Call& call) {
  const auto status = RunCommand<cv::PickupTextureStatus>(
      [](ue::GameThread thread) -> Result<cv::PickupTextureStatus> {
        if (const auto ready = cv::GrantReady(thread); !ready) {
          return std::unexpected(ready.error());
        }
        return cv::CheckPickupTexture(thread);
      });
  if (!status) return std::unexpected(status.error());
  const auto lookup = std::chrono::duration_cast<std::chrono::microseconds>(status->lookup).count();
  if (!status->found) {
    call.Reply().Print("pickup texture not found ({} us lookup)\n", lookup);
    return {};
  }
  call.Reply().Print("pickup texture {}x{} checked ({} us lookup)\n", status->width, status->height,
                     lookup);
  return {};
}

// One synchronous step per row so the game can carry other work between
// submissions. Resolve the current player and HUD anew on each step.
[[nodiscard]] static Result<void> ShowPreviewRow(std::u16string_view label, int count) {
  return RunCommand<void>([=](ue::GameThread thread) {
    return label.empty() ? cv::PreviewPickup(thread, count) : cv::ShowPickupLabel(thread, label);
  });
}

[[nodiscard]] static Result<void> ShowSend(const Call& call) {
  const auto sent = PreviewSend(call.Arguments().Word(0), call.Arguments().Word(1), ShowPreviewRow);
  if (!sent) return sent;
  call.Reply().Text("indicator accepted one sample send\n");
  return {};
}

[[nodiscard]] static Result<void> ShowBurst(const Call& call) {
  const int count = call.Arguments().Integer(0);
  const auto sent = PreviewBurst(count, ShowPreviewRow);
  if (!sent) return sent;
  call.Reply().Print("indicator accepted {} mixed samples\n", count);
  return {};
}

[[nodiscard]] static Result<void> ShowLengths(const Call& call) {
  const auto sent = PreviewLengths(ShowPreviewRow);
  if (!sent) return sent;
  call.Reply().Text("indicator accepted eight length samples\n");
  return {};
}

[[nodiscard]] static Result<void> PreviewPickupLabel(const Call& call) {
  const auto sent = PreviewSend("Hookshot", "Alice", ShowPreviewRow);
  if (!sent) return sent;
  call.Reply().Text("indicator accepted the sample pickup label\n");
  return {};
}

[[nodiscard]] static Result<void> PreviewPickup(const Call& call) {
  const int count = call.Arguments().Integer(0);
  const auto sent =
      RunCommand<void>([count](ue::GameThread thread) { return cv::PreviewPickup(thread, count); });
  if (!sent) return sent;
  call.Reply().Print("indicator accepted Chemical Light x {}\n", count);
  return {};
}

[[nodiscard]] static Result<void> PreviewStats(const Call& call) {
  const auto shown = RunCommand<void>(&cv::PreviewConnectionPanel);
  if (!shown) return shown;
  call.Reply().Text("Stats preview shown\n");
  return {};
}

[[nodiscard]] static Result<void> Kill(const Call& call) {
  const Result<void> killed = RunCommand<void>(&cv::KillPlayer);
  if (!killed) return killed;
  call.Reply().Text("player death requested\n");
  return {};
}

// The game's name of a rescue signal state (cv/flow.h), or "unknown" for any other value.
static std::string_view RescueName(cv::RescueSignalState state) {
  for (const auto& value : ue::GameEnum<cv::RescueSignalState>::kValues) {
    if (value.value == state) return value.name;
  }
  return "unknown";
}

[[nodiscard]] static Result<void> ShowMenuPointer(const Call& call) {
  struct Sample {
    cv::ControllerPointer controller;
    std::optional<cv::FieldPointer> menu;
  };
  const auto sample = RunCommand<Sample>([](ue::GameThread thread) -> Result<Sample> {
    const auto controller = cv::ReadControllerPointer(thread);
    if (!controller) return std::unexpected(controller.error());
    const auto menu = cv::ReadFieldPointer(thread);
    if (!menu) return std::unexpected(menu.error());
    return Sample{.controller = *controller, .menu = *menu};
  });
  if (!sample) return std::unexpected(sample.error());

  call.Reply().Print("controller: show cursor {}, ignore look {}\n", sample->controller.show_cursor,
                     sample->controller.ignore_look);
  if (const auto& menu = sample->menu) {
    call.Reply().Print(
        "field menu: settled {}, mouse enabled {}, blocking {}, always show {}, "
        "listener {}, hovered {}\n",
        menu->settled, menu->enabled, menu->blocking, menu->always_show, menu->listener,
        menu->hovered);
  } else {
    call.Reply().Text("field menu: absent\n");
  }
  return {};
}

[[nodiscard]] static Result<void> SettingsControl(const Call& call) {
  const bool enabled = call.Arguments().Integer(0) == 1;
  const auto set = RunCommand<void>(
      [enabled](ue::GameThread thread) { return cv::SetSettingsControl(thread, enabled); });
  if (!set) return set;
  call.Reply().Print("read-only Settings control {}\n", enabled ? "on at the next Stats" : "off");
  return {};
}

[[nodiscard]] static Result<void> SettingsActions(const Call& call) {
  const bool enabled = call.Arguments().Integer(0) == 1;
  if (enabled && !cv::ButtonEventsReady()) {
    const auto found = build::FindButtonHandlers(call.Host());
    if (!found) return std::unexpected(found.error());
    const auto ready =
        cv::PrepareButtonEvents(call.Host(), found->pressed, found->released, found->clicked);
    if (!ready) return ready;
  }
  const auto set = RunCommand<void>(
      [enabled](ue::GameThread thread) { return cv::SetSettingsActions(thread, enabled); });
  if (!set) return set;
  call.Reply().Print("configured Settings actions {}\n", enabled ? "on at the next Stats" : "off");
  return {};
}

// Flags and measured viewport pixels only; never caption text or addresses.
[[nodiscard]] static Result<void> ShowSettingsPointer(const Call& call) {
  const auto read = RunCommand<std::optional<cv::SettingsPointer>>(&cv::ReadSettingsPointer);
  if (!read) return std::unexpected(read.error());
  if (!*read) {
    call.Reply().Text("Settings control: absent\n");
    return {};
  }
  const auto& pointer = **read;
  const auto& sample = pointer.sample;
  call.Reply().Print(
      "Settings control: hovered {}, captured {}, pressed {}, checked {}, focused {}, "
      "dimmer hovered {}, view {}\n",
      sample.hovered, sample.captured, sample.pressed, sample.checked, sample.focused,
      sample.dimmer_hovered, pointer.view);
  const auto print = [&](std::string_view name, const cv::PixelRect& rect) {
    call.Reply().Print("{} pixels: [{:.1f}, {:.1f}) x [{:.1f}, {:.1f})\n", name, rect.left,
                       rect.right, rect.top, rect.bottom);
  };
  print("control", pointer.control);
  print("dialog", pointer.dialog);
  return {};
}

// The real reading and its verdict, then the synthetic override, kept apart.
struct SessionShown {
  cv::SessionReading reading;
  Result<void> verdict;
  bool synthetic = false;
};

[[nodiscard]] static Result<void> ShowSession(const Call& call) {
  const auto shown = RunCommand<SessionShown>([](ue::GameThread game_thread) {
    return cv::ReadSession(game_thread).transform([&](const cv::SessionReading& reading) {
      return SessionShown{.reading = reading,
                          .verdict = cv::CheckSession(reading),
                          .synthetic = cv::SyntheticRefusal(game_thread)};
    });
  });
  if (!shown) return std::unexpected(shown.error());
  const cv::SessionReading& reading = shown->reading;
  call.Reply().Print("real: online {}, rescue {} ({}), multiplay {}, other players {}\n",
                     reading.online, RescueName(reading.rescue), static_cast<int>(reading.rescue),
                     reading.multiplay, reading.other_players);
  if (shown->verdict) {
    call.Reply().Text("real verdict: quiet\n");
  } else {
    call.Reply().Print("real verdict: refused: {}\n", shown->verdict.error().message);
  }
  call.Reply().Print("synthetic refusal: {}\n", shown->synthetic ? "on" : "off");
  return {};
}

// One fixed line: no error, text or length is forwarded (cv/settings_editor.h, RunDummyRead).
[[nodiscard]] static Result<void> DummyDraftRead(const Call& call) {
  const auto result = RunCommand<cv::DummyRead>([](ue::GameThread game_thread) {
    const Result<ue::Object> instance = cv::GameInstance(game_thread);
    return cv::RunDummyRead(game_thread, instance ? *instance : ue::Object());
  });
  if (!result) return Fail("settings dummy read: not run");
  call.Reply().Print("{}\n", cv::DummyReadText(*result));
  return {};
}

[[nodiscard]] static Result<void> ArmTitleProbe(const Call& call) {
  const Result<void> armed =
      RunCommand<void>([](ue::GameThread game_thread) { return cv::ArmTitleProbe(game_thread); });
  if (!armed) return armed;
  call.Reply().Print(
      "title probe armed for {} engine ticks or {} visits at the title (read only; see log)\n",
      cv::TitleProbe::kLimitTicks, cv::TitleProbe::kMaxVisits);
  return {};
}

[[nodiscard]] static Result<void> SessionRefuse(const Call& call) {
  const bool refuse = call.Arguments().Integer(0) == 1;
  const Result<void> set = RunCommand<void>([refuse](ue::GameThread game_thread) -> Result<void> {
    cv::SetSyntheticRefusal(game_thread, refuse);
    return {};
  });
  if (!set) return set;
  call.Reply().Print("synthetic refusal {}: only a real quiet session is affected\n",
                     refuse ? "on" : "off");
  return {};
}

static Result<void> Hang(const Call& call) {
  const int seconds = call.Arguments().Integer(0);
  const Result<void> ran =
      ue::RunOnGameThread([seconds](ue::GameThread) { Sleep(static_cast<DWORD>(seconds) * 1000); },
                          std::chrono::seconds(seconds + 10));
  if (!ran) return ran;

  call.Reply().Print("the game thread slept {} s\n", seconds);
  return {};
}

static Result<void> Crash(const Call& call) {
  call.Host().Error("crash: writing to address 0 on the game thread, as asked");
  const Result<void> ran = ue::RunOnGameThread(
      // NOLINTNEXTLINE(clang-analyzer-core.NullDereference) -- the crash this command is for
      [](ue::GameThread) { *static_cast<volatile int*>(nullptr) = 1; }, std::chrono::seconds(10));
  if (!ran) return ran;
  return Fail("the game thread ran it, and the game is still here");
}

// Each registered timing since the last `perf` (or the load), which this starts again, and the
// walks of the object array since the load (docs/standards/performance.md).
static Result<void> ShowPerformance(const Call& call) {
  const gml::mod::Reply& reply = call.Reply();
  for (const timing::Named& named : timing::Registered()) {
    reply.Print("{}: {}\n", named.name,
                timing::Describe(named.timing->Take(), named.timing->Slow()));
  }
  const ue::QueueSummary queue = ue::TakeQueueSummary();
  reply.Print(
      "queue: {} steps in {} ticks (at most {} in one), {} ticks carried work over, worst tick {}, "
      "longest wait {}; jobs' longest step {}{}, {} over the budget\n",
      queue.steps, queue.ticks, queue.most_steps, queue.carried, timing::Describe(queue.worst_tick),
      timing::Describe(queue.longest_wait), timing::Describe(queue.longest_step),
      queue.longest_step_job.empty() ? std::string() : std::format(" ({})", queue.longest_step_job),
      queue.long_steps);
  const std::optional<std::chrono::nanoseconds> first_tick = ue::FirstTickDuration();
  reply.Print("first tick of this load: {}\n",
              first_tick ? timing::Describe(*first_tick) : std::string("not yet"));
  reply.Print("object-array walks since the load: {}\n", ue::ObjectWalks());
  return {};
}

static constexpr std::array kToggleArguments = {
    Argument{.name = "0-or-1", .kind = Argument::Kind::kInteger, .min = 0, .max = 1}};

static constexpr std::array kHangArguments = {
    Argument{.name = "seconds", .kind = Argument::Kind::kInteger, .min = 1, .max = 120}};

static constexpr std::array kGiveArguments = {Argument{.name = "asset-path"},
                                              Argument{.name = "count",
                                                       .kind = Argument::Kind::kInteger,
                                                       .min = 1,
                                                       .max = std::numeric_limits<int>::max()}};
static constexpr std::array kGiveLevelArguments = {
    kGiveArguments[0], kGiveArguments[1],
    Argument{
        .name = "level", .kind = Argument::Kind::kInteger, .min = 0, .max = cv::kMaxGrantLevel}};
static constexpr std::array kSendArguments = {Argument{.name = "item"},
                                              Argument{.name = "recipient"}};
static constexpr std::array kBurstArguments = {
    Argument{.name = "8-or-12", .kind = Argument::Kind::kInteger, .min = 8, .max = 12}};
static constexpr std::array kPreviewArguments = {Argument{
    .name = "count", .kind = Argument::Kind::kInteger, .min = 1, .max = cv::kMaxPreviewCount}};
static constexpr std::array kInventoryArguments = {kGiveArguments[0]};
static constexpr std::array kRegenArguments = {kGiveArguments[0],
                                               Argument{.name = "level",
                                                        .kind = Argument::Kind::kInteger,
                                                        .min = 0,
                                                        .max = cv::kMaxExtensionLevel}};
static constexpr std::array kHazeArguments = {Argument{.name = "amount",
                                                       .kind = Argument::Kind::kInteger,
                                                       .min = 1,
                                                       .max = std::numeric_limits<int>::max()}};
static constexpr std::array kSetFlagArguments = {
    Argument{.name = "symbol"},
    Argument{.name = "0-or-1", .kind = Argument::Kind::kInteger, .min = 0, .max = 1}};
static constexpr std::array kFlagArguments = {Argument{.name = "symbol"}};
static constexpr std::array kTeleportArguments = {Argument{.name = "FieldID",
                                                           .kind = Argument::Kind::kInteger,
                                                           .min = 0,
                                                           .max = std::numeric_limits<int>::max()},
                                                  Argument{.name = "PointIndex",
                                                           .kind = Argument::Kind::kInteger,
                                                           .min = 0,
                                                           .max = std::numeric_limits<int>::max()}};

// From 1 m to 200 m, in the engine's units (centimetres).
static constexpr std::array kNearestArguments = {
    Argument{.name = "radius", .kind = Argument::Kind::kInteger, .min = 100, .max = 20000}};
static constexpr std::array kGotoArguments = {Argument{.name = "point"}};

static constexpr std::array kCommands = {
    Command{.name = "give",
            .arguments = kGiveArguments,
            .help = "grants an article by its census asset path",
            .needs_game_thread = true,
            .run = &Give},
    Command{.name = "give-level",
            .arguments = kGiveLevelArguments,
            .help = "grants a weapon or veil at the specified upgrade level",
            .needs_game_thread = true,
            .run = &Give},
    Command{.name = "inventory",
            .arguments = kInventoryArguments,
            .help = "reads current carried and stored copies by census asset path",
            .needs_game_thread = true,
            .run = &Inventory},
    Command{.name = "ensure-regen",
            .arguments = kRegenArguments,
            .help = "raises a Regeneration factor level to at least the requested level",
            .needs_game_thread = true,
            .run = &EnsureRegeneration},
    Command{.name = "give-haze",
            .arguments = kHazeArguments,
            .help = "adds Haze to the current balance",
            .needs_game_thread = true,
            .run = &GiveHaze},
    Command{.name = "set-flag",
            .arguments = kSetFlagArguments,
            .help = "writes a boolean or story progress symbol",
            .needs_game_thread = true,
            .run = &SetFlag},
    Command{.name = "flag",
            .arguments = kFlagArguments,
            .help = "reads a progress symbol without writing it (false if unset or unknown)",
            .needs_game_thread = true,
            .run = &ShowFlag},
    Command{.name = "reload-progress",
            .arguments = {},
            .help = "reapplies flags through the loaded scenario progress loaders",
            .needs_game_thread = true,
            .run = &ReloadProgress},
    Command{.name = "teleport",
            .arguments = kTeleportArguments,
            .help = "requests a spawn at a checkpoint",
            .needs_game_thread = true,
            .run = &Teleport},
    Command{.name = "position",
            .arguments = {},
            .help = "the player's world, location and facing (Offline field)",
            .needs_game_thread = true,
            .run = &ShowPosition},
    Command{.name = "nearest",
            .arguments = kNearestArguments,
            .help = "the ground items and chests within <radius> cm: key, distance and state "
                    "(one object walk)",
            .needs_game_thread = true,
            .run = &ShowNearest},
    Command{.name = "goto",
            .arguments = kGotoArguments,
            .help = "moves the player once to a verified approach point (coin, heavy-axe-chest, "
                    "oliver-outside) at a safe Offline moment",
            .needs_game_thread = true,
            .run = &Goto},
    Command{.name = "auto-stats",
            .arguments = kToggleArguments,
            .help = "toggles automatic Stats and inventory cursor until field exit or reload",
            .needs_game_thread = true,
            .run = &AutoStats},
    Command{.name = "check-pickup-label",
            .arguments = {},
            .help = "checks a temporary item name and Archipelago icon without displaying it",
            .needs_game_thread = true,
            .run = &CheckPickupLabel},
    Command{.name = "check-display-item",
            .arguments = {},
            .help = "checks temporary item construction without granting or displaying it",
            .needs_game_thread = true,
            .run = &CheckDisplayItem},
    Command{.name = "pickup-texture",
            .arguments = {},
            .help = "looks up the Archipelago pickup texture and checks it without displaying it",
            .needs_game_thread = true,
            .run = &CheckPickupTexture},
    Command{.name = "preview-send",
            .arguments = kSendArguments,
            .help = "previews a recipient's item without granting it",
            .needs_game_thread = true,
            .run = &ShowSend},
    Command{.name = "preview-burst",
            .arguments = kBurstArguments,
            .help = "mixes stock and send notices without granting items",
            .needs_game_thread = true,
            .run = &ShowBurst},
    Command{.name = "preview-lengths",
            .arguments = {},
            .help = "previews eight label widths without granting items",
            .needs_game_thread = true,
            .run = &ShowLengths},
    Command{.name = "preview-pickup-label",
            .arguments = {},
            .help = "submits one sample send to the pickup HUD without granting an item",
            .needs_game_thread = true,
            .run = &PreviewPickupLabel},
    Command{.name = "preview-pickup",
            .arguments = kPreviewArguments,
            .help = "submits one Chemical Light notice without granting the item",
            .needs_game_thread = true,
            .run = &PreviewPickup},
    Command{.name = "menu-pointer",
            .arguments = {},
            .help = "reads cursor, look and field menu mouse flags once in a quiet Offline field",
            .needs_game_thread = true,
            .run = &ShowMenuPointer},
    Command{
        .name = "settings-control",
        .arguments = kToggleArguments,
        .help = "adds the read-only Settings control at the next automatic Stats, or removes it",
        .needs_game_thread = true,
        .run = &SettingsControl},
    Command{
        .name = "settings-actions",
        .arguments = kToggleArguments,
        .help =
            "enables configured connection buttons at the next automatic Stats, or removes them",
        .needs_game_thread = true,
        .run = &SettingsActions},
    Command{.name = "settings-pointer",
            .arguments = {},
            .help = "reads the Settings control's mouse flags and viewport pixel bounds once",
            .needs_game_thread = true,
            .run = &ShowSettingsPointer},
    Command{.name = "preview-stats",
            .arguments = {},
            .help = "previews verified identity and AP status at open on 4K field Stats",
            .needs_game_thread = true,
            .run = &PreviewStats},
    Command{.name = "kill",
            .arguments = {},
            .help = "starts the player character's death sequence",
            .needs_game_thread = true,
            .run = &Kill},
    Command{.name = "session",
            .arguments = {},
            .help = "the real network mode and session queries, their verdict, and whether the "
                    "synthetic refusal is on (read only)",
            .needs_game_thread = true,
            .run = &ShowSession},
    Command{.name = "title-probe",
            .arguments = {},
            .help = "development only: for up to 3600 engine ticks at the title, logs how each "
                    "visit to the "
                    "Online/Offline choice was first seen (early, late or unknown) and what "
                    "SetSelectable would dispatch to (read only)",
            .needs_game_thread = true,
            .run = &ArmTitleProbe},
    Command{.name = "settings-dummy-read",
            .arguments = {},
            .help = "development only: sets a fixed dummy text on one private, masked, unmounted "
                    "edit box, reads it back, blanks it and reports one fixed line (no user text)",
            .needs_game_thread = true,
            .run = &DummyDraftRead},
    Command{.name = "session-refuse",
            .arguments = kToggleArguments,
            .help = "development only: 1 makes the guards refuse a real quiet session, labelled "
                    "synthetic; never lets an unsafe one through; 0 or a reload turns it off",
            .needs_game_thread = true,
            .run = &SessionRefuse},
    Command{.name = "engine",
            .arguments = {},
            .help = "finds the engine's entry points again and checks them against the live engine "
                    "(details in `log`)",
            .needs_game_thread = false,
            .run = &ShowEngine},
    Command{.name = "classes",
            .arguments = {},
            .help = "lists every class the load guard lets through",
            .needs_game_thread = true,
            .run = &ListClasses},
    Command{.name = "dump",
            .arguments = {},
            .help = "every type with its fields, for tools/sdk_diff.py",
            .needs_game_thread = true,
            .run = &Dump},
    Command{.name = "types",
            .arguments = {},
            .help = "the game layer's declarations and what each resolved to, for "
                    "tools/sdk_diff.py --declared",
            .needs_game_thread = true,
            .run = &ListTypes},
    Command{.name = "player",
            .arguments = {},
            .help = "the player character (cv::Player), and the deaths and items given the hooks "
                    "on AIDataManager:OnPlayerDeath's and ItemComponent:RPCServer_GainItem's "
                    "implementations saw",
            .needs_game_thread = true,
            .run = &ShowPlayer},
    Command{.name = "partner",
            .arguments = {},
            .help = "the player's partner, its actor, whether the field is the Underground, the "
                    "story symbols that set it and the SetBuddy calls the hook counted",
            .needs_game_thread = true,
            .run = &ShowPartner},
    Command{.name = "flags",
            .arguments = {},
            .help = "what the progress flag journal saw: the hooks' writes, how they compared "
                    "with its copy of the table, and its passes",
            .needs_game_thread = true,
            .run = &ShowFlags},
    Command{.name = "perf",
            .arguments = {},
            .help =
                "frame times, the mod's tick work, each hook's observer time, the game thread's "
                "queue and the walks of the object array, since the last `perf` (task "
                "game-test prints them)",
            .needs_game_thread = false,
            .run = &ShowPerformance},
    Command{.name = "hang",
            .arguments = kHangArguments,
            .help = "blocks the game thread for <seconds>, to test the freeze watchdog",
            .needs_game_thread = true,
            .run = &Hang},
    Command{.name = "crash",
            .arguments = {},
            .help = "writes to address 0 on the game thread, to test the exception log: the game "
                    "crashes",
            .needs_game_thread = true,
            .run = &Crash},
    Command{.name = "test",
            .arguments = {},
            .help = "runs the in-game test suites: pass, fail or skip for each (task game-test)",
            .needs_game_thread = false,
            .run = &RunGameTests},
};

static Result<bool> Handle(std::string_view line, const gml::mod::Reply& reply) {
  return Dispatch(kCommands, line, gml::mod::CurrentHost(), reply, &ue::GameThreadReady);
}

void StartCommands(const gml::mod::Host& host) { host.OnCommand(&entry::Command<&Handle>); }

}  // namespace cvap::dev
