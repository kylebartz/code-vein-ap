# Randomized pickup and chest previews

This study covers the native prompt for ground items and chests on Steam 1.53.93354 (#91).
The [scope](../docs/scope.md#pickup-previews-and-acquisition) asks for the full randomized
item, its quantity where relevant and the recipient of another slot before a ground item is
taken or a chest is opened. The [pickup](pickups.md) and [chest](chests.md) notes cover the
award, and [granting.md](granting.md) covers the native acquisition notice. #103 owns the
production hook, the text generated from a seed, refresh in place and the remaining live cases.

## Player scenarios

Every prompt text below was supplied by a display-only probe. None came from a generated seed
or from `Lookup`. "Logged" is the probe's `ProcessEvent` log; "seen" is a screenshot (see
[Evidence](#evidence-and-cleanup)).

| Scenario | Supplied example text | Evidence |
|---|---|---|
| Contents not known yet, Add4 Awake MJ018 pickup | `Pick Up: item details pending` | logged and seen |
| Another slot's item, UC4 Awake MJ018 pickup | `Pick Up: Hookshot for Alice`, then taken | logged only |
| Own item with a count, first chest `BP_ItemBox2_1139` | `Open: Queen Iron ×3`, then opened | logged and seen |
| Long item and player names, Add2 Awake MJ018 pickup | 97 characters (below) | logged and seen |
| A real local reward is taken | native notice | Add4 and chest logged and seen; UC4 logged only |
| Delayed names, offline cache, missing data, travel, hot reload | | unverified, #103 |

## The vanilla prompt names nothing

**Status:** verified live on Steam 1.53.93354, Offline, disposable copy of #9's fresh save
after a checkpoint spawn to the Underground Entrance (`teleport 1 0`).

The prompt is `WDT_FieldTriggerMenu_C`, which `FieldTriggerBase` creates from its
`ActionButtonInfo` when the trigger is elected. Its text is only the action:

| Trigger | Text function (reflection path) | Vanilla text | Evidence |
|---|---|---|---|
| Ground item (`BP_FieldTriggerItem_C`) | `/Game/Environment/FieldGimmick/Blueprints/CoreAssets/BP_FieldTriggerItemBase.BP_FieldTriggerItemBase_C:GetActionButtonString` | `Pick Up` | logged (Add4, UC4, Add2) and seen |
| Item chest (`BP_ItemBox_C`) | `/Game/Environment/FieldGimmick/Blueprints/CoreAssets/BP_ItemChestBase.BP_ItemChestBase_C:GetActionButtonString` | `Open` | logged |
| Mistle | not traced | `Rest at Mistle` | seen only |

The package paths are from the pak index (`pakchunk0-WindowsNoEditor.pak`). A vanilla prompt
therefore never advertises the reward. The prompt has no icon, description or article input:
the widget shows one text line above the key glyph.

`/Script/Extensions.FieldTriggerBase:GetActionButtonString(Inputter) -> FText` has the flags
Event, BlueprintEvent and Const, and no Native flag (Dumper-7 SDK, reflection). The native
caller reaches the Blueprint override through `ProcessEvent`. The dump also lists overrides on
message, jukebox, lost-Haze and other triggers, which keep their text.

## Order and timing

**Status:** verified live, logged. A Frida probe hooked `ProcessEvent` and logged the call,
the original text (through `KismetTextLibrary:Conv_TextToString`) and the text shown. Times
are milliseconds since the probe attached.

| ms | Call |
|---:|---|
| 7630 | `FieldTriggerBase:OnElected` on `BP_FieldTriggerItem_Add4` |
| 7630 | `WDT_FieldTriggerMenu_C:Construct`, `OnStartOpening` |
| 7631 | `WDT_FieldTriggerMenu_C:OnOpen` |
| 7631 | `BP_FieldTriggerItemBase_C:GetActionButtonString`: `Pick Up` |
| later | no further logged `GetActionButtonString` while the player stays in range |

The text is read once per election, in the tick the menu opens, not every frame. At UC4 the
prompt closed and the trigger was elected again while the player slid off the ledge, and the
text was read a second time. Travel, respawn and a level reload were not observed.

## Refresh: observed behavior only

**Status:** partial. The probe called the native `FieldTriggerBase:UpdateActionButtonString`
with the player at 16738 ms while the supplied Add4 text was shown. Frida does not run its
listeners for calls made from inside another listener, so the probe could neither see nor
rewrite any `GetActionButtonString` call nested in that refresh. No call was logged.

| Screenshot | Time | Prompt |
|---|---|---|
| `08-add4-supplied-pending.png` | after the refresh call | still `Pick Up: item details pending` |
| `09-add4-after-update-vanilla.png` | about 12 s later, after the popup call at 27638 ms | `Pick Up` |

What restored the vanilla text, and when, is not established. Whether a native hook can
rewrite a refreshed prompt in place is #103's question.

## Supplying the text

**Status:** verified live, display only.

On leaving `GetActionButtonString`, the probe built a new `FText` with
`KismetTextLibrary:Conv_StringToText(inString)` and wrote it over the return value:

| Actor | Supplied text | Logged | Seen |
|---|---|---|---|
| `BP_FieldTriggerItem_Add4` | `Pick Up: item details pending` | yes | yes, box widened to fit |
| `FieldTrigger_Item_UC4` | `Pick Up: Hookshot for Alice` | yes | no screenshot |
| `BP_FieldTriggerItem_Add2` | `Pick Up: Progressive Bow of Light and Shadow Upgrade ×3 for Bartholomew_1234 (A Link to the Past)` | yes | yes, one line, about half the 4K width |
| `BP_ItemBox2_1139` | `Open: Queen Iron ×3` | yes | yes |

The log records the text returned to the game; only the screenshots show what the widget
drew. `×` rendered in the game font (seen). The 16-character player name is Archipelago's
maximum. No article, texture, inventory entry, flag or hold state was created or changed to
show the text. A display-only article or texture is not needed for this surface, and neither
is a pak.

The new `FText` holds one reference, which the caller takes over and releases with the return
value. The probe leaked the original text's reference. A production hook should assign through
the engine's `FText` copy so both counts stay right (#103).

## The award and its notice stay native

**Status:** verified live. UC4 and the chest were taken with the supplied text in place; Add4
was taken after its prompt had returned to `Pick Up`.

| Placement | Order after the press (logged) | Notice | Mod journal (host log) |
|---|---|---|---|
| Add4 | `ProcessInputButtonEvent` press and release, `NotifyItemGet`, menu `OnClose`, `ProcessFinish` 570 ms later | `Awake MJ018 x1` with its icon, seen | `LocationTaken`, `IAF_BuildUp_EnhanceBc_1` 0 → 1, persistent `State=true` |
| UC4 | the same, release at 8245 ms, `NotifyItemGet` 1 ms later | logged only | `LocationTaken`, no flag change, persistent `State=true` |
| `BP_ItemBox2_1139` | `Server_SetChestState` twice 500 ms apart, `SpawnContents`, then `OnElected`, `ProcessInputButtonEvent`, `NotifyItemGet` and `ProcessFinish` on `BP_FieldTriggerItemWithin_C_0` in one tick | `Heavy Axe x1` with its icon, seen | `ChestOpened`, `DA_WeaponArticle_Hammer_B` ×1, `WAF_Hammer_B` |

The spawned contents actor never asked for its prompt text, so the chest preview is the
chest's own prompt. Supplying text changed nothing in the interaction, the award or the
observers. Replacing a reward with another slot's item still needs the M4 suppression point.
Showing that item needs nothing in the inventory.

The field indicator's `BP_FieldIndicatorUIComponent_C:ShowPopupMessage(Message, Duration,
bPlaySound)` returned false (logged) while the prompt was open, and nothing was seen. It is no
fallback for previews.

## The `Lookup` contract

**Status:** library contract at game-mod-libs `e64ae13` (`archipelago/SPEC.md`, "Location
contents"; `LocationContents` in `location_cache.h`). Not exercised; #103 tests it on a seed.

`Lookup` gives the item ID and name, the receiving slot, its name and game, `own_world` and the
progression, useful and trap flags. It gives no count. The count of this world's item comes from
the shared item table's `count` ([data contract](../data/README.md)). A remote item has no count
in Archipelago. The cache is per seed and slot, works offline once the slot has connected, keeps
an empty name until the data package arrives, and a damaged file is not used at all.

| Case | Proposed text | Status |
|---|---|---|
| Own item, name known | `<action>: <name> ×<count>` (no `×1`) | unverified |
| Remote item, names known | `<action>: <item> for <player>` | unverified |
| Contents cached, item name empty | `<action>: item details pending`, with `for <player>` when known | unverified; refresh is #103 |
| No cached contents for this seed and slot | `<action>: no Archipelago data` | unverified |
| Location already collected | the scope's collected state (#95) | unverified |

A text never falls back to the vanilla article or to another seed's or slot's data. Keep the
game's action word from the original text.

## Reuse for shops

The display path does not carry over: shop slots are a list widget with names, icons and prices
([shops.md](shops.md)), not a field trigger. These parts carry over: the `Lookup` text rules,
`FText` from `Conv_StringToText`, and the rule that a foreign item is shown and never placed in
the inventory. A shop slot shows an icon, so the display-only article and texture question in
the scope stays open there.

## Production candidates

Unverified; #103 chooses and measures one.

*   Replace `Func` on the two Blueprint `UFunction`s with a mod thunk that runs the original and
    rewrites the return value, instead of a global `ProcessEvent` hook. The Blueprint classes
    load with the level and leave at the title and at garbage collection
    ([engine.md](engine.md#blueprint-classes-when-they-load)), so the binding and its undo would
    follow them.
*   Hook the native caller of `GetActionButtonString` and rewrite after it.

## Evidence and cleanup

Evidence is kept private in the worktree's ignored `local/pickup-ui/`: the probe
(`pickup-ui.js`), its logs (`p1-observe-add4.log` to `p9-chest.log`), the mod's `host-log.txt`,
the restore logs, and the screenshots in `local/pickup-ui/screenshots/`, named for what they
show (`05-add4-vanilla-pick-up.png` to `17-chest-notice-heavy-axe.png`). The full-screen
shots are the 4K desktop downscaled to 1920×1080; `06` and `07` are full-resolution crops of the
prompt.

Seen only, with no log behind it: the Mistle text, the box widening, single-line layout, the `×`
glyph, the Add4 and chest notices' text and icons, and the refresh table above. Logged only,
with no screenshot: everything at UC4 after its supplied text, including its notice call.

The run used a disposable copy of `issue9-fresh` with the deployed development build and no
`archipelago.cfg`. Afterwards Code Vein and Frida were stopped. `SaveGames` (six files),
`Config` and the folder list under `Saved` matched the pre-run manifests, and the seven deployed
files matched their hashes. The mod's `SaveGames.cvap-backup` of the disposable save was moved
aside with the run's save. The tunnel, lock and desktop were released.

## Open

Issue #103 owns these.

*   The production hook, its cost, and rewriting a prompt that is already shown.
*   The `Lookup` cases on a generated seed: delayed data package, offline cache, missing cache
    and a collected location.
*   Travel, a return to the title and hot reload with the hook installed.
