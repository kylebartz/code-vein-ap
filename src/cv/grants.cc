// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/grants.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "base/error.h"
#include "cv/flow.h"
#include "cv/modules.h"
#include "cv/pickups.h"
#include "cv/player.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// AssetRegistry.AssetData from the Dumper-7 SDK. GetAsset resolves the object path, loading the
// package on a miss. The remaining fields stay zero in the call's zeroed parameter block.
struct AssetData {
  ue::FName object_path;
};

}  // namespace cvap::cv

template <>
struct cvap::ue::Reflected<cvap::cv::AssetData> {
  using Argument = cv::AssetData;

  static std::string Name() { return "AssetData"; }

  [[nodiscard]] static Result<Shape> Check(Property property) {
    constexpr std::size_t kAssetDataSize = 0x50;  // Dumper-7 SDK, AssetRegistry.AssetData.
    const Result<Shape> checked =
        detail::CheckProperty(property, "StructProperty", kAssetDataSize, "AssetData");
    if (!checked) return checked;

    const Struct structure = detail::PropertyStruct(property);
    if (ObjectName(structure) != Name()) return Fail("expected AssetData");
    const std::optional<PropertyInfo> path = FindProperty(structure, "ObjectPath");
    if (!path || path->offset != 0) return Fail("unexpected AssetData.ObjectPath layout");
    return Reflected<FName>::Check(path->field);
  }

  static void Encode(std::span<std::byte> to, const Argument& value, const Shape& /*shape*/) {
    std::memcpy(to.data(), &value.object_path, sizeof(FName));
  }
};

namespace cvap::cv {

namespace {

// The item grant and blood code acquisition calls are from research/prior-art.md.
struct GrantTypes {
  ue::Declarations group{"grants"};

  struct KismetStringLibrary : ue::Bind {
    explicit KismetStringLibrary(ue::Declarations& g) : Bind(g, "KismetStringLibrary") {}
    ue::StaticFunction<ue::FName(ue::FString)> string_to_name{
        *this, "Conv_StringToName", {"inString"}};
  } strings{group};

  struct AssetRegistryHelpers : ue::Bind {
    explicit AssetRegistryHelpers(ue::Declarations& g) : Bind(g, "AssetRegistryHelpers") {}
    ue::StaticFunction<ue::Object(AssetData)> get_asset{*this, "GetAsset", {"InAssetData"}};
  } assets{group};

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
  } helper{group};

  ue::Bind article{group, "ArticleBase"};
  ue::Bind blood_code{group, "BloodCodeArticleBase"};
  ue::Bind gift{group, "KetsugiArticleBase"};
};

GrantTypes& Types() {
  static auto& types = *new GrantTypes;
  return types;
}

[[nodiscard]] Result<std::u16string> ArticleObjectPath(std::string_view asset) {
  // Census package IDs (research/locations.md) use CodeVein/Content/, Unreal mounts it at /Game.
  constexpr std::string_view kPrefix = "CodeVein/Content/";
  if (!asset.starts_with(kPrefix)) return Fail("expected a CodeVein/Content/ article asset path");
  asset.remove_prefix(kPrefix.size());
  if (asset.empty() || asset.front() == '/' || asset.back() == '/' || asset.contains("//") ||
      asset.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_/") !=
          std::string_view::npos) {
    return Fail("invalid article asset path");
  }

  const std::string_view name = asset.substr(asset.find_last_of('/') + 1);
  const std::string path = std::format("/Game/{}.{}", asset, name);
  // UE 4.18's NAME_SIZE (UObject/NameTypes.h) includes the terminator.
  if (path.size() >= 1024) return Fail("the article object path is too long");
  return std::u16string(path.begin(), path.end());  // package IDs in the census are ASCII
}

}  // namespace

ue::Declarations& GrantDeclarations() { return Types().group; }

Result<void> Give(ue::GameThread game_thread, std::string_view asset, int32_t count) {
  const GrantTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  if (const Result<void> offline = RequireOfflineField(game_thread); !offline) {
    return std::unexpected(offline.error());
  }
  const Result<Player> player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!*player) return Fail("no player character");

  const Result<std::u16string> path = ArticleObjectPath(asset);
  if (!path) return std::unexpected(path.error());
  const AssetData data{.object_path = types.strings.string_to_name.Call(game_thread, *path)};
  const ue::Object article = types.assets.get_asset.Call(game_thread, data);
  if (!types.article.Is(article)) return Fail(std::format("no article at {}", asset));

  const ue::Object character = player->Character();
  if (const bool blood_code = types.blood_code.Is(article); blood_code || types.gift.Is(article)) {
    if (count != 1) return Fail("give exactly one Blood Code or Gift per command");
    const bool acquired =
        blood_code
            ? types.helper.acquire_blood_code.Call(game_thread, character, article, true, false)
            : types.helper.acquire_gift.Call(game_thread, character, article, true);
    if (!acquired) return Fail("the game declined to acquire the article");
  } else {
    types.helper.grant.Call(game_thread, character, article, count,
                            ArmamentDegenerationBuildType::kNone, 0);
  }
  return {};
}

}  // namespace cvap::cv
