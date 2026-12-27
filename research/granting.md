# Item granting and inventory

Steam 1.53.93354, Offline on a disposable Underground Entrance save. #14 builds on the
[development grant path](progress-flags.md) and the [article census](locations.md#keys).

## Identity and ownership

The stable key is the census package path. `AssetRegistryHelpers:GetAsset` loads the object
using the package path converted to a full Unreal object path. The mod reads and compares the
resolved article in the same game-thread operation. `ArticleID` and the display name can
collide. Neither identifies an inventory entry to the mod.

| Article kind | Current ownership on `/Script/Extensions` |
|---|---|
| Items | `CharacterHelper:GetItemCount` and `GetItemCountInStorage` on the player and article |
| Weapons / veils | `WeaponComponent` / `JinkakuComponent` on the player. Sum matching `Article` and `Count` across the reflected `Inventory` and `Storage` arrays. `Grind` and `DegenerationBuildType` distinguish upgrade and transformation variants. |
| Blood Codes / gifts | `CharacterHelper:IsAcquiredBloodCode` / `IsAcquiredKetsugi` return true for the acquired ability. |

On ordinary items, the census and `ItemArticleBase:GetCategory` classify the tested keys
and maps as `Item_Important` and vestige cores and parts as `Item_BloodCrystal`. These
and the two ability types have an ensure-owned grant. It checks the current inventory
including storage, or the ability's acquisition state, before calling a mutator.
A key's `ArticleFlagSymbol` records first acquisition. Setting `IAF_Important_Key_4` true
left the Ornate Key count at zero. The subsequent ensure added it and a repeat left it at one.
The flag neither establishes present ownership nor counts stackable copies. The
[shop stock rule](shops.md) and [placement check](checks-rcu.md) use their own evidence.
The Archipelago library tracks which receipts a save has applied.

## Awards

The untransformed award goes through `CharacterHelper:GetItemOrWeaponOrJinkaku` with
explicit count and `Grind`. The development command accepts equipment levels 0 through 10.
The item path reaches `ItemComponent:RPCServer_GainItem`:
the mod observed `ItemGained` on every sampled item award, including repeat stacks and a
stack sent to storage. Equipment used its own path and produced no `ItemGained` from that
RPC. `AcquireBloodCode` displays the game's acquisition dialog. `AcquireKetsugi` can
grant a gift before its Blood Code is owned and returns acquisition status.
The gift call itself is silent. A successful new gift uses the field HUD's
`NotifyItemGet` with its article, as do the normal pickup paths. `Utility:GetHUD` and
`Actor:GetComponentByClass` find the field indicator through its native base class.
The first implementation bound its Blueprint class at the first tick. It resolved during
hot reload and failed during a cold Continue before the HUD had loaded. The notification
now resolves the native interface at the first tick and checks the implementation on the
current field indicator at dispatch. See [engine.md](engine.md#blueprint-classes-when-they-load).
Direct Haze uses `CharacterHelper:AddExp`; the HUD callback was
`BP_PlayerIndicatorUIComponent_C:UpdateAddExpIndicator`.

| Sample | Award result and native notice |
|---|---|
| Regen Inducer / Queen Iron / Loss Shard (S) | Three copies each. The HUD received `NotifyItemGet` for sampled grants of each. |
| Heavy Axe | Three at +0 and two at +3 in addition to the original copy. |
| Queenslayer Thorn | Three at +0 and two at +4. |
| Hunter Vestige Part A / Berserker Vestige Core | One each, with a pickup notice. A repeated ensure kept each count at one. |
| Ornate Key / Map: Den of the Dead | One each, with a pickup notice. A repeated ensure kept each count at one. |
| Atlas | One acquired with the confirmation dialog. A repeated ensure after dismissal kept ownership at one. |
| Cleansing Light | One acquired. A repeated ensure kept ownership at one. |
| Regen Activation / Extension Factor | One consumable of each with a pickup notice. The persistent level grant is described in [regen.md](regen.md). |
| Haze | Balance increased by 1,234 and the HUD received +1,234. |

Both equipment notices used the field indicator. The replay at the development limit
added one +10 Heavy Axe and one +10 Queenslayer Thorn. Both notices had `Grind=10` and
the corresponding inventory counts increased at that level. An additional 200 Regen Inducers
all went to storage while the three carried copies remained. The inventory reads expose
that distinction, and each grant reports the actual change after the game's call. A Mistle
autosave and a cold Continue retained the sampled key, map, vestige part, core and gift.

## Timing

The command queue performs the read and mutation on the game thread. The grant requires a
settled Offline host field and a live player, rejects a running game scenario or direct
sequence, waits for a settled unfaded field, and checks the UI for an exclusive menu or
mouse-blocking widget. `UIManagerComponent:IsAnyExclusiveMenuOpen` rejected the Esc field menu.
It returned clear during the Blood Code acquisition dialog. In that dialog,
`BaseInputController:GetMouseEventBlockingMenu` returned the live `WDT_BuildDoneDialog_C`
instance and the guard refused the next grant until the dialog closed. The code checks again
after loading an article. Both reads use the current state and transition directly, independently
of the journal’s last tick. A checkpoint travel request left the host flow active while the
field was fading. The previous flow-only grant had reached the old pawn there. With
`UIHelper:GetFadeState` the grant was refused during that fade. All ten grant attempts
during the Bloodspring cutscene were refused with the cutscene reason. A forced death
refused the grant while the old pawn still existed and before `PlayerDied` was emitted.
The fade continued to block grants after the replacement pawn appeared. The next grant
succeeded once the new pawn was ready and the fade ended.

In the prologue the player character is `BP_Player_Tutorial_C`. On a disposable mod-created
Offline character (#76), three deliveries went to that pawn and its inventory read showed them.
A native `AppSaveManager:Save` there and a cold Continue left none of them, while the
character binding saved beside them recorded all three as applied. A checkpoint spawn to the
Underground Entrance replaced the pawn with `BP_Player_C` and the prologue's copies were gone
too. A dev grant to `BP_Player_C` survived the same spawn. The grant now waits while the
player is the prologue's class. With that wait, the three deliveries stayed in the library
through the prologue, went to `BP_Player_C` after the spawn and were still there after a
native save and cold Continue. Whether the game's own end of the prologue keeps the
prologue's inventory was not observed: the wait does not depend on it.

## Cost

The base and reviewed builds were tested on fresh copies of the same Entrance save.
After hot reload, each awarded three each of Regen Inducer, Queen Iron, Heavy Axe and
Queenslayer Thorn. The first tick took 44.5 ms at base and 46.6 ms with granting and
inventory. Across the same four commands the worst queued tick was 620.6 µs at base
and 883.3 µs with the new checks. Neither replay added object-array walks.

## Limited stacks

The census gives most stackable articles a carried cap (`MaxInventoryNumber`) and lets the rest go
to storage (`bSendableToStorage`). Needle of Unity (`DA_Item_GameSystem_TeleportToHost`) is the only
non-unique article that can't go to storage, and its cap is 1, so a request for three can't be
met. On Steam (#18, [Extended rooms](ap-test-rig.md#extended-rooms)):

| Request | Game result | Delivery |
|---|---|---|
| Three Needles with one carried | None added: 1 carried, 0 stored | Held as temporary ("the game did not give the item"), retried at the next safe point and on reconnect, none added each time |
| Two Activation Factors with two carried (development `give`) | "Added 2 of 2 (1 sent to storage)": carried 2 → 3, stored 0 → 1 | Not a delivery; a full grant split between carried and storage |

`CharacterHelper:ConsumeItem` on the carried Needle returned true but left it carried, so room for
a partial grant (one of three) couldn't be made; that case has only the portable tests.

The progress journal's `ItemGained` line for the refused request said `count=3`:
`RPCServer_GainItem`'s observer records the count requested, not the count added. Delivery measures
the inventory instead, so it isn't affected.

## Open

*   #76 gives received items through the library's per-save receipt tracking and the
    [native stack policy](../docs/scope.md#internal-structure-interfaces-to-build)
    ([save.md](save.md#delivery-budget)). The 200 stored copies were a full grant. A partial grant
    is logged and counted as applied, but none has been observed in the game, and no storage cap
    has been measured.
*   The journal's `ItemGained` count is the request ([Limited stacks](#limited-stacks)); a reader
    that needs the added count should take it from the inventory.
*   The acquisition effects of DLC entitlements and special non-pool articles were outside
    the sample. Remnants consumed by a vanilla door or restoration may need the corresponding
    durable world state when replaying unique receipts.
