// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/inventory.h"

#include <array>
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
#include "cv/article.h"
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

// Article categories and equipment records from the Steam SDK (research/granting.md).
enum class ItemCategory : uint8_t { kImportant = 1, kBloodCrystal = 2 };

template <const std::string_view& EntryName>
struct EquipmentEntry : ue::Bind {
  static constexpr std::string_view kName = EntryName;
  explicit EquipmentEntry(ue::Declarations& group) : Bind(group, kName, Kind::kStruct) {}
  ue::Field<ue::Object> article{*this, "Article"};
  ue::Field<int32_t> count{*this, "Count"};
  ue::Field<int32_t> grind{*this, "Grind"};
  ue::Field<ArmamentDegenerationBuildType> build{*this, "DegenerationBuildType"};
};

inline constexpr std::string_view kWeaponInventory = "WeaponInventoryInfo";
inline constexpr std::string_view kWeaponStorage = "WeaponStorageInfo";
inline constexpr std::string_view kVeilInventory = "JinkakuInventoryInfo";
inline constexpr std::string_view kVeilStorage = "JinkakuStorageInfo";

template <const std::string_view& InventoryName, const std::string_view& StorageName>
struct Equipment : ue::Bind {
  Equipment(ue::Declarations& group, std::string_view name)
      : Bind(group, name), inventory_entry(group), storage_entry(group) {}

  EquipmentEntry<InventoryName> inventory_entry;
  EquipmentEntry<StorageName> storage_entry;
  ue::Field<ue::TArray<ue::StructRef<EquipmentEntry<InventoryName>>>> inventory{*this, "Inventory"};
  ue::Field<ue::TArray<ue::StructRef<EquipmentEntry<StorageName>>>> storage{*this, "Storage"};
};

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::ItemCategory> {
  static constexpr auto kName = "EArticleCategory";
  static constexpr std::array kValues{
      ue::EnumValueName{cv::ItemCategory::kImportant, "Item_Important"},
      ue::EnumValueName{cv::ItemCategory::kBloodCrystal, "Item_BloodCrystal"}};
};

namespace cvap::cv {
namespace {

struct InventoryTypes {
  ue::Declarations group{"inventory"};

  struct AssetRegistryHelpers : ue::Bind {
    explicit AssetRegistryHelpers(ue::Declarations& g) : Bind(g, "AssetRegistryHelpers") {}
    ue::StaticFunction<ue::Object(AssetData)> get_asset{*this, "GetAsset", {"InAssetData"}};
  } assets{group};

  struct CharacterHelper : ue::Bind {
    explicit CharacterHelper(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<int32_t(ue::Object, ue::Object)> count{
        *this, "GetItemCount", {"target", "ItemArticle"}};
    ue::StaticFunction<int32_t(ue::Object, ue::Object)> stored{
        *this, "GetItemCountInStorage", {"target", "ItemArticle"}};
    ue::StaticFunction<bool(ue::Object, ue::Object)> blood_code{
        *this, "IsAcquiredBloodCode", {"target", "Article"}};
    ue::StaticFunction<bool(ue::Object, ue::Object)> gift{
        *this, "IsAcquiredKetsugi", {"target", "Article"}};
  } helper{group};

  struct ItemArticle : ue::Bind {
    explicit ItemArticle(ue::Declarations& g) : Bind(g, "ItemArticleBase") {}
    ue::MemberFunction<ItemCategory()> category{*this, "GetCategory", {}};
  } item{group};

