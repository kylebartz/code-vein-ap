// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/shops.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/memory.h"
#include "cv/events.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

namespace cvap::cv {

// The game's BuyItem out values (research/shops.md, "Native purchase").
enum class ShopResultCode : uint8_t { kSucceeded = 0, kInternalError = 10 };

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::ShopResultCode> {
  static constexpr auto kName = "EShopResultCode";
  static constexpr std::array kValues = {
      ue::EnumValueName{cv::ShopResultCode::kSucceeded, "Succeeded"},
      ue::EnumValueName{cv::ShopResultCode::kInternalError, "InternalError"},
  };
};

namespace cvap::cv {

// Trade data and stock fields, reflected on Steam 1.53.93354 (research/shops.md).
struct ShopExchangeInfo : ue::Bind {
  static constexpr auto kName = "ItemExchangeInfo";
  explicit ShopExchangeInfo(ue::Declarations& group) : Bind(group, kName, Kind::kStruct) {}
  ue::Field<ue::Object> article{*this, "Article"};
  ue::Field<int32_t> count{*this, "ExchangeNumber"};
};

struct TradeStockInfo : ue::Bind {
  static constexpr auto kName = "TradeStockInfo";
  explicit TradeStockInfo(ue::Declarations& group) : Bind(group, kName, Kind::kStruct) {}
  ue::Field<ue::FName> product{*this, "ProductId"};
  ue::Field<int32_t> stock{*this, "NumberOfStock"};
};

struct TradeStockListInfo : ue::Bind {
  static constexpr auto kName = "TradeStockListInfo";
  explicit TradeStockListInfo(ue::Declarations& group) : Bind(group, kName, Kind::kStruct) {}
  ue::Field<ue::FName> trader{*this, "TraderId"};
  ue::Field<ue::TArray<ue::StructRef<TradeStockInfo>>> products{*this, "ProductStockList"};
};

namespace {

struct ShopTypes {
  ue::Declarations group{"shops"};
  ShopExchangeInfo exchange{group};
  TradeStockInfo stock{group};
  TradeStockListInfo list{group};

  struct TradeItemInfo : ue::Bind {
    explicit TradeItemInfo(ue::Declarations& group)
        : Bind(group, "STR_TradeItemInfo", Kind::kStruct) {}
    ue::Field<ue::Object> article{*this, "ProductArticle"};
    ue::Field<ue::TArray<ue::StructRef<ShopExchangeInfo>>> items{*this, "ItemsToConsume"};
    ue::Field<int32_t> points{*this, "TradePoint"};
  } row{group};

  struct TradeManager : ue::Bind {
    explicit TradeManager(ue::Declarations& group) : Bind(group, "TradeManager") {}
    ue::Field<ue::TMap<ue::FName, ue::Object>> tables{*this, "TradeItemTableMap"};
    ue::Field<ue::TArray<ue::StructRef<TradeStockListInfo>>> stocks{*this, "ShopStockListArray"};
    ue::StaticFunction<ue::Object(ue::Object)> get{
        *this, "GetTradeManager", {"WorldContextObject"}};
    ue::StaticFunction<int32_t(ue::Object)> price{*this, "GetTradeItemBuyingPrice", {"Article"}};
  } manager{group};

