// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_PICKUP_TEXTURE_H_
#define SRC_CV_INCLUDE_CV_PICKUP_TEXTURE_H_

#ifdef CVAP_DEV

#include <chrono>
#include <cstdint>
#include <functional>
#include <string_view>

#include "base/error.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// The development texture package that tools/pickup_texture.py writes (research/native-ui.md,
// "A texture package"). Nothing outside the diagnostic loads it.
inline constexpr std::string_view kPickupTextureAsset = "CodeVein/Content/CodeVeinAP/T_Archipelago";

// Plain data: no reference to the texture outlives the check.
struct PickupTextureStatus {
  bool found = false;  // false when the lookup returned no object, as without the pak
  int32_t width = 0;
  int32_t height = 0;
  std::chrono::nanoseconds lookup{0};  // the load call alone
};

// Returns the object at a CodeVein/Content/ asset path, or null.
using AssetLookup = std::function<Result<ue::Object>(ue::GameThread, std::string_view)>;

// Looks the texture up once and checks its identity and size without changing it or keeping
// it. The caller checks the field first. The overload without a lookup uses GetAsset.
[[nodiscard]] Result<PickupTextureStatus> CheckPickupTexture(ue::GameThread thread,
                                                             const AssetLookup& lookup);
[[nodiscard]] Result<PickupTextureStatus> CheckPickupTexture(ue::GameThread thread);

// Resolved on the first tick.
[[nodiscard]] ue::Declarations& PickupTextureDeclarations();

}  // namespace cvap::cv

#endif
#endif  // SRC_CV_INCLUDE_CV_PICKUP_TEXTURE_H_
