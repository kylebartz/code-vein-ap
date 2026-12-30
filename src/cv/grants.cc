// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/grants.h"

#include <array>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "cv/article.h"
#include "cv/flow.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "cv/pickups.h"
#include "cv/player.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

namespace cvap::cv {

// The unfaded state of the game's screen (research/granting.md).
enum class FadeType : uint8_t { kUnfade = 0 };

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::FadeType> {
  static constexpr auto kName = "EN_FadeType";
  static constexpr std::array kValues{ue::EnumValueName{cv::FadeType::kUnfade, "Unfade"}};
};

namespace cvap::cv {
namespace {

struct GrantTypes {
  ue::Declarations group{"grants"};

  // The native award and safe-point queries (research/granting.md).
  struct CharacterHelper : ue::Bind {
    explicit CharacterHelper(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<void(ue::Object, ue::Object, int32_t, ArmamentDegenerationBuildType,
                            int32_t)>
        grant{*this,
              "GetItemOrWeaponOrJinkaku",
              {"target", "ItemArticle", "ItemCount", "DegenerationType", "Grind"}};
    ue::StaticFunction<bool(ue::Object, ue::Object, bool, bool)> acquire_blood_code{
        *this, "AcquireBloodCode", {"target", "Article", "bIsForced", "NoIndication"}};
    ue::StaticFunction<bool(ue::Object, ue::Object, bool)> acquire_gift{
        *this, "AcquireKetsugi", {"target", "Article", "bIsForced"}};
    // Forced death can set IsDeath without entering IsDying (research/engine.md).
    ue::StaticFunction<bool(ue::Object)> dead{*this, "IsDeath", {"target"}};
    ue::StaticFunction<bool(ue::Object)> dying{*this, "IsDying", {"target"}};
    ue::StaticFunction<bool(ue::Object)> in_sequence{
        *this, "IsPlayingScenarioSequence", {"target"}};
    ue::StaticFunction<int32_t(ue::Object)> heal_level{
        *this, "GetRegenerationHealValueLevel", {"target"}};
    ue::StaticFunction<int32_t(ue::Object)> usage_level{
        *this, "GetRegenerationUsageCountLevel", {"target"}};
    ue::StaticFunction<void(ue::Object, int32_t)> set_heal_level{
        *this, "SetRegenerationHealValueLevel", {"target", "InLevel"}};
    ue::StaticFunction<void(ue::Object, int32_t)> set_usage_level{
        *this, "SetRegenerationUsageCountLevel", {"target", "InLevel"}};
    ue::StaticFunction<int32_t(ue::Object)> haze{*this, "GetExp", {"target"}};
    ue::StaticFunction<void(ue::Object, int32_t)> add_haze{*this, "AddExp", {"target", "Value"}};
  } helper{group};

  struct ScenarioManager : ue::Bind {
    explicit ScenarioManager(ue::Declarations& g) : Bind(g, "ScenarioManager") {}
    ue::StaticFunction<bool(ue::Object)> playing{
        *this, "IsScenarioPlaying", {"WorldContextObject"}};
    ue::StaticFunction<bool(ue::Object)> direct_sequence{
        *this, "IsDirectSequencePlaying", {"WorldContextObject"}};
  } scenario{group};

  struct BaseInputController : ue::Bind {
    explicit BaseInputController(ue::Declarations& g) : Bind(g, "BaseInputController") {}
    ue::StaticFunction<ue::Object(ue::Object)> blocking_menu{
        *this, "GetMouseEventBlockingMenu", {"WorldContext"}};
  } input{group};

  ue::Bind indicator{group, "FieldIndicatorUIComponent"};

  // The shared HUD Blueprint implements the native interface once the field has loaded.
  struct FieldIndicatorInterface : ue::Bind {
    explicit FieldIndicatorInterface(ue::Declarations& g)
        : Bind(g, "FieldIndicatorUIComponentIF") {}
    ue::MemberFunction<bool(ue::Object, int32_t, ArmamentDegenerationBuildType, int32_t)> notify{
        *this, "NotifyItemGet", {"Item", "Count", "DegenerationType", "Grind"}};
    // research/native-ui.md, "Popup message".
    ue::MemberFunction<bool(ue::FText, float, bool)> popup{
        *this, "ShowPopupMessage", {"Message", "Duration", "bPlaySound"}};
  } indicator_interface{group};

