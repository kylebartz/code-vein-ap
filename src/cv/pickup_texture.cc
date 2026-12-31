// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/pickup_texture.h"

#ifdef CVAP_DEV
#include <chrono>
#endif
#include <cstdint>
#include <expected>
#include <format>
#include <string>
#include <string_view>

#include "base/error.h"
#ifdef CVAP_DEV
#include "base/timing.h"
#endif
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
constexpr std::string_view kExpired = "the pickup texture expired during the check";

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

struct Size {
  int32_t width = 0;
  int32_t height = 0;
  bool expired = false;
};

// A getter runs game code, so each one is followed by the liveness check before the next use.
Size ReadSize(ue::GameThread thread, ue::Object texture) {
  const auto& types = Types();
  Size size{.width = types.texture.width.Call(thread, texture)};
  if (!LiveTexture(thread, texture)) return {.width = size.width, .expired = true};
  size.height = types.texture.height.Call(thread, texture);
  size.expired = !LiveTexture(thread, texture);
  return size;
}

// The identity first, so no getter runs on another object; then the size.
[[nodiscard]] Result<Size> CheckTexture(ue::GameThread thread, ue::Object texture) {
  if (const auto checked = CheckIdentity(thread, texture); !checked) {
    return std::unexpected(checked.error());
  }
  const Size size = ReadSize(thread, texture);
  if (size.expired) return Fail(std::string(kExpired));
  if (size.width != kSize || size.height != kSize) {
    return Fail(std::format("the pickup texture is {}x{}, expected {}x{}", size.width, size.height,
                            kSize, kSize));
  }
  return size;
}

}  // namespace

ue::Declarations& PickupTextureDeclarations() { return Types().group; }

Result<ue::Object> PickupTexture(ue::GameThread thread, const AssetLookup& lookup) {
  thread.Check();
  if (const auto ready = Types().group.Ready(); !ready) return std::unexpected(ready.error());

  const auto texture = lookup(thread, kPickupTextureAsset);
  if (!texture) return std::unexpected(texture.error());
  if (!*texture) return Fail("the pickup texture is not installed");
  return CheckTexture(thread, *texture).transform([&](Size) { return *texture; });
}

Result<ue::Object> PickupTexture(ue::GameThread thread) {
  return PickupTexture(thread, &LoadAsset);
}

#ifdef CVAP_DEV
Result<PickupTextureStatus> CheckPickupTexture(ue::GameThread thread, const AssetLookup& lookup) {
  thread.Check();
  if (const auto ready = Types().group.Ready(); !ready) return std::unexpected(ready.error());

  const auto started = timing::Clock::now();
  const auto texture = lookup(thread, kPickupTextureAsset);
  const auto lookup_time = timing::Clock::now() - started;
  if (!texture) return std::unexpected(texture.error());
  PickupTextureStatus status{.lookup = lookup_time};
  if (!*texture) return status;
  const auto size = CheckTexture(thread, *texture);
  if (!size) return std::unexpected(size.error());
  status.found = true;
  status.width = size->width;
  status.height = size->height;
  return status;
}

Result<PickupTextureStatus> CheckPickupTexture(ue::GameThread thread) {
  return CheckPickupTexture(thread, &LoadAsset);
}
#endif

}  // namespace cvap::cv
