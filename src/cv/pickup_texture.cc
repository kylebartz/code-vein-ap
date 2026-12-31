// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/pickup_texture.h"

#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <string>
#include <string_view>

#include "base/error.h"
#include "base/timing.h"
#include "cv/modules.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {

// The package and object tools/pickup_texture.py writes, and the surface's size
// (assets/README.md).
constexpr std::string_view kPackage = "/Game/CodeVeinAP/T_Archipelago";
constexpr std::string_view kObject = "T_Archipelago";
constexpr int32_t kSize = 512;

// Steam 1.53.93354 SDK, Texture2D.Blueprint_GetSizeX and GetSizeY. Their native reads
// PlatformData's size and returns 0 without it (research/native-ui.md, "A game-owned Texture2D").
// Package is CoreUObject's UPackage, the class of every loaded package (UE 4.18).
struct TextureTypes {
  ue::Declarations group{"pickup texture"};

  struct Texture : ue::Bind {
    explicit Texture(ue::Declarations& g) : Bind(g, "Texture2D") {}
    ue::MemberFunction<int32_t()> width{*this, "Blueprint_GetSizeX", {}};
    ue::MemberFunction<int32_t()> height{*this, "Blueprint_GetSizeY", {}};
  } texture{group};
  ue::Bind package{group, "Package"};
};

TextureTypes& Types() {
  static auto& types = *new TextureTypes;
  return types;
}

bool LiveTexture(ue::GameThread thread, ue::Object object) {
  const auto& types = Types();
  return ue::LiveObject(thread, object.Address()) && !ue::IsTemplate(object) &&
         ue::ClassOf(object) == ue::Class(types.texture.Type().Address());
}

// Only the package the tool writes: a top-level package of the expected name.
[[nodiscard]] Result<void> CheckIdentity(ue::GameThread thread, ue::Object texture) {
  if (!LiveTexture(thread, texture)) return Fail("the pickup texture is not a live Texture2D");
  if (ue::ObjectName(texture) != kObject) return Fail("unexpected pickup texture name");
  const ue::Object package = ue::Outer(texture);
  const auto package_class = ue::Class(Types().package.Type().Address());
  if (!ue::LiveObject(thread, package.Address()) || ue::ClassOf(package) != package_class ||
      ue::ObjectName(package) != kPackage || ue::Outer(package)) {
    return Fail("the pickup texture is not in its own package");
  }
  return {};
}

}  // namespace

ue::Declarations& PickupTextureDeclarations() { return Types().group; }

Result<PickupTextureStatus> CheckPickupTexture(ue::GameThread thread, const AssetLookup& lookup) {
  thread.Check();
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());

  const auto started = timing::Clock::now();
  const auto texture = lookup(thread, kPickupTextureAsset);
  const auto lookup_time = timing::Clock::now() - started;
  if (!texture) return std::unexpected(texture.error());
  PickupTextureStatus status{.lookup = lookup_time};
  if (!*texture) return status;
  if (const auto checked = CheckIdentity(thread, *texture); !checked) {
    return std::unexpected(checked.error());
  }

  status.found = true;
  // A getter runs game code, so each one is followed by the liveness check before the next use.
  constexpr std::string_view kExpired = "the pickup texture expired during the check";
  status.width = types.texture.width.Call(thread, *texture);
  if (!LiveTexture(thread, *texture)) return Fail(std::string(kExpired));
  status.height = types.texture.height.Call(thread, *texture);
  if (!LiveTexture(thread, *texture)) return Fail(std::string(kExpired));
  if (status.width != kSize || status.height != kSize) {
    return Fail(std::format("the pickup texture is {}x{}, expected {}x{}", status.width,
                            status.height, kSize, kSize));
  }
  return status;
}

Result<PickupTextureStatus> CheckPickupTexture(ue::GameThread thread) {
  return CheckPickupTexture(thread, &LoadAsset);
}

}  // namespace cvap::cv
