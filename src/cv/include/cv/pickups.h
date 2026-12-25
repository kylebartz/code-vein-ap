// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Ground item pickups (FieldTriggerItemBase, about 500 locations): the declarations of the native
// class every item on the ground derives from. Its Blueprint subclasses (BP_FieldTriggerItem_C,
// BP_FieldTriggerItemWithin_C) add nothing the mod reads, and load only with a level, so they
// aren't bound (docs/standards/game-types.md).
#ifndef SRC_CV_INCLUDE_CV_PICKUPS_H_
#define SRC_CV_INCLUDE_CV_PICKUPS_H_

#include <array>
#include <cstdint>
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

struct PickupHooks {
  memory::Address input = 0;
  memory::Address hold = 0;
};
[[nodiscard]] PickupHooks SeenPickupHooks();

// Calls the item class's cancel path on its default object, which returns Update immediately.
[[nodiscard]] Result<void> CallPickupInputIdle(ue::GameThread game_thread, int calls);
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