  struct UIHelper : ue::Bind {
    explicit UIHelper(ue::Declarations& g) : Bind(g, "UIHelper") {}
    ue::StaticFunction<ue::Object(ue::Object)> manager{
        *this, "GetUIManager", {"WorldContextObject"}};
    ue::StaticFunction<bool(ue::Object, ue::Out<FadeType>, ue::Out<bool>)> fade{
        *this, "GetFadeState", {"WorldContextObject", "FadeType", "IsInTransition"}};
  } ui{group};

  struct UIManagerComponent : ue::Bind {
    explicit UIManagerComponent(ue::Declarations& g) : Bind(g, "UIManagerComponent") {}
    ue::MemberFunction<bool(ue::FName)> menu_open{
        *this, "IsAnyExclusiveMenuOpen", {"CallerMenuName"}};
  } manager{group};
};

GrantTypes& Types() {
  static auto& types = *new GrantTypes;
  return types;
}

// The mod's own grants (deliveries, development grants) are never a chest's or a boss's award.
constinit thread_local bool granting = false;
struct GrantScope {
  GrantScope() { granting = true; }
  ~GrantScope() { granting = false; }
  GrantScope(const GrantScope&) = delete;
  GrantScope& operator=(const GrantScope&) = delete;
  GrantScope(GrantScope&&) = delete;
  GrantScope& operator=(GrantScope&&) = delete;
};

// Returns a plain bool and can't throw, so the guarded hook's preparation never fails: a failure
// there would skip the game's award for every caller (base/entry.h).
bool GuardAward(ue::Object target, ue::Object article, int32_t count,
                ArmamentDegenerationBuildType /*build*/, int32_t grind) noexcept {
  return granting ||
         (AllowAward(target, article, count, grind) && AllowBossAward(target, article, count));
}

using AwardGuard =
    ue::NativeHook<decltype(GrantTypes::CharacterHelper::grant), &GuardAward, false, true>;

// Both checks are needed. The Blood Code dialog only blocked mouse events
// (research/granting.md, "Timing").
[[nodiscard]] Result<bool> MenuBlocked(ue::GameThread game_thread, ue::Object instance) {
  const GrantTypes& types = Types();
  const ue::Object manager = types.ui.manager.Call(game_thread, instance);
  if (!types.manager.Is(manager)) return Fail("wait for the field UI to initialize");
  return types.manager.menu_open.Call(game_thread, manager, ue::FName{}) ||
         types.input.blocking_menu.Call(game_thread, instance);
}

[[nodiscard]] Result<ue::Object> GrantTarget(ue::GameThread game_thread) {
  const GrantTypes& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  if (const auto offline = RequireOfflineField(game_thread); !offline) {
    return std::unexpected(offline.error());
  }
  const auto player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!*player || types.helper.dead.Call(game_thread, player->Character()) ||
      types.helper.dying.Call(game_thread, player->Character())) {
    return Fail("wait for a live player character");
  }
  if (player->InPrologue()) return Fail("wait for the prologue to end: its inventory is not saved");