  struct ArticleAccess : ue::Bind {
    explicit ArticleAccess(ue::Declarations& group) : Bind(group, "ArticleAccessUIComponentBase") {}
    ue::MemberFunction<void(ue::FName, int32_t, ue::FName, ue::Out<bool>, ue::Out<ShopResultCode>,
                            bool)>
        buy{*this,
            "BuyItem",
            {"ProductId", "TradeCount", "TraderId", "ReturnValue", "ResultCode", "bGift"}};
  } access{group};
};

ShopTypes& Types() {
  static auto& types = *new ShopTypes;
  return types;
}

// Templated UDataTable row lookup, specialized for STR_TradeItemInfo. The empty context string
// is used only by the game's diagnostics. The returned row is borrowed (research/shops.md).
using FindTradeItemRow = memory::Address (*)(void*, ue::FName, const void*, bool);
FindTradeItemRow find_trade_item_row = nullptr;

ue::Object FindTable(ue::Object manager, ue::FName trader) {
  for (const auto entry : Types().manager.tables.Read(manager)) {
    if (entry.key == trader) return entry.value;
  }
  return {};
}

memory::Address FindRow(ue::GameThread game_thread, ue::Object table, ue::FName product) {
  game_thread.Check();
  if (!table) return 0;
  return find_trade_item_row(memory::Pointer(table.Address()), product,
                             ue::layout::kEmptyFString.data(), false);
}

std::optional<bool> Limited(ue::Object manager, ue::FName trader, ue::FName product) {
  const auto& types = Types();
  for (const auto list : types.manager.stocks.Read(manager)) {
    if (types.list.trader.Read(list) != trader) continue;
    for (const auto row : types.list.products.Read(list)) {
      if (types.stock.product.Read(row) == product) return types.stock.stock.Read(row) >= 0;
    }
  }
  return std::nullopt;
}

struct Purchase {
  uint64_t tick;
  ue::FName trader;
  ue::FName product;
  int32_t count;
  bool gift;
};

// Written by the game thread. The tick flushes each batch unless it fills sooner.
struct PendingPurchases {
  std::array<Purchase, 64> entries{};
  std::size_t size = 0;
};
PendingPurchases pending;

[[nodiscard]] Result<ue::Object> FindTradeManager(ue::GameThread game_thread) {
  const auto instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return Fail("no game instance");

  const ue::Object manager = Types().manager.get.Call(game_thread, *instance);
  if (!manager) return Fail("no trade manager");
  return manager;
}

[[nodiscard]] Result<ShopPurchase> ReadPurchase(ue::GameThread game_thread, ue::Object manager,
                                                const Purchase& purchase) {
  const ShopTypes& types = Types();
  const memory::Address row =
      FindRow(game_thread, FindTable(manager, purchase.trader), purchase.product);
  const std::optional<bool> limited = Limited(manager, purchase.trader, purchase.product);
  const ue::Object article = row == 0 ? ue::Object{} : types.row.article.Read(ue::Struct(row));
  if (!limited || !article) {
    return Fail(std::format("shop {} has no purchase data for {}", purchase.trader.Text(),
                            purchase.product.Text()));
  }

  ShopPurchase event{.vendor = purchase.trader.Text(),
                     .slot = purchase.product.Text(),
                     .article = ue::ObjectName(article),
                     .count = purchase.count,
                     .limited = *limited,
                     .materials = {}};
  if (purchase.gift) {
    event.trade_points = static_cast<int64_t>(types.row.points.Read(ue::Struct(row))) * event.count;
  } else {
    event.haze = static_cast<int64_t>(types.manager.price.Call(game_thread, article)) * event.count;
  }
  for (const auto item : types.row.items.Read(ue::Struct(row))) {
    const ue::Object material = types.exchange.article.Read(item);
    const auto units = static_cast<int64_t>(types.exchange.count.Read(item));
    event.materials.push_back({.article = ue::ObjectName(material), .count = units * event.count});
  }
  return event;
}

[[nodiscard]] Result<void> EmitPurchase(ue::GameThread game_thread, const Purchase& purchase) {
  const auto manager = FindTradeManager(game_thread);
  if (!manager) return std::unexpected(manager.error());
  auto event = ReadPurchase(game_thread, *manager, purchase);
  if (!event) return std::unexpected(event.error());
  Emit(game_thread, {.tick = purchase.tick, .data = std::move(*event)});
  return {};
}

}  // namespace

// The queued lambda is stored in std::function. A named namespace keeps its RTTI
// independent of the build directory.
namespace shop_detail {

// Copies the batch into a job that emits one purchase per step. Leave the original batch
// intact if the queue is unavailable.
[[nodiscard]] static Result<void> QueuePurchases() {
  if (pending.size == 0) return {};
  const auto calls = std::span(pending.entries).first(pending.size);
  std::vector<Purchase> batch(calls.begin(), calls.end());
  const auto queued = ue::QueueOnGameThread(
      "shops: ShopPurchase",
      [batch = std::move(batch), next = std::size_t{0}](ue::GameThread thread) mutable {
        entry::Run("shop purchase", [&] { return EmitPurchase(thread, batch.at(next)); });
        return ++next == batch.size() ? ue::Step::kDone : ue::Step::kMore;
      });
  if (!queued) return queued;
  pending.size = 0;
  return {};
}

}  // namespace shop_detail

namespace {

[[nodiscard]] Result<void> RecordPurchase(ue::Object /*component*/, ue::FName product,
                                          int32_t count, ue::FName trader, ue::Out<bool> succeeded,
                                          ue::Out<ShopResultCode> code, bool gift) {
  if (!ue::IsGameThread() || count <= 0 || !succeeded.Read() ||
      code.Read() != ShopResultCode::kSucceeded) {
    return {};
  }
  if (pending.size == pending.entries.size()) {
    const auto queued = shop_detail::QueuePurchases();
    if (!queued) return queued;
  }
  pending.entries.at(pending.size++) = {
      .tick = ue::TickCount(), .trader = trader, .product = product, .count = count, .gift = gift};
  return {};
}

using BuyHook = ue::NativeHook<decltype(ShopTypes::ArticleAccess::buy), &RecordPurchase, true>;

}  // namespace

void SetTradeItemRowFinder(memory::Address finder) {
  find_trade_item_row = memory::Function<FindTradeItemRow>(finder);
}

ue::Declarations& ShopDeclarations() { return Types().group; }

Result<void> InstallShopHooks(const gml::mod::Host& host) {
  if (find_trade_item_row == nullptr) return {};
  const auto hooked = BuyHook::Install(host, Types().access.buy);
  if (!hooked) return std::unexpected(hooked.error());
  return {};
}

void OnShopTick(ue::GameThread game_thread) {
  game_thread.Check();
  if (pending.size != 0) entry::Run("shops", &shop_detail::QueuePurchases);
}

void ForgetShopHooks() { BuyHook::Forget(); }

#ifdef CVAP_DEV
memory::Address ShopPurchaseImplementation() { return BuyHook::Target(); }

Result<void> CheckShopData(ue::GameThread game_thread) {
  const auto manager = FindTradeManager(game_thread);
  if (!manager) return std::unexpected(manager.error());

  struct Sample {
    std::u16string_view trader;
    std::u16string_view slot;
    std::string_view article;
    bool limited;
    int64_t haze;
    int64_t points;
  };
  // Authored slots and independently measured payments (research/shops.md, "Offline purchases").
  static constexpr std::array kSamples = {
      Sample{.trader = u"NormalShop",
             .slot = u"Recovery2-1",
             .article = "DA_Item_Expendables_Recovery_2",
             .limited = true,
             .haze = 1000,
             .points = 0},
      Sample{.trader = u"WeaponShop",
             .slot = u"Weapon_Sword_IronPipe",
             .article = "DA_WeaponArticle_Sword_IronPipe",
             .limited = false,
             .haze = 5000,
             .points = 0},
      Sample{.trader = u"FieldTrader1",
             .slot = u"FieldTrader1-1-1",
             .article = "DA_Item_Expendables_Support_1",
             .limited = true,
             .haze = 0,
             .points = 3},
  };
  for (const Sample& sample : kSamples) {
    const auto trader = StringToName(game_thread, sample.trader);
    if (!trader) return std::unexpected(trader.error());
    const auto product = StringToName(game_thread, sample.slot);
    if (!product) return std::unexpected(product.error());

    const auto actual = ReadPurchase(game_thread, *manager,
                                     {.tick = 0,
                                      .trader = *trader,
                                      .product = *product,
                                      .count = 1,
                                      .gift = sample.points != 0});
    if (!actual) return std::unexpected(actual.error());
    if (actual->article != sample.article || actual->limited != sample.limited ||
        actual->haze != sample.haze || actual->trade_points != sample.points ||
        !actual->materials.empty()) {
      return Fail(
          std::format("shop {} slot {} resolved to {}, limited {}, {} Haze, {} points, "
                      "{} material entries",
                      actual->vendor, actual->slot, actual->article, actual->limited, actual->haze,
                      actual->trade_points, actual->materials.size()));
    }
  }
  // DT_TradeItem_NonEssentailShop.NonEssential4 consumes one Old-World Material per copy.
  const auto trader = StringToName(game_thread, u"NonEssentialShop");
  if (!trader) return std::unexpected(trader.error());
  const auto product = StringToName(game_thread, u"NonEssential4");
  if (!product) return std::unexpected(product.error());

  const auto exchange =
      ReadPurchase(game_thread, *manager,
                   {.tick = 0, .trader = *trader, .product = *product, .count = 2, .gift = true});
  if (!exchange) return std::unexpected(exchange.error());
  if (exchange->materials.size() != 1) {
    return Fail("NonEssentialShop / NonEssential4 should consume one type of material");
  }
  const ShopMaterial& material = exchange->materials.front();
  if (material.article != "DA_Item_Expendables_ReplaceNonEssential_1" || material.count != 2) {
    return Fail(
        std::format("NonEssentialShop / NonEssential4 requires {} x{}, expected two "
                    "Old-World Materials for two units",
                    material.article, material.count));
  }
  return {};
}

Result<void> CallShopPurchaseIdle(ue::GameThread game_thread, int calls) {
  game_thread.Check();
  const memory::Address implementation = BuyHook::Target();
  if (implementation == 0) return Fail("the purchase implementation isn't hooked");
  const auto buy = memory::Function<BuyHook::Fn>(implementation);
  void* const component = memory::Pointer(Types().access.DefaultObject().Address());
  for (int i = 0; i < calls; ++i) {
    bool succeeded = true;
    ShopResultCode code = ShopResultCode::kSucceeded;
    buy(component, {}, 1, {}, &succeeded, &code, false);
    if (succeeded || code != ShopResultCode::kInternalError) {
      return Fail("the worldless purchase should return InternalError");
    }
  }
  return {};
}
#endif

}  // namespace cvap::cv
