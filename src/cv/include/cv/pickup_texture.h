// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_PICKUP_TEXTURE_H_
#define SRC_CV_INCLUDE_CV_PICKUP_TEXTURE_H_

#ifdef CVAP_DEV
#include <chrono>
#include <cstdint>
#endif
#include <functional>
#include <string_view>

#include "base/error.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// The texture package that tools/pickup_texture.py writes (research/native-ui.md, "A texture
// package"). Label rows require it.
inline constexpr std::string_view kPickupTextureAsset = "CodeVein/Content/CodeVeinAP/T_Archipelago";

// Returns the object at a CodeVein/Content/ asset path, or null.
using AssetLookup = std::function<Result<ue::Object>(ue::GameThread, std::string_view)>;

// The texture for one label row. The caller has checked GrantTarget. Looks the texture up anew
// each time and checks its identity and size as CheckPickupTexture does; the mod keeps nothing
// between rows. The result is valid for the current game-thread operation only: the caller
// checks it again before each use. The overload without a lookup uses GetAsset.
[[nodiscard]] Result<ue::Object> PickupTexture(ue::GameThread thread, const AssetLookup& lookup);
[[nodiscard]] Result<ue::Object> PickupTexture(ue::GameThread thread);

#ifdef CVAP_DEV
// Plain data: no reference to the texture outlives the check.
struct PickupTextureStatus {
  bool found = false;  // false when the lookup returned no object, as without the pak
  int32_t width = 0;
  int32_t height = 0;
  std::chrono::nanoseconds lookup{0};  // the load call alone
};

// Looks the texture up once and checks its identity and size without changing it or keeping
// it, reporting a missing texture as data. The caller checks the field first. The overload
// without a lookup uses GetAsset.
[[nodiscard]] Result<PickupTextureStatus> CheckPickupTexture(ue::GameThread thread,
                                                             const AssetLookup& lookup);
[[nodiscard]] Result<PickupTextureStatus> CheckPickupTexture(ue::GameThread thread);
#endif

// Resolved on the first tick.
[[nodiscard]] ue::Declarations& PickupTextureDeclarations();

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_PICKUP_TEXTURE_H_
