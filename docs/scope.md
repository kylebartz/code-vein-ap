# Scope

What the Code Vein Archipelago randomizer is meant to be, what it randomizes, and what has to be
built for it. Written 2026-12-22 from the research in [`research/`](../research/) (notably
[prior-art.md](../research/prior-art.md)) and game-mod-libs' Archipelago
[specification](https://github.com/kylebartz/game-mod-libs/blob/main/archipelago/SPEC.md).

This is the plan, not a record: when a decision here changes, change this file. Open questions
are marked **Decide** and listed together at the end; settled ones are under
[Decided](#decided).

## The end goal

A player adds Code Vein to an Archipelago multiworld like any supported game:

1.  They generate a seed with our **apworld** (`codevein.apworld`), choosing options in a YAML.
2.  They install the **client mod** into the Steam game, start a new game, and connect to the
    room from inside the game.
3.  Every pickup, chest, boss, vestige restoration, NPC gift and shop slot is a **check**. Taking
    one sends whatever the seed put there: possibly another player's item. The vanilla item is not
    given.
4.  Items for this world arrive from anywhere in the multiworld and are given to the character
    with an in-game notice. Progression items (boss Seals, keys, maps, access items) gate the
    world, so the player depends on the multiworld.
5.  Reaching the goal (by default, beating the final boss) is reported to the server.

**Aim: as randomized as the game allows without breaking it.** The world order is as open as the
story-order study ([below](#how-open-can-the-world-be)) shows to be safe. Anything the study shows
breaks the game stays vanilla, or becomes an option clearly marked as risky.

It has to be correct the way the library defines it: no lost checks, no item given twice, saves
bound to one slot, offline play that catches up later. The mod is the whole client; there is no
separate Python client to run. Players can optionally follow their slot in PopTracker.

### v1 (first public release)

*   The base game, Steam build 1.53.93354 (the current one), single player, multiplayer off.
*   Checks: ground items, chests, bosses (kills and rewards), vestige pickups and restorations,
    NPC gifts and quests (missable ones marked), shops; options for Mistles, areas reached, gift
    purchases and Gift mastery.
*   Randomized: everything those checks hold in vanilla, Blood Codes, and the progression items the
    mod adds (boss Seals; access and Mistle items if the study allows them).
*   Logic: vanilla area order with boss Seals as the floor; open order where the study allows it.
*   The Depths (option, on by default).
*   Goals: defeat the final boss, or every boss (boss rush). DeathLink both ways, as an option.
*   Partner off by default (option), online play disabled, auto-equip (option).
*   Native acquisition notices, Archipelago icons and connection controls.
    Prefer Code Vein widgets, then native Unreal widgets. Use a custom overlay only where needed.

### Later

In rough order: entrance randomization (if the study allows it), the three Tower of Trials DLCs,
ending-specific goals, weapon upgrade scaling, traps (v2), Microsoft Store
build, further integration with shop lists, dialogs and menus. Each gets its own
section here before work starts.

### Not planned

*   Online co-op or matchmaking while connected to Archipelago ([Multiplayer](#multiplayer)).
*   Enemy or boss randomization. Clanzion's Party Randomizer 2 already does it, as a pak mod;
    compatibility with it is a "maybe later", not a goal.
*   Consoles, and anything that redistributes game files.

## What is a check (locations)

A **location** is a place in the game that holds one thing once. Each has a stable Archipelago
ID, a name, a region and an access rule. The mod uses a **game key** to match an event in play
to a location in the table. For example, the actor path identifies a ground item even when
another pickup gives the same article.

The observer looks for evidence that the player took the location.

*   The flag journal (#6) reports changes to `UGameProgressFlagTable` through `SetGameProgress`
    and `SetGameProgressInt`. A pass every 5 s catches changes the hooks missed
    ([engine.md](../research/engine.md)). A boss defeat flag can identify a location. A pickup
    flag can tell us the player acquired an article, but several placements can share that flag.
*   Each placed `AFieldTriggerItemBase` has its own `HoldState`. For pickups, #7 correlates the
    hold-state save, the flag change and the item grant, and records when the actor path becomes
    available. The [RCU replay](../research/checks-rcu.md) checked the run-time keys against
    the census.

A trigger's `ProcessInputButtonEvent` only reports a button press. Every interactable shares it,
so it cannot confirm a pickup.

A location's key must be:

*   **unique** across the whole game: every area, the Depths, Home Base and the DLC;
*   **stable** across game updates and save loads (no addresses, no run-time object numbers);
*   **seen at run time** when the location is taken;
*   **readable from the game's files** without playing, so the location table can list every
    location;
*   **known before the vanilla item is given**, so M4 can replace it.

The same holds for an item's article: one ID per article, stable across builds, readable from the
files. The census of the game's files and the community's guides (#72,
[research/locations.md](../research/locations.md)) settled the candidates; #9 checks them in play:

*   **Ground items, vestiges, chests, unique enemy drops and Mistles: the actor path**, the level's
    package and the actor's name (`St02_Underpass_GameBP.BP_FieldTriggerItem_Add1`): unique on all
    849 placements, in the files, no address. A re-cooked level could rename its actors, but the
    game is no longer updated, so that is accepted. The pickup flags (`IAF_…`, `WAF_…`) are not
    keys: each is an article's `ArticleFlagSymbol`, set the first time the article is had, and 481
    placements share one with another. No placement authors `HoldStateFlagName`. The
    [RCU replay](../research/checks-rcu.md) confirmed the actor paths and the separate
    per-component hold evidence.
*   **Bosses and minibosses: `BossDefeatSymbol`**, a progress flag, unique on the 75 boss areas
    that have one. The final boss has none: its three areas in the Gaol of the Stagnant Blood are
    one fight, a variant per ending, and save no defeat flag (`bIsIgnoreSaved`); one location
    at most, or only the goal ([Goal](#goal)).
*   **An article's ID: its asset path** (`CodeVein/Content/Items/Category/BuildUpBc/
    DA_Item_BuildUp_EnhanceBc_1`), unique on all 1,394; the game's own `ArticleID` is shared by
    56.
*   Locations no level places (quests, NPC gifts, shops, Io's restorations, the starting gear)
    need a key of their own: a progress flag or the grant (#7).

### Kinds

| Kind | Game object | Detect | Count | Default |
|---|---|---|---|---|
| Ground item | `AFieldTriggerItemBase` (`ItemArticle`, `HoldState`) | hold state; `ItemComponent::RPCServer_GainItem` | 552 | on |
| Chest | `AItemChestBase` (`SpawnItemInfos`, `ChestState`) | `Server_SetChestState` (Opening → Opened) | 57 | on |
| Boss | `ABossAreaBase` (`BossAreaRewards`, defeat symbol) | `MulticastGainRewards` on the last phase; defeat flag | 78: 34 bosses, 44 minibosses | on |
| Vestige pickup | ground item, an article under `Items/Category/BloodCrystal/` | as ground items | 77 | on |
| Vestige restoration | Io’s `RestoreItem` Blueprint | same-tick reward and memory lookup ([research](../research/restorations.md)) | 53 (`DT_VestigeToMemoryResidue`) | on |
| NPC gift / quest | scenario scripts (Home Base talks, side quests) | progress flag | ~37 | on, missable ones off |
| Shop slot | Coco, Murasame, Shang ([Shops](#shops)) | purchase | 527 rows in 14 trade tables, to sort | on |
| Gift purchase | a gift learned at a Mistle ([Gifts](#blood-codes-and-gifts)) | the code's gift state | hundreds | off |
| Gift mastery | first mastery of an inheritable Gift | proficiency or material completion, to verify (#15, #130) | to count | off |
| Area reached | `Reached_St…` story flags | progress flag | ~15 | off |
| Mistle | `CheckPointBase` activation; Bloodsprings | its open/save event | 73 | off |
| Depths | the above, inside the 12 Depths and the DLC's 3 | as above | 202 in the 12, 42 in the DLC's 3, of the totals above (Mistles not counted) | on (`include_depths`) |
| Unique enemy drop | a placed enemy's `DropItemComponent` entry with a `DropProgressSymbol` (keys, two Regen Activation Factors, Depths keys), dropped once on the first kill | the drop; its symbol | 12 | **open**: a location like a ground item? |
| Other enemy drops | `DropItemComponent`'s weighted pools (`Spawned`, `Directed`) | n/a | | **not checks** (random, repeatable) |

Counts are the census's placements in the files (#72,
[research/locations.md](../research/locations.md), which has them per area), the DLC Depths and
the Tower of Trials included; the other rows are the community Manual's (771 locations in all),
until our own tables replace them. Level milestones remain a possible later check type.

### Names and groups

Location names follow the Dark Souls III world's style:
**`<area>: <vanilla item> - <where>`**, with a short area abbreviation and a few landmarks per area
so the descriptions stay short: `RCU: Heavy Axe - first chest`, `HP: Eagle Key - enemy near the
locked lever`, `HB: Queenslayer - Louis`. The abbreviations (RCU, RCC, DUT, HP, COSB, ROFS, AC,
COFF, COS, CS, PGO, PGC, GSB, HB for Home Base, and one per Depth) and landmarks are documented on
the apworld's locations page, as DS3 does. Quest locations are named for the first point the item
can be had without ending the quest.

Location **groups**, for YAML options like `exclude_locations` and `priority_locations`, as in
DS3: Prominent, Progression (vanilla key items), Boss Rewards, Miniboss Rewards, Vestiges,
Restorations, Shops, NPC Gifts, Missable, Depths, and one per area.

### Rules

*   **Missable** locations (quest steps that close, ending-dependent rewards, anything that can be
    lost for good) are **in the pool**, marked `missable` in the table and in the Missable group.
    What may go there is `missable_location_behavior`, as DS3 does it: `forbid_useful` (default:
    filler only), `allow_useful`, `do_not_randomize` (vanilla item). Later, an `allow_progression`
    value, for players who accept the risk. Every missable location records why it's missable, so
    the list stays reviewed (in [coverage.md](coverage.md)).
*   A location that depends on story choices gets the logic of its earliest safe point; if no point
    is safe it is missable.

### Remotely checked locations

Another player can use `!collect` to receive their items from our world while we are looking
at a pickup. Our own `!release` can check every remaining location here. The room controls
when these commands are available. Shared slots and host actions can also change the checked
set. Follow the [library's collected state](../research/ap-test-rig.md#remote-checks) for
each active randomized location regardless of the cause.

*   Reconcile on field load, connection, reconnect and during play. Bound the work per tick
    and recheck `Collected(location)` at interaction. A fresh offline client may only know
    local checks until it reconnects.
*   Hide a checked ground pickup or leave it inert. Clear its prompt by placement key so the
    other Awake MJ018 stays available. Keep a checked chest's `Open` prompt and normal opening
    animation. Withhold the vanilla award and never repeat a reward or notice. Leave the
    saved opening to the game. Avoid charging for a claimed shop item.
*   A checked boss reward leaves the fight, story, memory and goal intact. Defeating Oliver
    still requires playing the fight. Never infer a defeat, Mistle activation or quest
    completion from a reward check.
*   A remote update alone creates no local pickup, grant or send notice.
    Report actual local checks to the library even if they race the update. Apply items only
    through the library's delivery paths, including own-slot items sent by the server.

Test the room and tracker in #79. Verify Underground reward suppression in game in #95.

## What is randomized (items)

| Class | Items |
|---|---|
| Progression | boss Seals; area access and Mistle items (if open order); real keys (Eagle Key, Rusted Sluice Key, Moss-Covered Key, Ornate Key, Shoddy Key, …); Depths maps and keys; Regen Activation/Extension Factors; Successor vestiges (for ending goals); shop and facility unlocks (option) |
| Useful | weapons, Blood Veils, Blood Codes, vestige parts and cores, gift unlocks (option), upgrade materials (Queen Iron, Steel, Titanium, …) |
| Filler | consumables (cartridges, tonics, vaccines), Loss Shards (haze), Blood Beads, trading items |
| Traps | later: an ambush, a status effect, losing held haze |

*   Each game item maps to a game **article** (`UArticleBase` subclasses: `UItemArticleBase`,
    `UWeaponArticleBase`, `UBloodCodeArticleBase`, `UJinkakuArticleBase` for veils,
    `UKetsugiArticleBase` for gifts), plus a count. Weapons and veils always arrive at **+0** in v1;
    an option to scale them to the area they came from is post-v1.
*   Items the mod invents (Seals, access, shop tiers) are **mod state**, not game articles: the mod
    derives them from the items the save has received (`received_items()`), so they roll back with
    the save and need no inventory slot.
*   **Unique items are granted idempotently** ("make sure the player has X"), as the spec asks: key
    items, maps, Blood Codes, vestiges and gift unlocks.
*   **Consumables** go into inventory for the player to use. This includes both kinds of
    [Regen Factor](#regen-logic) by default.
*   Starting gear: vanilla by default; `randomize_starting_gear` (option) randomizes the starting
    Blood Code, weapon and veil.

### Blood Codes and gifts

How it works in vanilla: a Blood Code gives stats, an equipment class and a list of **gifts**
(skills, `UKetsugiArticleBase`). A gift is learned at a Mistle for haze once its code is owned;
some gifts are locked until a **vestige** of that code is restored by Io at Home Base (vestiges
come in parts: a Core and Parts A–D). An inheritable Gift can be **mastered** for use with
other codes too.

What we randomize:

*   **Blood Codes** are items, in the pool by default. Their vanilla sources (bosses' memories,
    NPCs, vestige cores) become checks; the scripted grant is suppressed. Suppression after a memory
    is the risky part (the co-op mod: the boss's code is granted only after the memory, and
    `AcquireBloodCode` fails during cutscenes). Every source is tracked in
    [coverage.md](coverage.md) until it is reliably blocked.
*   **Vestige parts and cores** are items; each **restoration** at Io is a check (it can only happen
    once the parts were received, so it chains naturally).
*   **Gift unlocks** (option `randomize_gifts`): each gift is an item, "Gift: Blood Sacrifice". A
    gift whose item hasn't arrived can't be learned (the mod hides or greys it in the gift list).
    Receiving it either makes it learnable (`gift_unlock: purchasable`, keeps the haze economy) or
    learns it outright (`gift_unlock: learned`).
*   **Gift purchases** (option `gift_checks`, off): learning each gift the first time is a check,
    like a shop. Hundreds of locations, so off by default; with it on, the haze economy becomes part
    of progression.
*   **Gift mastery** (`gift_mastery_checks`, off by default, #130) checks the first time an
    inheritable Gift reaches full proficiency. Test both combat and Awake materials.
    Keep learning, mastery, receiving a Gift and restoring a Vestige independent. Show the
    outcome and recipient for each enabled decision in its own list before the player farms
    or spends resources, including the prerequisites of locked entries (#131).

### Auto-equip

Option `auto_equip` (as in the Dark Souls III world): a received item that can be equipped is
equipped at once, so each seed plays with whatever the multiworld hands over.

*   Which kinds is a set: `weapons`, `veils`, `blood_codes` (any combination; empty = off).
*   A weapon goes into the **main** weapon slot (`auto_equip_weapon_slot: main | sub | alternate`);
    a veil replaces the veil; a Blood Code becomes the active code.
*   Only **Live and Found** items equip. A catch-up batch (joining late, loading a save) equips
    nothing, or the whole binge would swap gear dozens of times; its summary says so.
*   It applies at the item's normal safe point (not loading, not in a cutscene, menu or mid-attack).
    If the game refuses (a requirement the active code doesn't meet), the item stays in the
    inventory and the notice says why.
*   Equipping is a side effect, never part of what was received: the item is applied
    (`mark_applied`) whether or not the equip worked, and nothing is ever unequipped by the mod.
*   Gifts are not equipped (their palette is the player's); a later `gifts` kind could fill an empty
    palette slot.

### Shops

| Vendor | Sells (vanilla) | How stock grows |
|---|---|---|
| Coco (Home Base) | consumables, materials; limited stock | story progress; trading points (~500 for unlimited Ichor Blends) |
| Murasame (Home Base) | weapons, Blood Veils; upgrades | items the player has **found** are added (some) |
| Shang | trades Old-World Materials for trading items | |

Shops in v1, behind `shop_checks` (on):

*   Each **shop slot** holding a limited or unique entry becomes a check: buying it once sends its
    item. Unlimited consumables stay vanilla. Once bought, the slot goes back to its **vanilla
    stock**, so no consumable disappears from the game. (An option to sell nothing instead may come
    later.)
*   Prices: option `shop_prices`.
    *   `vanilla` (default): the slot keeps the price of the vanilla entry it replaced.
    *   `by_category`: as the Dark Souls III randomizer does it (its `PermutationWriter.Price`). A
        slot's price is a random pick among the vanilla prices of the placed item's category
        (weapons, veils, consumables, materials, …). Progression items are priced by how late in the
        game they are found (DS3: 500 to ~6,700 souls, ±50%, halved for non-key items, rounded).
        Items of other games take the category of the vanilla item they replaced.
*   Opening a shop calls `hint_locations()` for its slots, so their receivers learn where their
    items are (spec: MAY).
*   Show the actual item, quantity, recipient, classification and full price before purchase
    (#132), including purchases for another player. Prefer the
    native shop list and description. Use an adjacent panel if the list cannot show them.
*   **Shop tiers as items** (option `shop_unlocks`): "Progressive Coco Stock",
    "Progressive Murasame Stock" replace the story steps that grow the stock; slots of a tier stay
    hidden until it is received.
*   Murasame's "found items join the stock" must follow what the save *received*, not the vanilla
    item of a location taken (which suppression must not unlock). The sampled weapon rows follow
    their `WAF_` acquisition flags. A direct grant can write the same flag. See
    [shop research](../research/shops.md#murasames-stock).

Coco's trading points, Shang's trades and Murasame's upgrades are later candidates (trading
milestones as checks).

## Progression and logic

### What the logic uses

| Gate | Enforced by | Default |
|---|---|---|
| **Boss Seals**: every story boss's mist wall needs its Seal | the mod blocks the mist wall and says which Seal is missing | on (decided) |
| Real keys, Depths maps and keys | the game itself | always |
| Regen count: later regions need a number of Regen Activation/Extension Factors ([below](#regen-logic)) | logic only | `regen_logic: normal` (`strict`, `off`) |
| **Area access items** ("Access: Crown of Sand") | the mod blocks the area's Mistles in the teleport menu and its entry points | if the study allows it |
| **Mistle items** ("Mistle: Artifice Tower"): teleport to a Mistle never activated | the mod adds it to the teleport list | if the study allows it |
| Shop tiers, gift unlocks | the mod hides entries | options |
| Level cap ("Progressive Level Cap": no leveling past N until received) | the mod blocks the level-up | option, off |

Every gate the mod enforces needs the same four things: a blocking point (a hook), a notice that
names the missing item, live unblocking when the item arrives mid-session, and a check that the
block can't trap the player (a Mistle or Home Base is always reachable).

Boss Seals are the floor: since bosses drive the story, Seals alone make every later area depend
on the multiworld, with no change to story order. They need one hook (the boss area's entry) and
no story-flag edits. Seals are for story bosses only; the Depths are gated by their maps.

### Regen logic

The game's heals are **Regeneration** charges. **Regen Activation Factors** increase healing per
charge, and **Regen Extension Factors** increase the number of charges. Vanilla applies each
upgrade when the player uses the factor from inventory. See the
[Regeneration research](../research/regen.md). The v1 pool uses the 13 factors in the
placement census: six Activation and seven Extension. These counts fit the supported
upgrade levels. A randomized player could reach Crown of Sand without any factors,
making later areas much harder. `regen_logic` makes the factors progression items and
tells the generator how many a region may expect:

*   `strict`: a region needs **every** factor a vanilla player would have collected before it.
*   `normal` (default): a region needs **about two thirds** of them, rounded down (the ratio is
    tuned in play-tests). For comparison, the Manual asks for 1 (Howling Pit), 2 (Dried-Up
    Trenches), 4 (Cathedral), then 6, 8, 10 … up to all 17 for the last area, which is close to
    `strict`.
*   `off`: factors are ordinary useful items; any region may come first.

The counts come from the placement table. Each factor's vanilla location gives its region.
Regions here are areas. With `open_mistles` they are the sub-regions between Mistles.
Logic counts factors received whether or not the player has used them.

By default the player decides when to consume each factor. Both unused articles
[survived a Mistle save and cold Offline Continue](../research/regen.md#unused-factors-after-cold-continue)
in carried inventory on Steam 1.53.93354, despite the article census's `bIgnoreSaving` value.

With `auto_use_regen_factors` enabled (off by default), apply the upgrade directly instead
of granting the consumable. Raise each level to at least the number of factors of its kind
received by this save. Repeating the same target leaves the level unchanged. In this mode
the client holds receipts beyond the supported levels as unsupported with the cap reason (#76).
The option arrives with the slot data. Until the slot has connected in the session, a factor
is held as temporary and given at the next connection.

### How open can the world be

Vanilla Code Vein is mostly linear. The world is **one persistent map** (`/Game/Maps/MainGame`)
with streamed stage sublevels; Home Base is a separate map. A Mistle teleport isn't travel but a
fresh spawn at any `(FieldID, PointIndex)` (`RequestPlayerSpawnToCheckPoint`), so the mod can put
the player anywhere. What stops arbitrary order is **story state**: ~200 ordered story symbols
(`DT_ProgressSymbol`'s MainProgress rows), from which each area's `ScenarioProgressLoader` picks
its layout (NPCs, bosses, doors, fog walls), plus cutscenes that move the player and set flags.

Evidence that some out-of-order play survives:

*   Speedrunners skip parts of the game: an early Cathedral of Sacred Blood skip, an "Ornate Key and
    Shoddy Key skip", and routes that skip Memories of the Player and the final journey.
*   The co-op mod sets story flags on a guest's world at run time (`SetGameProgress`, then
    `ScenarioProgressLoader:ReloadProgress`) and the world follows, in its limited tests.
*   In the Manual's regions, Ruined City Center already branches (to Dried-Up Trenches and the
    Howling Pit), and every Depths map opens its Depth at any time.

**The story-order study (R1)** decides how far to go. It is research, done before the logic is
written, and recorded in `research/story-order.md`:

1.  **Static**: decompile every story and scenario asset and list which progress symbols each one
    checks (`CheckGameProgress`) and sets (`SetGameProgress`), with what arguments. The co-op mod's
    story-audit pipeline (`storyscan` → `storydump` → `storyrisk`) does exactly this. The result
    is a graph per area: the symbols read when it loads, the symbols its events set, which
    transitions are cutscene-driven.
2.  **Dynamic**: with dev commands (teleport to a Mistle, set a flag, reload progress), enter each
    area at several story stages and record: does it load, are its NPCs, boss and doors right, does
    the boss fight finish and set its flag, does its outro and memory play, does the next area still
    work, does the ending still trigger.
3.  **Classify** each area, and each Mistle within it:
    *   **free**: can be entered at any point;
    *   **flags**: works if the mod first sets the symbols it reads (safe, known set);
    *   **ordered**: depends on earlier story events in ways the mod can't fake; stays in order.

What that buys, in steps (each an option, each only as far as the study allows):

| `world_order` | What it means |
|---|---|
| `vanilla` | story order, Seals gate bosses. Always available. |
| `open_areas` | after the prologue, every **free**/**flags** area is reachable once its Access item is received, through Home Base's teleport. The mod sets the area's symbols on first entry. **ordered** areas keep their place. |
| `open_mistles` | as above, plus Mistle items: start any area at any Mistle received, so areas can be played "backwards" from their end. Logic models each area as sub-regions between Mistles, with one-way shortcuts. |

### Entrance randomization

Possible in principle, and a stretch goal after `open_areas`. Transitions between stages are
streaming boundaries inside one map, and the mod can intercept the player crossing one and spawn
them at another area's entry (`RequestPlayerTeleport` / a Mistle spawn). That is the same mechanism
as `open_areas`, so it is safe exactly where the study says areas are **free** or **flags**.
Cheaper variants come first:

1.  **Mistle shuffle**: each Mistle's teleport destination is shuffled (with `open_mistles`).
2.  **Area entrance shuffle**: each stage-to-stage boundary leads to another area's entry.
3.  Door-level shuffle within areas: not planned (too many one-way and scripted doors).

## Goal

Option `goal`, both in v1:

*   `final_boss` (default): defeat the final boss. It saves no defeat flag (three boss areas, one
    per ending, each `bIsIgnoreSaved` with no `BossDefeatSymbol`; research/locations.md, "The
    final boss"), so the goal uses the fight end or an ending scenario symbol. That signal
    remains open for an ending playthrough.
*   `all_bosses` (boss rush): defeat every story boss; with `include_depths`, every Depths boss too.
    The status view shows how many are left.

Either is reported with `goal()`. A last-phase reward call is live evidence of a defeat.
Defeat symbols identify most arenas, but story advancement can imply a defeat and a Mistle
can reset a Depths symbol. Recovery of goal progress across loads still needs testing
([bosses.md](../research/bosses.md), [progress-flags.md](../research/progress-flags.md)).
Later, once their flags are known: a specific ending (Heirs, To Eternity, Dweller in the Dark,
which depend on how many Successors' vestiges are restored), "restore N vestiges", "defeat N
bosses".

## Partner and multiplayer

### Partner

Option `partner`, default **`none`** (decided): no AI partner in the field. The game supports
this already: a partner can be dismissed ("Stop Partnering" at Home Base, or at a Mistle) and
guides say no area forces one. The mod dismisses the partner when a save loads and blocks choosing
one, with a notice.
Why: a partner fights, draws aggro and revives the player, which makes difficulty logic
(Regen counts, level cap) meaningless, and partner scenes are more story to keep consistent.

*   `vanilla`: the game's own behaviour.
*   `passive` (later, if wanted): the partner follows and talks but doesn't fight or revive. Needs
    AI changes, so not v1.

R1 also checks for story segments that force a partner (they would get the partner back for that
segment only).

In the Underground preview (#118) `none` sets a chosen partner aside on entering the field and
after each pick (ResetBuddy, then the actor after the native menu's delay), with the notice; the
menu itself still opens. The story gives the Underground two partners whose setters run before or
without their scenes' flags, so the mod can't tell them from a pick yet: Oliver stays whenever he
is the partner, and Louis until e02100. Other fields, and dismissal on load outside the
Underground, come with their regions. The calls, the exceptions and what is still unobserved are in
[research/story-order.md](../research/story-order.md#partner).

### Multiplayer

Not an option: **online play is disabled while the mod runs on an Archipelago save**. Co-op hands
items and story flags between two saves, and the library binds a save to one slot. The mod
chooses offline at the title screen (`TitleMenuUIComponent:SetSelectedAppNetworkMode`) and
refuses distress signals and joining, with a notice. As a guard, it reads `AppSessionManager`'s
rescue-signal state, and while that isn't idle it applies no items and makes no checks. A pickup
the game gave meanwhile keeps its evidence and is reported once the session is quiet. The
Archipelago connection itself is the mod's own socket and is unaffected.

### DeathLink

Option `death_link`, both directions:

*   **Sending**: the mod sends one DeathLink bounce when it receives `PlayerDied`. The game calls
    `AIDataManager:OnPlayerDeath` once as the fade begins for a final combat or fall death.
    The mod queues the event with the tick of that call. A lethal combat hit can set
    `CharacterHelper:IsDying` even in solo play. An NPC partner can revive the player during
    that interval. A successful NPC revive produces no death call. The death message includes
    the cause when available. See the
    [death trace](../research/engine.md#detecting-the-players-death).
*   **Receiving**: a DeathLink starts the game's forced death sequence when gameplay is safe
    so the player drops haze and respawns at the last Mistle. A cutscene, load or menu defers
    it until the next safe point. The dev command exercised
    `CharacterHelper:TryExecuteDeath` with `IsForce=true`, and the game used
    `CharacterHelper:RequestTryExecuteDeath` for the observed fall. The network-driven path
    still needs verification.
*   The mod drops its own echoes, and a death it received is never sent back.

## Quality of life

The mod may carry small fixes so players need fewer other mods. Each is a client setting (in the
config file and settings UI, independent of the seed), off unless it's harmless, and
credited to where it came from. Candidates, none decided:

*   **Ultrawide and FOV** from [CodeVeinFix](https://github.com/PolarWizard/CodeVeinFix) (MIT):
    remove the pillarbox, set the aspect ratio, correct the FOV. Three signatures and a mid-hook; if
    CodeVeinFix itself is installed, the mod leaves these off and says so.
*   **Skip the title logos** (the co-op mod's `BP_TitleCreditUIComponent:Close`).
*   Others as players ask, each its own short entry here first.

These ride on the same packaging question as the mod itself ([Decide](#decide) 1).

## The apworld (`apworld/`)

Plain Archipelago world in Python, built to the "adding games" guide.

*   `items.py`, `locations.py`, `regions.py`, `rules.py`, `options.py`, `__init__.py`, web docs and
    a setup guide.
*   It **reads the shared data tables** (below); it does not hand-copy IDs.
*   Options (v1): `goal` (`final_boss`, `all_bosses`), `world_order`, `boss_seals`, `regen_logic`,
    `auto_use_regen_factors`, `include_depths`, `shop_checks`, `shop_prices`, `shop_unlocks`,
    `randomize_gifts`, `gift_unlock`, `gift_checks`, `gift_mastery_checks`, `mistle_checks`,
    `area_checks`,
    `randomize_starting_gear`, `level_cap`, `partner`, `auto_equip`, `auto_equip_weapon_slot`,
    `missable_location_behavior`,
    `excluded_location_behavior` (as DS3), `death_link`, plus Archipelago's standard ones (local and
    non-local items, start inventory, exclusions, priority). Post-v1: `weapon_upgrade_scaling`,
    traps, lock equipment (DS3 pairs it with auto-equip), selling nothing after a shop purchase.
*   `slot_data`: everything the mod needs to enforce the seed, with a format version: the options
    that change behaviour in the game, the data version the seed was made with (so the mod can
    refuse a seed it doesn't understand), and the seed's choices (shuffled destinations, if any).
*   Tests with Archipelago's world test framework: every location reachable in every option set, no
    item missing, no gate unreachable.

### First generated seed

Start with a packaged world, sample YAML and a reachable Oliver test goal (#77). Use a chest,
Oliver and a few [Ruined City Underground placements](../research/checks-rcu.md), including
`BP_FieldTriggerItem_Add4` and `FieldTrigger_Item_UC4`. These [Awake MJ018 pickups](../research/pickups.md)
share an article flag but count as separate checks. Expand to 27 ground items, six chests
and Oliver. Keep the four Mistles and Bloodspring optional and the scripted Berserker Core
separate. Oliver serves as a test goal only.

Keep [the fixed two-slot rig](../research/ap-test-rig.md) for repeatable delivery tests (#18).
Separately, generate a room with a scripted second player (#79). Check that an Underground
pickup sends the other slot an item, a remote check delivers an item in game, and PopTracker
updates both the map and progression. Test two identical receipts, reconnect and a second seed
with different active checks. Record any vanilla awards separately until M4 suppresses them.

### Player-facing prologue demo

The M3 room test (#79) can use diagnostic logs. For the M4 demo, a player with a configured
connection should be able to bind a new save, explore Underground, collect randomized
items, exchange them with another slot and defeat Oliver without a console, logs or development
commands. Suppress the original awards. For Oliver, show a centered native warning only when a
missing Seal blocks an entry attempt. Warn once through sustained pressure and again after
retreat and another denied attempt. Loading, resting at a Mistle, travel, reconnect, reload
and proximity alone stay silent. Allow entry as soon as the Seal arrives. Confirm goal
completion in game. Test the [UI](#ui) with PopTracker closed as well as connected.

The prologue playtest (#125) requires working native connection controls and a shared
acquisition queue. Review screenshots from the packaged Steam build before inviting testers.

*   Keep the Text Client closed. Start with PopTracker connected. Create a character,
    verify its seed and slot after a cold Continue and check the same pair when disconnected.
*   Verify the panel below the map, all three status labels and the dimmed dialog.
    Change the server, test a wrong seed, cancel and reconnect. Check for input leaking
    through the dialog and for duplicate controls on travel and return to title.
*   Exchange items in both directions. Fill the native stack and overflow it with mixed
    rewards. Confirm the order, recipient, quantity and inventory after reconnect and
    repeat visits. Check that canceled actions and unconfirmed sends stay silent.
*   Finish a real Oliver fight. Compare the goal and checks with the server after play.
    Repeat the connection, acquisition, gate and goal feedback checks with PopTracker closed.

## PopTracker pack (`poptracker/`)

Track active check locations and access requirements (#128). Show completion separately
from reachability. Use green for reachable in logic, yellow for a known route outside the
seed's logic (a sequence break), and red for blocked. Mark cleared, unknown and missable
checks distinctly. Provide text or shapes alongside color. A sequence break never justifies
a placement in the generator. Hide disabled checks and keep active checks excluded from
progression placement visible.

Support manual marking and direct Archipelago tracking. Rebuild from slot settings and
server check state on connection. Only use receipts that affect access, such as a required
Oliver Seal (#120), counting each index once. Omit ordinary reward tallies, location
contents and inventory estimates. Never scout the pool or include the solution in slot
data. Show unknown access on incompatible data. Verify reconnect and seed changes.

Draw each area's map from the game's own map-screen meshes, as its map screen shows it: floors,
walls, overlapping levels, Mistles, doors and ladders, no third-party artwork (#129). A
maintainer with the game renders a versioned, checksummed bundle. A ZIP for anyone else is
built with `--maps`, which takes only the bundle and fails on a missing or invalid one; without
it the pack keeps placeholder art, for tests and development only. A release ships neither:
`--public` packs Checks Only alone (#80).
Redistributing the drawn maps is a planning assumption, recorded as such with their
provenance, not a verified permission. Show only what is verified: no locks, directions or
requirements without evidence. Calibrate markers against census coordinates and observed
placements, including the approach and side of each wall, and record each override with its
reason. The Underground's first five are calibrated (#129, [research](../research/poptracker.md#map-calibration));
expand to all its checks next (#124); until then the pack is Checks Only.

Use the [Dark Souls III pack](https://github.com/TVV1GK/DS3_AP_Maptracker) as a reference for
map layout, [Lies of P](https://github.com/CaFlavien/Lies-of-P-Poptracker) for floor plans
and the [Zelda pack](https://github.com/StripesOO7/alttp-ap-poptracker-pack)
for boss logic and settings. Follow PopTracker's
[pack format](https://github.com/black-sliver/PopTracker/blob/master/doc/PACKS.md) and
[Archipelago callbacks](https://github.com/black-sliver/PopTracker/blob/master/doc/AUTOTRACKING.md#archipelago-interface).

## The client mod (`src/`)

### Systems it touches

| System | What the mod does | Known entry points (prior-art) |
|---|---|---|
| Engine core | find GObjects, the FName pool, `ProcessEvent`; call UFunctions by name; read properties by reflected offset | `ProcessEvent` is vtable index `0x3F` (Dumper-7 SDK); no ASLR, but Denuvo relocated function bodies behind 5-byte `jmp`s |
| Game state | the player pawn and its components, the game instance, whether a save is loaded, title vs field, loading, cutscene, menus open | `BP_Player_C` components (notes-2025), `CharacterHelper` |
| Save | which slot is loaded, new game vs continue, the save write, where saves live | `UAppSaveManager` (`SaveASync`, `SetGameProgress`); `%LOCALAPPDATA%\CodeVein\Saved\SaveGames\<account>\` |
| Progress flags | read and set story/`IAF_`/`WAF_` flags; watch them change; reapply to the world | `UGameProgressFlagTable` (`BoolMap`, `ValMap`); `ScenarioProgressLoader:ReloadProgress` |
| Checks | detect every location kind | flag setter; hold-state write (`HoldStateComponent:SetBooldata` for field items); `ItemComponent::RPCServer_GainItem`, `ChestBase::Server_SetChestState`, `BossAreaBase::MulticastGainRewards`, `RestoreItem`, [`ArticleAccessUIComponentBase:BuyItem`](../research/shops.md#native-purchase) |
| Vanilla suppression | stop the vanilla item at a randomized location, keep the pickup's animation and flag | `ItemComponent::RPCServer_GainItem` path; chest `SpawnItemInfos`; boss reward lists; scripted Blood Code grants |
| Granting | give any article, count and upgrade level; Blood Codes; vestiges; gifts; haze | `CharacterHelper::GetItemOrWeaponOrJinkaku`, `UpdateWeaponInventoryInfo`, `UpdateJinkakuInventoryInfo`, `AcquireBloodCode`, `UpdateAllBloodCodeStatus`, `HumanContextComponent::Client_AddExp` |
| Equipment | equip a weapon (main/sub slot), veil or Blood Code (auto-equip) | `WeaponComponent`, `JinkakuComponent`, `BloodCodeComponent` on the player (notes-2025); the functions to find |
| Gates | block boss mist walls, teleport entries, area entries, shop and gift entries, level-ups | `ABossAreaBase` entry, `CheckPointUIComponent` teleport list, shop and gift UIs (to find) |
| Travel | teleport to a Mistle or a point; detect stage boundaries | `RequestPlayerSpawnToCheckPoint(FieldID, PointIndex)`, `CharacterHelper::RequestPlayerTeleport` |
| Partner | dismiss and block | buddy component (`BuddyComponent`, "ActionNPC"), the partner menus |
| Online | force offline, refuse signals | `TitleMenuUIComponent:SetSelectedAppNetworkMode`; `AppSessionManager` rescue-signal state |
| Death | detect the player's death; kill the player | `AIDataManager::OnPlayerDeath` (hooked, #68; natural deaths and NPC revive checked in #10); `CharacterHelper::TryExecuteDeath` with `IsForce=true` (dev command) |
| Rendering/UI | show native acquisition feedback and connection status | field HUD `NotifyItemGet`, DX11 `Present` for fallback rendering |

Facts from the co-op mod to design around: UE4SS hooks on Blueprint functions don't register on
this game, and hooks on some functions Blueprints call (conversations, `IsAuthorization`,
`CheckGameProgress`) froze it, while native detours of the same functions were stable. Touching
actors still loading caused the `BitArrayIndex` assert. `ItemComponent::RPCClient_GainItem`
crashes with a weapon article.

### Internal structure (interfaces to build)

The plan. What is built so far, and the rules for each layer: [ARCHITECTURE.md](ARCHITECTURE.md).

```text
src/
  code_vein_ap.cc    OnInit / OnShutdown: wires the layers, nothing else
  base/              the boundaries: game memory, the entry functions and hooks, the error type
  build/             build detection (Steam vs Store), signatures, save path: the one place for
                     anything build-specific (AGENTS.md)
  ue/                engine layer, game-agnostic: FName, UObject iteration (with the load guard),
                     containers, declarations of the game's types resolved by reflection, typed
                     calls through ProcessEvent and hooks on native implementations, game-thread
                     task queue
  cv/                Code Vein facts, one module per system, each owning its declarations and
                     hooks: player, inventory, articles, flags, hold states, saves, triggers,
                     chests, boss areas, shops, gifts, equipment, travel, partner, online, death
  ap/                the integration: owns the gml::archipelago Client, maps locations and items,
                     runs the per-tick item budget, stores the binding, enforces gates, DeathLink
  ui/                acquisition notices, prompts, status and settings
  dev/               development commands (give, set flag, teleport, reload progress, kill, dump);
                     not in release builds
  data/              generated from the shared tables: location table, item table
```

The contracts between them:

*   **`ue`** knows nothing about Code Vein. It finds the game's classes, fields and functions by
    reflection from the declarations each `cv` module makes (`ue/declare.h`, checked at the first
    tick), so only GObjects, the FName pool and `ProcessEvent` need byte signatures, plus a short
    pattern inside a native function's thunk for each implementation the mod hooks: this is what
    keeps the mod working across builds. There is no `ProcessEvent` observer: the game's own C++
    calls a native function's implementation directly, so the hooks go there (research/engine.md,
    "Hooking a native function"). It's a candidate to move into game-mod-libs once it works.
*   **`cv`** modules expose typed handles (`cv::Player`, `cv::ProgressFlags`), events and commands
    only; their declarations and hooks stay inside them ([game-types](standards/game-types.md)).
*   **`cv` → `ap`: character save guard**, game thread only: the native `Save` and
    `SaveASync` entries ask the binding layer to prepare the character record. The guard can
    defer a save requested during an effect and receipt operation or reject an unsafe snapshot.
*   **`cv` → `ap`: events**, game thread only: `SaveLoaded{via}` (the flow's transition; the slot
    and the binding text come with the save binding), `SaveUnloaded{via}`, `NewGame`,
    `FlagSet{name, map, old, new, setter}` (a change only: a write of the value a flag holds is
    counted in `FlagWritesUnchanged{count,
    setter}`, and a load or a new game replaces the table without a `FlagSet`),
    `ItemGained{article, count, owner}` (from `ItemComponent:RPCServer_GainItem`),
    `LocationTaken{actor, level, vanilla article, hold, flags}`,
    `ChestOpened{actor, level, package, contents, hold, flags}` (one completed opening,
    including its spawned contents),
    `BossRewards{actor, level, defeat symbols, configured reward lists}`,
    `ShopOpened{vendor, slots}`, `EnteringArea`, `PlayerDied{character, level}`,
    `SafePoint{kind}`. Each carries the tick it was observed in (the hook's call, the flow read, or
    the pass that found it; `cv/events.h`), and dev's journal logs each as one line.
*   **`ap` → `cv`: commands**: `grant(article, count, level)`, `ensure_unique(article)`,
    `equip(article, slot)`,
    `mark_taken(location)` (collected locations), `suppress(location)`,
    `gate(kind, target, missing item)`, `teleport(field, point)`, `set_story(symbols)`,
    `kill_player()`, `notify(text, style)`.
*   **Item application** uses the library's `PendingItems()` within a per-tick budget. Wait for
    a live player in a settled field, outside loading screens, cutscenes, menus and dialogs.
    Log one summary per catch-up batch. Only the library tracks which deliveries this save has
    received. Spending an item does not make its receipt pending again.
*   **Own-world items** for the exact bound slot arrive at the first safe opportunity, even
    offline when the library has a verified item list and cached placement. Unknown placements
    wait for the server. While the game is unsafe, nothing is pulled and nothing is held. The
    prologue is unsafe: its character's inventory isn't saved. Hold a Found grant that fails or
    adds nothing by location with a reason (#98, #76). Two locations can award identical items.
    Each grants once, whether its server receipt arrives before or after retry. Budget encoded
    binding growth before applying effects.
*   **Stackable consumables** go through the native grant once per delivery, without a capacity
    check or a separate record of quantities owed. If the game accepts the grant but limits the
    quantity, log the requested and actual amounts, report the delivery as applied and accept
    the vanilla loss. Never retry a partially delivered stack. Hold an unsuccessful grant with a
    reason. A zero increase alone does not prove the game accepted a grant. Temporary holds are
    retried when the game returns to a safe state and on each new connection.
*   **Hot reload** (AGENTS.md) creates the Archipelago client in `OnInit`. State that must
    survive a reload lives in `host.State<T>()` as plain data. The character's live progress
    table supplies its binding after a reload.

### Save binding

The character progress table stores the library's complete encoded binding, together with the
character's effects. The native character save entry points prepare the record on the game
thread before the game snapshots either one. An older character file restores the older binding
with its effects. An Offline character created with the mod gets an unbound ID in its first
native save. Today, loading that character from disk verifies the ID. For the playable prologue,
verify persistence in place (#96) before enabling randomized checks or deliveries. A write to
the live table alone is insufficient. Keep randomized rewards unavailable until the character
is ready. Never convert a vanilla character. Save compatibility
depends on the mod's carrier format and the library's binding format. An unsupported version
or a damaged record disables Archipelago until a compatible, valid character file is loaded.
[Save binding research](../research/save.md) records the carrier, native boundary and measurements.

The check log and caches live in the `archipelago` folder alongside the Steam account
directories in `%LOCALAPPDATA%\CodeVein\Saved\SaveGames\`. Before the mod first writes to
an existing save folder, it copies that folder to the sibling `SaveGames.cvap-backup`.
Subsequent starts keep the initial backup.

### UI

**Native first.** Reuse a Code Vein widget when it fits. Otherwise try composing a widget
with Unreal Motion Graphics (UMG) using the game's fonts and styling (#90). Reserve Dear
ImGui on the D3D11 swap chain for surfaces that native widgets cannot support reliably.

#### Reward disclosure and acquisition

Preserve the game's reveal timing. The interaction determines when to reveal the reward.
The item received determines how to present it (#126). There is no visibility setting.

*   Leave ground and chest prompts at the native `Pick Up` and `Open`. Preserve animations.
    Standing nearby, canceling or opening a menu reveals nothing. Keep boss rewards hidden
    until victory and preserve scripted progression.
*   Show the full offer and recipient before a shop purchase. Gift and restoration lists
    identify the outcome of each randomized investment before the player commits resources.
*   When the character actually receives an item, preserve its native icon, quantity,
    animation, sound and any acquisition dialog (#127). A chest awarding a Blood Code would
    use the Blood Code dialog. Keep mandatory story sequences independent. See the
    [native notice tests](../research/granting.md). Sender names are optional.
*   For another player's item, wait for server confirmation of the local check and the
    item and recipient names from this seed and slot. Show one row in the right-hand
    acquisition stack with both full names, for example `Alice's Hookshot`
    (#107, #123). The prologue may use a neutral game icon. The native `×1` can stay
    permanently. Keep offline checks silent until confirmed. A replay,
    remote collection or repeated confirmation must never create another notice. Never
    insert a display item into inventory.

Use the same native queue, animation, sound and expiry for sends and receipts (#90, #107).
Check the active character before submission. On detach, discard only notices still in the mod.
Once submitted, leave visible and queued notices to the game, even across disconnect,
character change or mod reload. Let the game drain or discard its own page naturally.
Never retract, reorder or replay a submitted notice. Never add a second acquisition popup.

#### Archipelago commands

The prologue has no chat HUD, history or console. Use the standalone Archipelago Text
Client for optional commands. Defer the Lies of P-style interactive command console to
M6 (#92, #122). Keep connection controls and explicit player decisions in the game.

#### Title screen

After the mod initializes, show `Archipelago <mod version> · Mod loaded` in the free
lower-left corner above the game's version and DLC bar (#100). Match the native styling
and leave menu input alone. The label confirms that the local mod loaded even when no
server is configured. With a room configured it reads `Archipelago <mod version> · Choose
Offline` instead (#117). Show connection status separately.

#### Connection menus

The playable prologue includes connection controls (#97, #99). Keep Code Vein itself Offline.
Reuse the game's widgets, fonts, frames, selection glow, sounds and animations.
Make the connection flow work from all four entry points first. Then review each screen
in its own native menu against the intended design. The inventory mockup covers only the
in-game flow. Players click controls and type into text fields. The PC prologue needs no new category,
keybindings or controller navigation. Restore the original selection on Back or cancel.
Retain the config file for development and automated tests.

*   **New Game** uses native character creation and the normal first save. After verifying
    the persisted character ID, ask for server, slot and masked password. Validate the room
    and slot, show the seed and slot name, and ask the player to confirm the current binding
    proposal for that character. Keep AP checks and rewards disabled until binding succeeds.
    Cancel leaves the character saved and unbound. Let the player retry from that character
    without recreating it or manually reloading the title. A changed character, connection
    or proposal requires fresh confirmation. Never infer consent from the config.
*   **Load Game and Continue** use the native selection and resume paths. Keep all occupied
    slots visible in their original positions. After loading, verify the actual character's
    eligibility and binding before connecting or allowing AP play. Never switch characters
    silently or convert a vanilla save. Explain damaged, unverified or ineligible saves and
    return an ineligible Continue target to character selection.
    For a verified bound character, show the full seed and slot name together, read-only,
    even when disconnected. Use the character's binding even if the config names another
    slot. Show `Unbound` for an eligible character without a binding. Offer connection or
    server and masked password editing after verification. Prefill the last server.
    A bound character can play disconnected.
    **After the MVP**, revisit AP and Non-AP labels on save cards and showing the bound
    seed and slot before Load or Continue. The [native list](../research/save.md#load-menu-labels)
    does not establish AP identity.
*   **In game**, show a clickable Archipelago strip below the inventory map. Keep the
    map and its controls unobstructed. Show the icon, verified slot name, full seed and
    current Archipelago status. The inventory owns the mouse while open.
    Keep the background neutral. Put a small status dot immediately before the status
    word. Color both the dot and the word green for `Online`, yellow for `Connecting`
    (including retries) and red for `Offline`. Keep the Archipelago label visible so
    players can distinguish this status from Code Vein's own Offline mode.
*   **Settings** opens a native dialog over a dimmed inventory. Block clicks behind it.
    Use standard Unreal button clicks. A second mouse button held during a primary
    click needs no special handling. Ignore duplicate clicks from the same press and
    cancel on capture loss or a change of character.
    Keep server and masked password editable. Allow slot edits only before binding.
    Offer Connect, Reconnect, Disconnect and Back without a character reload. Explain
    password, unreachable server and seed mismatch errors without changing the binding.
    Retry drops automatically. A manual disconnect stops retries until the player connects.
    Use brief native notices for connection changes. Keep individual retries silent and
    leave normal gameplay free of a persistent connection overlay.

Mask passwords and keep credentials out of logs, chat and character saves. Where the library
requires a decision about binding, rollback or re-sync, present an explicit prompt with the
relevant consequences. Drive native dialogs carefully.
The co-op mod reported a freeze when hooking the decision path in `DialogBase`.

Later, add boss progress and shop integration to the native menus.

### Archipelago item icons

Use the standard Archipelago app icon for outbound pickup rows only
(`data/icon.png`, #135), including sends to other Code Vein players.
The mod requires the texture pak at startup. Install the whole ZIP before launching the game.
Keep the game’s icons and quantities for real gains. Each distinct confirmed
local send gets its own row even when two items have the same name. A pending check
has no row.

Other surfaces such as shop slots can use variants based on the Archipelago logo:

*   by **classification**: progression, useful, filler, trap (the flags `lookup()` gives);
*   by **kind of check** where the game's own icon would say more: shop slot, vestige, boss reward.

Sources and their terms, checked in Archipelago `9694ed35`:

*   `data/icon.png` (the app icon) has no license of its own, so the repository's MIT license
    covers it: the baseline to start from.
*   `WebHostLib/static/static/branding/` (the website logos) is "Copyright 2022 LegendaryLinux
    (Chris Wilson). All rights reserved": not usable without permission.

Every image in `assets/` records its source and license next to it (`assets/README.md`).

### Native assets: run time first, pak where needed

Native UI needs game objects that don't exist in vanilla: articles for other games' items, our
icons as textures, perhaps data-table rows (shop entries). Two ways to get them in, and the rule for
choosing:

1.  **Made at run time** (preferred). For sends, first test a separate temporary
    [display article](../research/native-ui.md#smallest-design-and-gates) per row. Never
    edit a shared game item, grant the display article or put it in storage. Test the
    existing pickup queue with a stock icon before considering a custom texture.
    Keep source in git and build with CMake without game files at build time.
2.  **A pak** (`~mods/…_P.pak`), only for what run time can't do (a property the game reads only
    when it loads an asset, say). Pak contents are generated, never committed: their sources are
    text in git (`pak/`: rows and settings as JSON or TSV, plus the PNGs), and a tool
    (`tools/pak`) builds the pak from them.
    *   Anything new (textures, new tables) is generated from those sources alone, so **CI can build
        it** and attach it to a release.
    *   Anything that patches a vanilla asset (a row added to the game's own table, as Ishtar and
        QueenIO do) needs that asset, which can't be in git or CI. Such a pak is built on the
        contributor's machine from their own game install (`tools/pak --game <path>`), or the mod
        applies the same change at run time instead. Prefer the run-time change.
    *   Cooking with the UE 4.18 editor (cvmodtool's way) is the last resort: it's tens of GB and
        can't run in CI. Writing assets directly (UAssetAPI or CUE4Parse's writer, or our own for
        the few types we need) keeps the tool small.

M3 tests runtime presentation (#90, #91). Record any pak requirements here before M4 integration.
The [native prompt study](../research/pickup-ui.md) records an earlier experiment.
Ground and chest prompts stay unchanged.

## Shared data: one source of truth

The reviewed [catalog](../data/README.md) defines stable
Archipelago IDs, location game keys, vanilla rewards, article paths, regions, item groups and
access rules. Generate the mod's tables, the apworld's packaged catalog and the tracker mappings
from the same data version. Check IDs and references before generation and keep #19 fixture IDs
separate. Keep asset dumps and extracted art out of the repository.

The Underground preview defines a single starting region and an optional extra pickup. Areas,
Mistles, FieldID/PointIndex and full story prerequisites follow the R1 findings and later scope.

Express counts, prerequisites, options and routes once. The apworld decides reachability for
generation. Compare tracker predictions with world results for identical inventories and
settings. Show unknown for unsupported rules.

Building them takes **tooling** (`tools/`, Python, read-only on a game install the user points
it at):

*   a pak reader and asset parser that list every placed `FieldTriggerItem`, chest, boss area,
    Mistle and shop entry with its article, flag or hold-state name;
*   the game's English text (`.locres`) for item names;
*   the story audit for R1;
*   play-throughs that record each check's key through the mod's own log, to confirm the static
    list.

Names and regions are curated by hand, starting from the Manual's 771 descriptive names.

## Reusing the co-op mod's work

[eight8pac/codevein-coop](https://github.com/eight8pac/codevein-coop) (MIT) is the deepest public
work on this game. What we take:

| Take | What it is | How |
|---|---|---|
| Story audit pipeline | `storyscan` → `storydump` → `storyrisk` → `storycatalog`: every story asset's native calls with arguments | basis for R1 |
| Pak and asset readers | `pakv4.py`, `kismetdump.py` (Blueprint bytecode decompiler for 4.18), `bpnames`, `bpnativecalls`, `bpcallargs`, `bpgrep` | basis for the table tooling |
| Data decoders | `progresssymbols.py` (`DT_ProgressSymbol`), `locres.py` (game text) | story line, item names |
| Exe scanners | `natreg.py` (native function name → exec thunk), `findcallers`, `findlea`, `findwrites64`, `scanoff`, `vtfind`; headless Ghidra scripts | finding functions and fields |
| Crash tools | `minidump.py`, `threadstacks.c`; their freeze watchdog | debugging |
| Load guard | skip objects with loading or pending-destroy flags when iterating | in `ue/` from the start |
| First-tick wait | no object lookups before the engine's first tick | in `ue/` |
| Pickup state | `HoldState` + `HoldStateFlagName`, `SetBooldata` + `HoldStateEvent_OnNotifySave` to mark an item taken | `mark_taken` |
| Story application | `SetGameProgress` then `ScenarioProgressLoader:ReloadProgress` | `set_story` |
| Flag journal | CoopProgress's observer (rewards, flag diffs, load detection, story position) | the M1 observer's design |
| Drop-style spawn | `BeginDeferredActorSpawnFromClass`, `SetDropItem(true)`, `FinishSpawningActor` | spawning pickups if we need visible AP items |
| Dev shortcuts | auto-continue past the title, and test commands for giving articles, setting flags, reloading progress, teleporting and killing the player | `tools/frida/boot.js` and the development command registry |
| Save backup | copy saves before the first write | the save layer |
| Pitfalls | `HookLoadMap`, Blueprint-called hooks freezing, `RPCClient_GainItem` with weapons, `AcquireBloodCode` in cutscenes | design rules |

What we don't take: UE4SS and Lua at run time, fixed addresses (CoopNative pins Steam 1.53.93354
and checks 16 bytes per target; we find functions by reflection and signature), the session code.

The tools are scripts with paths hard-coded for its author's machine. Decided: try CUE4Parse
first for levels and data tables (it reads tagged properties fully), use the co-op mod's Kismet
decompiler for story scripts, and write our own `tools/` where that is easier to use and fits
better, keeping their MIT copyright notice in files derived from theirs.

## Milestones

Each ends with something that runs in the game or answers a question.

| # | Deliverable | Proves |
|---|---|---|
| M0 | Engine layer: signatures for GObjects, FName, `ProcessEvent`; functions by reflection; object dump; load guard; checked against the live game and the Dumper-7 SDK | we can see and drive the game |
| M1 | Observer and dev commands: log every flag and hold-state change, pickup, chest, boss reward, restoration, purchase and death with its key; give, set flag, teleport, reload progress; play Ruined City Underground | the detection model holds |
| R1 | Story-order study (static audit, then dynamic tests): `research/story-order.md` | how open the world can be |
| M2 | Granting: every item class, Blood Codes, vestiges, gifts, Regen factors; uniques idempotent | every item can be given |
| M3 | Save binding (#74), connection and offline checks (#75), safe delivery (#76), shared data, minimal apworld and tracker, preview packaging and UI research (#90, #91, #93, #97) | replay on the fixed rig and one generated Underground multiworld across all three components |
| M4 | Suppression, gates and safety: randomized locations give the seed's item; collected rewards never repeat; Seals block bosses; partner off; offline forced, connection menus (#99) and native acquisition feedback | player-facing Underground demo |
| M5 | Base game tables, tooling, apworld and matching tracker maps, `world_order: vanilla`; both goals; one full seed played | **first playable** |
| M6 | Connection and status UI, shop panel, AP icons, interactive console, accessible tracker layouts and filters | usable by players |
| M7 | Depths, vestige restorations, NPC gifts, shops, Gift purchase and mastery options, DeathLink and corresponding tracker coverage | v1 feature complete |
| M8 | `open_areas`, then `open_mistles`, as far as R1 allows, with matching tracker logic | the open world |
| v1 | Release the mod, apworld and tracker together (#80), with loader instructions | all three install outside the checkout |

Build all three downloads from one revision, with checksums, provenance and compatibility
notes. Keep the mod-only dev release until all three pass installation tests. Publish complete
sets as previews until playable. A release's pack is Checks Only, with no map: neither the
placeholder nor one drawn from the game, until the drawn map's redistribution is verified (#80).
The apworld is written by our own stdlib packager, member for member what Archipelago 0.6.8's
Build APWorlds writes, so CI needs no Archipelago checkout. See [Releases](../README.md#releases).

R1 can run beside M2–M5: it needs only M1's dev commands.

## Decided

2026-12-22 unless dated otherwise.

*   **Boss Seals** gate every story boss, as the floor of the logic. Story bosses only.
*   **As open as safe**: the world order goes as far as the story-order study allows; entrance
    randomization is wanted if the study makes it possible.
*   **Shops and gifts are in scope** as checks and items. Gifts as items off by default; receiving
    one makes it purchasable.
*   **Blood Codes** in the pool by default. Every vanilla source is to be blocked reliably; any that
    isn't yet is tracked in [coverage.md](coverage.md) until it is.
*   **No partner** by default (`partner: none`).
*   **Multiplayer disabled** on Archipelago saves.
*   **Auto-equip** off by default; on covers weapons, veils and Blood Codes.
*   **Shops**: a bought slot returns to its vanilla stock (selling nothing: a later option). Prices
    are an option: the slot's vanilla price by default, or DS3's price-by-category.
*   **Weapons and veils at +0** in v1; upgrade scaling is post-v1.
*   **Starting gear vanilla** by default.
*   **Missable locations are in the pool**, marked missable and tracked;
    `missable_location_behavior` as in DS3 (filler only by default). Allowing important items there
    is a later option.
*   **Goals**: `final_boss` and `all_bosses` (boss rush), both in v1.
*   **DeathLink** both ways: a final death is sent (not being downed); a received death kills at
    once through the game's death path.
*   **Traps** out of v1; a v2 candidate.
*   **Location names** in the Dark Souls III style (`RCU: Heavy Axe - first chest`), with DS3-like
    location groups.
*   **Save binding**: research the save format first (before M3, which stores the binding).
*   **Shared tables** of names and identifiers are allowed in the repository; never asset dumps.
*   **UI native first**. Use existing widgets, then native UMG, with ImGui as a fallback.
    Preserve vanilla reveal timing. Share the [native stack](#reward-disclosure-and-acquisition)
    for sends and receipts. Keep [connection controls](#connection-menus) in the inventory.
*   **UE4SS** is a development tool only, never a runtime dependency.
*   **Tooling**: try CUE4Parse for levels and data tables, the co-op mod's Kismet decompiler for
    story scripts; our own tools where they are easier to use and fit better.
*   **Engine layer** starts in this repository; moving it to game-mod-libs is separate work.
*   **Icons** are based on the Archipelago logo, settled case by case, starting from existing
    Archipelago images whose license allows it ([icons](#archipelago-item-icons)).
*   **Native assets**: made at run time where possible; a pak only where needed, generated from
    sources in git by our tool, built in CI when it needs no game files ([native
    assets](#native-assets-run-time-first-pak-where-needed)).

## Decide

1.  **Mod loader** (deferred, 2026-12-22). What players install beside `code-vein-ap.dll`,
    since the mod is loaded by something else. The lean is **our own loader**: we ship a small
    `winmm.dll` proxy that loads only our mod, and the mod absorbs what CodeVeinFix does plus other
    QoL ([Quality of life](#quality-of-life)), so players need nothing else. Not settled. The
    alternatives:
    *   ship **Ultimate ASI Loader** (`winmm.dll`, x64) with the mod as an `.asi` in `scripts/`:
        what development uses, and lets the mod sit beside other ASI mods (CodeVeinFix);
    *   a **launcher** that starts the game and injects the mod: no files in the game folder, but
        another program to run and more antivirus noise.

    Our own `winmm.dll` would collide with any other mod's `winmm.dll` (including Ultimate ASI
    Loader), so it should forward to, or load, a chained proxy if one is present. The mod itself
    stays loader-agnostic either way (AGENTS.md). Needed before the first public release.