  const auto instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return Fail("wait for the game instance");
  if (types.scenario.playing.Call(game_thread, *instance) ||
      types.scenario.direct_sequence.Call(game_thread, *instance) ||
      types.helper.in_sequence.Call(game_thread, player->Character())) {
    return Fail("wait for the cutscene to finish");
  }
  const auto [fade_ready, fade, fading] =
      types.ui.fade.CallReading<1, 2>(game_thread, *instance, {}, {});
  if (!fade_ready || fade != FadeType::kUnfade || fading) {
    return Fail("wait for the field transition to finish");
  }
  const auto blocked = MenuBlocked(game_thread, *instance);
  if (!blocked) return std::unexpected(blocked.error());
  if (*blocked) {
    return Fail("close the open menu or dialog before granting items");
  }
  return player->Character();
}

[[nodiscard]] Result<ue::Object> PickupIndicator(ue::GameThread game_thread, ue::Object target) {
  const GrantTypes& types = Types();
  const auto hud = GameHud(game_thread, target);
  if (!hud) return std::unexpected(hud.error());
  if (!*hud) return Fail("wait for the field HUD to initialize");
  const auto indicator =
      FindComponent(game_thread, *hud, ue::Class(types.indicator.Type().Address()));
  if (!indicator) return std::unexpected(indicator.error());
  if (!types.indicator.Is(*indicator)) return Fail("the field HUD has no pickup indicator");
  return *indicator;
}

[[nodiscard]] Result<void> ShowPickup(ue::GameThread thread, ue::Object indicator, Article article,
                                      int32_t count) {
  const auto shown = Types().indicator_interface.notify.CallOnReceiver(
      thread, indicator, article.object, count, ArmamentDegenerationBuildType::kNone, 0);
  if (!shown) return std::unexpected(shown.error());
  if (!*shown) return Fail("the game declined the pickup notice");
  return {};
}

bool IsEquipment(ArticleKind kind) {
  return kind == ArticleKind::kWeapon || kind == ArticleKind::kVeil;
}

bool IsUnique(ArticleKind kind) {
  return kind == ArticleKind::kUniqueItem || kind == ArticleKind::kBloodCode ||
         kind == ArticleKind::kGift;
}

[[nodiscard]] Result<void> ApplyArticle(ue::GameThread game_thread, ue::Object target,
                                        Article article, int32_t count, int32_t level) {
  const auto& helper = Types().helper;
  switch (article.kind) {
    case ArticleKind::kBloodCode:
      if (!helper.acquire_blood_code.Call(game_thread, target, article.object, true, false)) {
        return Fail("the game declined to acquire the Blood Code");
      }
      break;
    case ArticleKind::kGift:
      if (!helper.acquire_gift.Call(game_thread, target, article.object, true)) {
        return Fail("the game declined to acquire the gift");
      }
      break;
    default: {
      const GrantScope scope;
      helper.grant.Call(game_thread, target, article.object, count,
                        ArmamentDegenerationBuildType::kNone, level);
      break;
    }
  }
  return {};
}

}  // namespace

ue::Declarations& GrantDeclarations() { return Types().group; }

Result<bool> FieldMenuBlocked(ue::GameThread game_thread) {
  if (const auto ready = Types().group.Ready(); !ready) return std::unexpected(ready.error());
  const auto instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return Fail("wait for the game instance");
  return MenuBlocked(game_thread, *instance);
}

Result<void> ShowFieldPopup(ue::GameThread game_thread, const ue::FText& text) {
  const GrantTypes& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  const Result<Player> player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!*player) return Fail("no player for the field popup");
  const auto indicator = PickupIndicator(game_thread, player->Character());
  if (!indicator) return std::unexpected(indicator.error());
  // The 3 s the native popup test used (research/native-ui.md, "Popup message"). Its answer is
  // WDT_Message_C:SetMessageText's, which is false whether or not the text was set.
  const Result<bool> called =
      types.indicator_interface.popup.CallOnReceiver(game_thread, *indicator, text, 3.0F, true);
  if (!called) return std::unexpected(called.error());
  return {};
}

Result<void> ShowFieldNotice(ue::GameThread game_thread, std::u16string_view message) {
  const Result<ue::FText> text = StringToText(game_thread, message);
  if (!text) return std::unexpected(text.error());
  return ShowFieldPopup(game_thread, *text);
}

Result<void> InstallAwardGuard(const gml::mod::Host& host) {
  const auto hooked = AwardGuard::Install(host, Types().helper.grant);
  if (!hooked) return std::unexpected(hooked.error());
  host.Info("grants: guarded GetItemOrWeaponOrJinkaku's implementation at {:016X}", *hooked);
  return {};
}

void ForgetAwardGuard() { AwardGuard::Forget(); }

memory::Address AwardGuardTarget() { return AwardGuard::Target(); }

const timing::Timing& AwardGuardTime() { return AwardGuard::ObserverTime(); }

Result<void> CallAwardGuardIdle(ue::GameThread game_thread, int calls) {
  const GrantTypes& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return ready;
  if (AwardGuard::Target() == 0) return Fail("the award guard isn't installed");
  const auto before = AwardGuard::ObserverTime().Peek().count;
  for (int i = 0; i < calls; ++i) {
    types.helper.grant.Call(game_thread, ue::Object(), ue::Object(), 0,
                            ArmamentDegenerationBuildType::kNone, 0);
  }
  const auto after = AwardGuard::ObserverTime().Peek().count;
  if (after < before || std::cmp_less(after - before, calls)) {
    return Fail("the award guard did not see every idle call");
  }
  return {};
}

Result<void> GrantReady(ue::GameThread game_thread) {
  return GrantTarget(game_thread).transform([](ue::Object) {});
}

Result<GrantResult> Give(ue::GameThread game_thread, std::string_view asset, int32_t count,
                         std::optional<int32_t> level) {
  if (count <= 0) return Fail("the grant count must be positive");
  if (level && (*level < 0 || *level > kMaxGrantLevel)) {
    return Fail("the upgrade level must be from 0 to 10");
  }
  const auto ready = GrantTarget(game_thread);
  if (!ready) return std::unexpected(ready.error());

  const auto article = LoadArticle(game_thread, asset);
  if (!article) return std::unexpected(article.error());
  const auto target = GrantTarget(game_thread);
  if (!target) return std::unexpected(target.error());
  if (*target != *ready) return Fail("the player changed during the asset load");

  const bool unique = IsUnique(article->kind);
  const bool equipment = IsEquipment(article->kind);
  if (unique && count != 1) return Fail("unique articles require count 1");
  if (!equipment && level) return Fail("only weapons and veils have an upgrade level");

  const auto filter = equipment ? std::optional{level.value_or(0)} : std::nullopt;
  const auto before = CountArticle(game_thread, *target, *article, filter);
  if (!before) return std::unexpected(before.error());
  if (unique && before->Total() > 0) return GrantResult{.already_owned = true, .notice = {}};
  if (before->Total() + count > std::numeric_limits<int32_t>::max()) {
    return Fail("the grant would overflow the inventory count");
  }

  ue::Object indicator;
  if (article->kind == ArticleKind::kGift) {
    const auto found = PickupIndicator(game_thread, *target);
    if (!found) return std::unexpected(found.error());
    indicator = *found;
  }
  const auto applied = ApplyArticle(game_thread, *target, *article, count, level.value_or(0));
  const auto after = CountArticle(game_thread, *target, *article, filter);
  if (!after) return std::unexpected(after.error());
  const int64_t added = after->Total() - before->Total();
  if (!applied && added == 0) return std::unexpected(applied.error());
  Result<void> notice;
  if (indicator && added == 1) notice = ShowPickup(game_thread, indicator, *article, 1);
  return GrantResult{
      .added = added, .stored = after->stored - before->stored, .notice = std::move(notice)};
}

Result<GrantResult> EnsureRegeneration(ue::GameThread game_thread, std::string_view asset,
                                       int32_t level) {
  // The two factor articles from the census (research/regen.md).
  constexpr std::string_view kActivation =
      "CodeVein/Content/Items/Category/BuildUpPlayer/DA_Item_BuildUp_EnhancePlayer_2";
  constexpr std::string_view kExtension =
      "CodeVein/Content/Items/Category/BuildUpPlayer/DA_Item_BuildUp_EnhancePlayer_1";
  const bool activation = asset == kActivation;
  if (!activation && asset != kExtension) return Fail("expected a Regeneration factor asset path");
  if (level < 0 || level > (activation ? kMaxActivationLevel : kMaxExtensionLevel)) {
    return Fail("invalid Regeneration level");
  }

  const auto player = GrantTarget(game_thread);
  if (!player) return std::unexpected(player.error());
  const auto& helper = Types().helper;
  const auto& get_level = activation ? helper.heal_level : helper.usage_level;
  const auto& set_level = activation ? helper.set_heal_level : helper.set_usage_level;
  const int32_t current = get_level.Call(game_thread, *player);
  if (current >= level) return GrantResult{.already_owned = true, .notice = {}};

  const auto article = LoadArticle(game_thread, asset);
  if (!article) return std::unexpected(article.error());
  const auto target = GrantTarget(game_thread);
  if (!target) return std::unexpected(target.error());
  if (*target != *player) return Fail("the player changed during the asset load");
  const auto indicator = PickupIndicator(game_thread, *target);
  if (!indicator) return std::unexpected(indicator.error());

  set_level.Call(game_thread, *target, level);
  const int32_t added = get_level.Call(game_thread, *target) - current;
  Result<void> notice;
  if (added > 0) notice = ShowPickup(game_thread, *indicator, *article, added);
  return GrantResult{.added = added, .notice = std::move(notice)};
}

Result<int32_t> GiveHaze(ue::GameThread game_thread, int32_t amount) {
  if (amount <= 0) return Fail("the Haze amount must be positive");
  const auto target = GrantTarget(game_thread);
  if (!target) return std::unexpected(target.error());
  const auto& helper = Types().helper;
  const int32_t before = helper.haze.Call(game_thread, *target);
  if (static_cast<int64_t>(before) + amount > std::numeric_limits<int32_t>::max()) {
    return Fail("the grant would overflow the Haze balance");
  }
  helper.add_haze.Call(game_thread, *target, amount);
  return helper.haze.Call(game_thread, *target) - before;
}

}  // namespace cvap::cv
