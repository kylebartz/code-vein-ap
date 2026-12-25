# Shop purchases and stock

Steam 1.53.93354. The [census](locations.md) supplies the authored rows. A product's key
is scoped by its trader. A product article can occur in several rows with different terms.

## Native purchase

`/Script/Extensions.ArticleAccessUIComponentBase:BuyItem` takes `ProductId`, `TradeCount`,
`TraderId`, out parameters `ReturnValue` and `ResultCode`, and `bGift`. The reflected
exec thunk at RVA `0x771E330` calls the implementation through the stub at `0x9783D0`.
The call instruction starts at thunk + `0x1BF`. The native body at `0x71B7310` writes
`ReturnValue = true` and `EShopResultCode::Succeeded` on completion. The observer copies the
successful call into a fixed buffer with the observation tick. A game-thread job resolves
one purchase per step. A full batch is queued before the next successful call is recorded.

On Steam 1.53.93354, the live declaration check matched the reflected `EShopResultCode`
entries `Succeeded = 0` and `InternalError = 10`. The hot-reload performance suite called
`BuyItem` on the class default object with empty product and trader names and count one.
Each of the 1,000 calls wrote `ReturnValue = false` and `ResultCode = InternalError`.

`TradeManager.TradeItemTableMap` maps `TraderId` to the table. The typed
`UDataTable::FindRow<STR_TradeItemInfo>` used by
`/Script/Extensions.TradeManager:GetRequiredResourceToBuy` returns a borrowed authored
row. The signature matches the call at RVA `0x6D072AA`. Its arguments are the table,
`ProductId` by value, an `FString` context by reference and a missing-row warning switch.
The observer reads `ProductArticle`, `TradePoint` and `ItemsToConsume` from this row.
`/Script/Extensions.TradeManager:GetTradeItemBuyingPrice` gives the Haze price.
`TradeManager.ShopStockListArray` holds `TradeStockListInfo` keyed by `TraderId` and
`TradeStockInfo` keyed by `ProductId`. The native decrement skips a negative
`NumberOfStock` and clamps finite stock to zero.

## Authored stock conditions

The census lists both `ArticleSaveNameForInStock` and `FlagNameForInStock` in
`STR_TradeSetInfo`. For example, `DT_TradeSet_WeaponShop.WeaponShop_LSwordB` specifies
`ArticleSaveNameForInStock = WAF_LargeSword_B` for the Zweihander row
`Weapon_LSwordB_1`. The ordinary weapon stock rows name an acquisition symbol in that
field. Some Blood Veil rows also specify a story condition in `FlagNameForInStock`.
The Iron Pipe Gold row puts three transformed Iron Pipe acquisition symbols in
`FlagNameForInStock`, joined with `&&`.

## Offline purchases

A disposable Underground Entrance save was continued Offline. The test harness used the
live shop component and called the native purchase function with in-game trader and product
names. It sampled the player's Haze and the trader's points before and after each call.
Each successful call produced one journal line, with the transaction's total price:

| Vendor | TraderId | ProductId | Article | Count | Price | Limited |
|---|---|---|---|---:|---|---|
| Coco | `NormalShop` | `Recovery2-1` | `DA_Item_Expendables_Recovery_2` | 1 | 1,000 Haze | yes |
| Murasame | `WeaponShop` | `Weapon_Sword_IronPipe` | `DA_WeaponArticle_Sword_IronPipe` | 1 | 5,000 Haze | no |
| Shang | `FieldTrader1` | `FieldTrader1-1-1` | `DA_Item_Expendables_Support_1` | 2 | 6 trade points | yes |

```text
journal ShopPurchase tick=1428 vendor=FieldTrader1 slot=FieldTrader1-1-1 article=DA_Item_Expendables_Support_1 count=2 limited=1 haze=0 trade_points=6 materials_count=0
```

An insufficient-Haze attempt and an attempt above the finite stock returned codes 1 and 9
respectively, with no payment or purchase line. The three types of payment represented in
the journal are Haze, trade points and article requirements. The sampled transactions used
Haze and trade points. The live suite also verifies the material calculation
against `DT_TradeItem_NonEssentailShop.NonEssential4`. Its authored
`ItemsToConsume` entry requires one Old-world Material per unit. For two units,
the shared price reader returned two. Adding one to that calculated count made
the live check reject three, and the suite passed again with two.

After an Offline Continue in a new process, Coco's row showed the earlier decrement
from three to two. The next purchase used the same `NormalShop / Recovery2-1` key and
left one. The stock count and observation tick change independently of the row key.

## Murasame's stock

The test compared inventory independently against the game progress query and against
`TradeManager:GetShopItems` after `TradeManager:UpdateShopStocks`. The cached
`ShopStockListArray` can contain hidden rows. A stock counter alone is insufficient
to establish visibility.