  ue::Bind weapon{group, "WeaponArticleBase"};
  ue::Bind veil{group, "JinkakuArticleBase"};
  ue::Bind blood_code{group, "BloodCodeArticleBase"};
  ue::Bind gift{group, "KetsugiArticleBase"};
  Equipment<kWeaponInventory, kWeaponStorage> weapons{group, "WeaponComponent"};
  Equipment<kVeilInventory, kVeilStorage> veils{group, "JinkakuComponent"};
};

InventoryTypes& Types() {
  static auto& types = *new InventoryTypes;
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

template <typename Entry>
int64_t EquipmentCount(const Entry& fields, ue::TArray<ue::StructRef<Entry>> entries,
                       ue::Object article, std::optional<int32_t> level) {
  int64_t count = 0;
  for (const auto entry : entries) {
    if (fields.article.Read(entry) != article) continue;
    if (level && (fields.grind.Read(entry) != *level ||
                  fields.build.Read(entry) != ArmamentDegenerationBuildType::kNone)) {
      continue;
    }
    count += fields.count.Read(entry);
  }
  return count;
}

template <typename Component>
[[nodiscard]] Result<InventoryCount> CountEquipment(ue::GameThread game_thread, ue::Object player,
                                                    const Component& type, ue::Object article,
                                                    std::optional<int32_t> level) {
  const auto component = FindComponent(game_thread, player, ue::Class(type.Type().Address()));
  if (!component) return std::unexpected(component.error());
  if (!type.Is(*component)) return Fail("the player has no equipment component");
  return InventoryCount{
      .carried =
          EquipmentCount(type.inventory_entry, type.inventory.Read(*component), article, level),
      .stored = EquipmentCount(type.storage_entry, type.storage.Read(*component), article, level)};
}

}  // namespace

ue::Declarations& InventoryDeclarations() { return Types().group; }

Result<Article> LoadArticle(ue::GameThread game_thread, std::string_view asset) {
  const InventoryTypes& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  const auto path = ArticleObjectPath(asset);
  if (!path) return std::unexpected(path.error());
  const auto name = StringToName(game_thread, *path);
  if (!name) return std::unexpected(name.error());

  const ue::Object article =
      types.assets.get_asset.Call(game_thread, AssetData{.object_path = *name});
  if (types.weapon.Is(article)) return Article{.object = article, .kind = ArticleKind::kWeapon};
  if (types.veil.Is(article)) return Article{.object = article, .kind = ArticleKind::kVeil};
  if (types.blood_code.Is(article)) {
    return Article{.object = article, .kind = ArticleKind::kBloodCode};
  }
  if (types.gift.Is(article)) return Article{.object = article, .kind = ArticleKind::kGift};
  if (!types.item.Is(article)) return Fail(std::format("no supported article at {}", asset));

  const ItemCategory category = types.item.category.Call(game_thread, article);
  if (category == ItemCategory::kImportant || category == ItemCategory::kBloodCrystal) {
    return Article{.object = article, .kind = ArticleKind::kUniqueItem};
  }
  return Article{.object = article, .kind = ArticleKind::kItem};
}

#ifdef CVAP_DEV
Result<ue::Object> LoadAsset(ue::GameThread game_thread, std::string_view asset) {
  const InventoryTypes& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  const auto path = ArticleObjectPath(asset);
  if (!path) return std::unexpected(path.error());
  const auto name = StringToName(game_thread, *path);
  if (!name) return std::unexpected(name.error());
  return types.assets.get_asset.Call(game_thread, AssetData{.object_path = *name});
}

#endif
Result<InventoryCount> CountArticle(ue::GameThread game_thread, ue::Object player, Article article,
                                    std::optional<int32_t> level) {
  const InventoryTypes& types = Types();
  switch (article.kind) {
    case ArticleKind::kWeapon:
      return CountEquipment(game_thread, player, types.weapons, article.object, level);
    case ArticleKind::kVeil:
      return CountEquipment(game_thread, player, types.veils, article.object, level);
    case ArticleKind::kBloodCode:
      return InventoryCount{
          .carried = types.helper.blood_code.Call(game_thread, player, article.object) ? 1 : 0};
    case ArticleKind::kGift:
      return InventoryCount{
          .carried = types.helper.gift.Call(game_thread, player, article.object) ? 1 : 0};
    case ArticleKind::kUniqueItem:
    case ArticleKind::kItem:
      return InventoryCount{
          .carried = types.helper.count.Call(game_thread, player, article.object),
          .stored = types.helper.stored.Call(game_thread, player, article.object)};
  }
  return Fail("unsupported article");
}

Result<InventoryCount> ReadInventory(ue::GameThread game_thread, std::string_view asset) {
  const auto before = InFieldNow(game_thread);
  if (!before) return std::unexpected(before.error());
  if (!*before) return Fail("load a save first");
  const auto article = LoadArticle(game_thread, asset);
  if (!article) return std::unexpected(article.error());
  const auto after = InFieldNow(game_thread);
  if (!after) return std::unexpected(after.error());
  if (!*after) return Fail("the save changed during the asset load");

  const auto player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!*player) return Fail("no player character");
  return CountArticle(game_thread, player->Character(), *article);
}

}  // namespace cvap::cv
