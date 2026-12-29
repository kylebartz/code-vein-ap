// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/partner.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "cv/player.h"
#include "cv/progress.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

namespace cvap::cv {

// These two are outside an anonymous namespace: the declarations' type names end up in the DLL
// (README, "Releases").

// The game's FFieldMetaInfo, which AppFieldManager:GetCurrentField fills and
// FieldMetaInfoUtils:GetFieldAsciiName reads: 16 bytes the mod only passes on (Dumper-7 SDK).
struct FieldMetaInfo {
  std::array<std::byte, 0x10> bytes;
  static constexpr std::string_view kName = "FieldMetaInfo";
};

// ECharacterType's NPC, the BuddyType GetBuddyInstance takes for the partner (research/engine.md,
// "Natural combat and NPC revive").
enum class CharacterType : uint8_t { kNpc = 1 };

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::CharacterType> {
  using E = cvap::cv::CharacterType;
  static constexpr std::string_view kName = "ECharacterType";
  static constexpr std::array<EnumValueName<E>, 1> kValues = {{{E::kNpc, "NPC"}}};
};

namespace cvap::cv {

namespace {

// Made on first use and never destroyed (ue/declare.h).
struct PartnerTypes {
  ue::Declarations group{"partner"};

  struct CharacterHelper : ue::Bind {
    explicit CharacterHelper(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<Buddy(ue::Object target)> get_buddy{*this, "GetBuddy", {"target"}};
    ue::StaticFunction<ue::Object(ue::Object target, CharacterType type)> get_instance{
        *this, "GetBuddyInstance", {"target", "BuddyType"}};
    ue::StaticFunction<void(ue::Object target, Buddy type)> set_buddy{
        *this, "SetBuddy", {"target", "Type"}};
    ue::StaticFunction<void(ue::Object target)> reset_buddy{*this, "ResetBuddy", {"target"}};
    ue::StaticFunction<void(ue::Object target)> destroy_instance{
        *this, "BuddyInstanceDestroy", {"target"}};
  } helper{group};

  struct AppFieldManager : ue::Bind {
    explicit AppFieldManager(ue::Declarations& g) : Bind(g, "AppFieldManager") {}
    ue::StaticFunction<void(ue::Object, ue::Out<FieldMetaInfo>)> current_field{
        *this, "GetCurrentField", {"WorldContextObject", "OutMetaInfo"}};
  } fields{group};

  struct FieldMetaInfoUtils : ue::Bind {
    explicit FieldMetaInfoUtils(ue::Declarations& g) : Bind(g, "FieldMetaInfoUtils") {}
    ue::StaticFunction<void(FieldMetaInfo, ue::Out<bool>, ue::Out<ue::FName>)> ascii_name{
        *this, "GetFieldAsciiName", {"Info", "IsValidData", "FieldAsciiName"}};
  } meta{group};

  // The checkpoint table names each field by the same ascii name; field 1 is Ruined City
  // Underground, where `teleport 1 3` spawns at its boss checkpoint (research/bosses.md).
  struct CheckPointDefinitionAsset : ue::Bind {
    explicit CheckPointDefinitionAsset(ue::Declarations& g)
        : Bind(g, "CheckPointDefinitionAsset") {}
    ue::StaticFunction<bool(ue::Object, ue::Object, int32_t, ue::Out<ue::FName>)> ascii_name{
        *this,
        "GetFieldAsciiName",
        {"WorldContextObject", "Asset", "FieldID", "OutFieldAsciiName"}};
  } definitions{group};
};

PartnerTypes& Types() {
  static auto& types = *new PartnerTypes;
  return types;
}

constexpr int32_t kUndergroundField = 1;

std::atomic<uint64_t> changes{0};

// The notice's text, made once per load of the DLL and kept for the process (ue::FText).
struct Notice {
  std::u16string message;
  std::optional<ue::FText> text;
};

Notice& NoticeText() {
  static auto& notice = *new Notice;
  return notice;
}

}  // namespace

// The hook's observer, on the game thread: counts, nothing more. A call with no target is the
// performance suite's (CallSetBuddyObserverIdle); the game's calls name the player.
static void RecordSetBuddy(ue::Object target, Buddy /*type*/) {
  if (!target) return;
  changes.fetch_add(1, std::memory_order_relaxed);
}

using SetBuddyHook =
    ue::NativeHook<decltype(PartnerTypes::CharacterHelper::set_buddy), &RecordSetBuddy>;

ue::Declarations& PartnerDeclarations() { return Types().group; }

// The current field's and the Underground's ascii names compared; empty if either didn't resolve.
static std::optional<bool> InUnderground(ue::GameThread game_thread, ue::Object context) {
  const PartnerTypes& types = Types();
  const auto [info] = types.fields.current_field.CallReading<1>(game_thread, context, {});
  const auto [valid, current] = types.meta.ascii_name.CallReading<1, 2>(game_thread, info, {}, {});
  if (!valid || current.index == 0) return std::nullopt;

  const Result<ue::Object> asset = CheckPointDefinitions(game_thread);
  if (!asset || !types.definitions.Is(*asset)) return std::nullopt;
  const auto [found, underground] = types.definitions.ascii_name.CallReading<3>(
      game_thread, context, *asset, kUndergroundField, {});
  if (!found || underground.index == 0) return std::nullopt;
  return current.index == underground.index && current.number == underground.number;
}

Result<std::optional<PartnerReading>> ReadPartner(ue::GameThread game_thread) {
  const PartnerTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  const Result<Player> player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!*player) return std::nullopt;
  const ue::Object character = player->Character();
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return std::nullopt;

