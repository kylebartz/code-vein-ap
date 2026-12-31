// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Ground item pickups (FieldTriggerItemBase, about 500 locations): the declarations of the native
// class every item on the ground derives from. Its Blueprint subclasses (BP_FieldTriggerItem_C,
// BP_FieldTriggerItemWithin_C) add nothing the mod reads, and load only with a level, so they
// aren't bound (docs/standards/game-types.md).
#ifndef SRC_CV_INCLUDE_CV_PICKUPS_H_
#define SRC_CV_INCLUDE_CV_PICKUPS_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "base/error.h"
#include "base/memory.h"
#include "ue/declare.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// A weapon's build, which a ground item may give with it: the game's
// EArmamentDegenerationBuildType, FieldTriggerItemBase.DegenerationType. Values as the game has
// them (research/engine.md, "Enums"); its MAX values are left out.
enum class ArmamentDegenerationBuildType : uint8_t {
  kNone = 0,
  kLightWeight = 1,
  kHeavyWeight = 2,
  kSharpen = 3,
  kKetsugiSpecialization = 4,
  kSuckSpecialization = 5,
  kElementalFireProperty = 6,
  kElementalIceProperty = 7,
  kElementalThunderProperty = 8,
  kVenomStatusAilmentProperty = 9,
  kStunStatusAilmentProperty = 10,
  kVanishStatusAilmentProperty = 11,
  kSlowStatusAilmentProperty = 12,
};

// What a ground placement's pickup gives (docs/scope.md, "Reward disclosure and acquisition").
// The rule applies to the placement's release (ReleaseDecide) and to a forced finish (Force); a
// replaced placement's Force becomes the game's cancel until where it gives is observed.
enum class GroundAward : uint8_t {
  // The game's own article, notice and flags.
  kVanilla,
  // The interaction, animation and persistent hold stay native; the one gain the release makes
  // for the placement's own article is withheld (research/pickups.md, "Award boundary"). Only the
  // persistent hold write that follows is evidence of the pickup.
  kReplace,
  // The release becomes the game's cancel, so the placement stays where it is, and the field
  // popup shows `reason`.
  kRefuse,
};

// A placement by its catalog key, `level` and `actor` as LocationTaken names them. The strings
// have static storage: the input hook compares against them.
struct GroundRule {
  std::string_view level;
  std::string_view actor;
  GroundAward award = GroundAward::kVanilla;
  std::u16string_view reason;
};

// The Underground has 27 ground locations including the optional Coin
// (research/checks-rcu.md, "Underground catalog"). Only published rules are active.
inline constexpr std::size_t kMaxGroundRules = 27;

// The rules for the placements the AP layer tracks, on the game thread once a tick before the
// game's input can reach a pickup; at most kMaxGroundRules. They replace the previous tick's,
// and a save load, an unload, a new game and a reload clear them, so an unlisted placement or a
// stale character's is vanilla.
void SetGroundRules(ue::GameThread game_thread, std::span<const GroundRule> rules_now);

struct PickupHooks {
  memory::Address input = 0;
  memory::Address hold = 0;
};
[[nodiscard]] PickupHooks SeenPickupHooks();

// Calls the item class's cancel path on its default object, which returns Update immediately.
[[nodiscard]] Result<void> CallPickupInputIdle(ue::GameThread game_thread, int calls);
// Runs the input hook's observers, without the game's original, `calls` times for each of three
// releases of the item class's default object, each timed as its own hook: against three
// randomized placements that each compare to its name's end (a vanilla pickup's release in a
// randomized field); refused by the third, renamed to the object's own name, with every name
// compared in place (the first release after a load); and the same with the names found before.
// Leaves the rules, the found names and the hook's state as they were.
[[nodiscard]] Result<void> CallPickupReleaseIdle(ue::GameThread game_thread, int calls);
// Calls the setter on its ownerless default object, for which the native guard returns early.
[[nodiscard]] Result<void> CallPickupHoldIdle(ue::GameThread game_thread, int calls);

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::ArmamentDegenerationBuildType> {
  using E = cvap::cv::ArmamentDegenerationBuildType;
  static constexpr std::string_view kName = "EArmamentDegenerationBuildType";
  static constexpr std::array<EnumValueName<E>, 13> kValues = {{
      {E::kNone, "None"},
      {E::kLightWeight, "LightWeight"},
      {E::kHeavyWeight, "HeavyWeight"},
      {E::kSharpen, "Sharpen"},
      {E::kKetsugiSpecialization, "KetsugiSpecialization"},
      {E::kSuckSpecialization, "SuckSpecialization"},
      {E::kElementalFireProperty, "ElementalFireProperty"},
      {E::kElementalIceProperty, "ElementalIceProperty"},
      {E::kElementalThunderProperty, "ElementalThunderProperty"},
      {E::kVenomStatusAilmentProperty, "VenomStatusAilmentProperty"},
      {E::kStunStatusAilmentProperty, "StunStatusAilmentProperty"},
      {E::kVanishStatusAilmentProperty, "VanishStatusAilmentProperty"},
      {E::kSlowStatusAilmentProperty, "SlowStatusAilmentProperty"},
  }};
};

#endif  // SRC_CV_INCLUDE_CV_PICKUPS_H_