| Sample | Intervention | Copies owned | WAF flag | Visible after refresh |
|---|---|---:|---|---|
| Broadsword | Baseline | 0 | false | no |
| Broadsword | `set-flag WAF_Sword_B 1` | 0 | true | yes |
| Broadsword | Cleared the flag again | 0 | false | no |
| Hanemukuro | Baseline | 0 | false | no |
| Hanemukuro | `give` by asset path | 1 | true | — |
| Hanemukuro | Cleared `WAF_Sword_C` before refreshing | 1 | false | no |
| Hanemukuro | Restored `WAF_Sword_C` | 1 | true | yes |
| Zweihander | Baseline | 0 | false | no |
| Zweihander | Opened the Ruined City Center chest | 1 | true | yes |

The natural test used `St05_City_GameBP.BP_ItemBox2_317` and ordinary interaction input.
The acquisition write and the chest event were recorded together on tick 1699. The first
subsequent shop refresh exposed the row, which sold for 3,500 Haze.

```text
journal FlagSet tick=1699 name=WAF_LargeSword_B map=BoolMap old=0 new=1 setter=SetGameProgress
journal ChestOpened tick=1699 actor=BP_ItemBox2_317 ... article_0=DA_WeaponArticle_LargeSword_B ... flags=WAF_LargeSword_B
journal ShopPurchase tick=3470 vendor=WeaponShop slot=Weapon_LSwordB_1 article=DA_WeaponArticle_LargeSword_B count=1 limited=0 haze=3500 trade_points=0 materials_count=0
```

A second natural pickup pinned down the write order. At
`St02_Underpass_GameBP.BP_ItemBox_638`, a Frida read saw zero Queenslayer Greatswords
before opening. At entry to `AppSaveManager:SetGameProgress("WAF_LargeSword_A", true)`,
`WeaponComponent.Inventory` already contained one. The setter returned with one still
in inventory, and the chest and flag journals shared tick 2676. Inventory insertion
preceded the acquisition flag write in that path.

The sampled weapon rows follow their WAF flag. A direct grant also writes it. A player
can own an article independently of the stock rule, so a future suppression path must
also account for the acquisition flag when deciding how received items affect the shop.

## Coco's stock

In the same disposable save, `NormalShop.Support42-1` was absent from the catalogue at
`Reached_St05`. Setting `Reached_St06` and refreshing exposed it. The corresponding
`DT_TradeSet_NormalShop.NormalShop-St06-1` row names `Reached_St06` in
`FlagNameForInStock`. Coco's separate `DT_TradeSet_Coco` uses
`RelativeFriendshipRateForInStock` on its exchange sets. The relationship between that
value, the point balance and unlimited Ichor Blends remains open.

## Observer timing

On Steam 1.53.93354, the initial observer that queued directly averaged 4.2 µs over
three successful transactions. The fixed buffer reduced the observer's mean to 200 ns
and its worst to 400 ns across four requests, including one success and three rejections.
The first tick of that development probe's hot reload was 46.1 ms. After restoring a
clean disposable Underground Entrance copy, all 15 suites passed after hot reload.
The first tick took 45.0 ms and the 1,000 idle purchase calls averaged 20 ns in the
observer. The combined build with the restoration observer passed all 16 suites after
hot reload, with a 45.6 ms first tick and a 20 ns mean for 1,000 idle purchase calls.
The expanded shops suite uses `/Script/Engine.KismetStringLibrary:Conv_StringToName`
to resolve the same trader and row strings as the census. It validates the three sample
stock types and prices without buying anything. Adding one Haze to the reported price
made that suite fail at Coco's Recovery2-1 row (1,001 Haze instead of 1,000).

A second comparison kept the same process and fresh Offline save at the Underground
Entrance Mistle with Frida detached. Over 725 frames per sample, mean tick work was
8.9 µs with the shop tick omitted and 9.1 µs with it enabled after hot reload. Mean frame
time was 16.7 ms in both samples, with zero additional object-array walks. A timed
replay of Coco's Recovery2-1 purchase in a development probe took 300 ns in the
observer and 23.8 µs in the queued shop step, including its journal output. The
game spent 1,000 Haze and the journal recorded one purchase. The probe's component
search ran in its separate development command.

A development command replayed 65 successful Murasame Iron Pipe purchases in one tick.
The capped version logged 64 purchases. After queuing full batches, the journal recorded
all 65 under the same key, with 325,000 Haze spent in both runs.
The observer averaged 130 ns, with a worst call of 3.9 µs.

The final live suite reads the BuyItem address expectation from the same
`CVAP_EXPECT` row that sigscan uses. Increasing that RVA by one produced a shop-suite
failure. All 16 suites passed after restoring it and hot reloading.

## Open

*   Verify the Coco trading-point thresholds in play (#23).
*   Apply the stock rule to Archipelago receipts and investigate the shop UI (#23).