  const Result<bool> lane_ended = CheckProgress(game_thread, *instance, u"e02100");
  if (!lane_ended) return std::unexpected(lane_ended.error());

  return PartnerReading{
      .player = character,
      .instance = types.helper.get_instance.Call(game_thread, character, CharacterType::kNpc),
      .buddy = static_cast<uint8_t>(types.helper.get_buddy.Call(game_thread, character)),
      .underground = InUnderground(game_thread, character),
      .lane_ended = *lane_ended,
  };
}

Result<void> ResetPartner(ue::GameThread game_thread, ue::Object player) {
  const PartnerTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  types.helper.reset_buddy.Call(game_thread, player);
  if (static_cast<uint8_t>(types.helper.get_buddy.Call(game_thread, player)) != kNoBuddy) {
    return Fail("the game kept the partner after ResetBuddy");
  }
  return {};
}

Result<void> DestroyPartnerInstance(ue::GameThread game_thread, ue::Object player) {
  const PartnerTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  types.helper.destroy_instance.Call(game_thread, player);
  return {};
}

Result<void> ShowPartnerNotice(ue::GameThread game_thread, std::u16string_view message) {
  Notice& notice = NoticeText();
  if (!notice.text || notice.message != message) {
    const Result<ue::FText> text = StringToText(game_thread, message);
    if (!text) return std::unexpected(text.error());
    notice.message = message;
    notice.text = *text;
  }
  return ShowFieldPopup(game_thread, *notice.text);
}

uint64_t PartnerChanges() { return changes.load(std::memory_order_relaxed); }

Result<void> InstallPartnerHooks(const gml::mod::Host& host) {
  if (!Types().group.Ready()) return {};  // logged with the declarations
  const Result<memory::Address> hooked = SetBuddyHook::Install(host, Types().helper.set_buddy);
  if (!hooked) return std::unexpected(hooked.error());
  host.Info("partner: hooked CharacterHelper:SetBuddy's implementation at {:016X}", *hooked);
  return {};
}

void ForgetPartnerHooks() { SetBuddyHook::Forget(); }

#ifdef CVAP_DEV
Result<void> CallSetBuddyObserverIdle(ue::GameThread game_thread, int calls) {
  game_thread.Check();
  if (SetBuddyHook::Target() == 0) return Fail("CharacterHelper:SetBuddy isn't hooked");
  const uint64_t counted = PartnerChanges();
  const auto before = SetBuddyHook::ObserverTime().Peek().count;
  for (int i = 0; i < calls; ++i) SetBuddyHook::Observers::Typed({}, {});
  const auto seen = SetBuddyHook::ObserverTime().Peek().count - before;
  if (std::cmp_not_equal(seen, calls)) {
    return Fail("idle calls did not reach the SetBuddy observer");
  }
  if (PartnerChanges() != counted) return Fail("the idle SetBuddy observer calls were counted");
  return {};
}
#endif

}  // namespace cvap::cv
