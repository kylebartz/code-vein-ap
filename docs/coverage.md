# Coverage

What the mod handles today, kind by kind, and every exception. The scope
([scope.md](scope.md)) says what we want; this file says how far we are. Update it in the same
change that moves a row.

The rule: **every vanilla source of an item is reliably blocked, or it is listed here as an
exception with its reason.** Nothing is left vanilla silently. A location whose vanilla item can't
be blocked yet is either left out of the pool or set to `do_not_randomize` by the apworld, and it
stays listed below until it's fixed.

Status words: **—** not started, **wip**, **done** (works in a played seed), **n/a**.

## Seed generation

The [apworld](../apworld/README.md) generates the Ruined City Underground's 33 checks, 34 with
the optional Antique Coin: 27 ground items, six chests and Oliver, with Oliver's completion event
separate from his reward check (#77, #124). The mod replaces and reports all 34 in a data
version 3 room and refuses rooms of the earlier five-check preview in
[portable tests](../research/shared-data.md#activation-124-wave-38). On Steam the
[focused trial](../research/ap-test-rig.md#targeted-steam-checks) added C, C5, R3, UC7,
UC5 and a veil chest to earlier samples. A bundle, the map and a veil arrived once
each. The expanded build passed 16/16 near the arena, with individual hook and queue
budget overruns. The [Seal room](../research/bosses.md#seal-room-on-steam) verified
the warning, unlock, reward replacement and Goal with an assisted victory. In-game delivery and played-seed
verification are tracked in #76 and #79.

The [reward swap rooms](../research/ap-test-rig.md#reward-swaps-108) check both the local
recipient and a ChecksFinder recipient on the server. On Steam, Add4 gave one Heavy Axe
and the first chest one Awake MJ018 with matching native notices in the local room. In
the other room the chest sent Map Height to ChecksFinder. Vein received four items from
ChecksFinder, including two on reconnect. UC4 and Oliver still need Steam checks in the
local room (#108, #127).

## Location kinds

| Kind | Detect | Block vanilla | Mark taken (collected) | Hint (shops) | Notes |
|---|---|---|---|---|---|
| Ground item | wip | wip | — | n/a | Gain and persistent hold evidence matched against the [RCU census](../research/checks-rcu.md) (#7, #9). Add4, UC4 and an enabled Coin [withhold their award](../research/pickups.md#ground-replacement) at the release, or refuse the pickup while the check can't be recorded; on Steam an outbound Add4 kept its animation with no article or notice. On Steam the Coin was [refused](../research/pickups.md#second-steam-run) while `extra_pickups` was unknown, with no gain, finish or check; its notice showed over the prompt in two of [three runs](../research/pickups.md#notice-runs) (the first's empty box unexplained). In the [acceptance run](../research/pickups.md#acceptance-run) the refused Coin stayed across a native save and a cold Continue, and an enabled Coin taken offline gave its own `Found` Antique Coin once with no vanilla gain. A [disabled Coin](../research/pickups.md#disabled-coin-run) stayed vanilla on Steam: the game's +1, no check or item (its notice not seen; seen in [#123's window](../research/pickup-ui.md#live-window-room-d-2026-12-29)). UC4 and the rig's Add4 have no Steam run (#111). Since #124 all 27 Underground ground items get rules in a data version 3 room ([Steam samples](../research/ap-test-rig.md#targeted-steam-checks) include two bundles, R3, UC5 and UC7) |
| Chest | wip | wip | — | n/a | Six independent rule slots tested offline and timed with synthetic releases on Steam; since #124 all six Underground chests get their rules in a data version 3 room ([Blue Hounds](../research/ap-test-rig.md#targeted-steam-checks) withheld on Steam). Completed openings with contents and hold evidence, compared with the [RCU census](../research/checks-rcu.md) (#69, #9). Withholding at `SpawnContents` loses the saved open state ([reward boundary](../research/chests.md#reward-boundary), #112). The game layer can withhold one chest's own spawned award at `GetItemOrWeaponOrJinkaku` and keep the opening ([award call](../research/chests.md#award-call), #113): verified live for the first Heavy Axe chest (no award, notice or flag; `State` kept and Opened after a cold Continue). The AP layer now gives that chest its rule and reports `first_chest` (611002) once from a withheld award with `State` true, offline and after a reload, on #111's framework; without a config, a refusal at the chest's own input and the mod's own grant while the chest is named passed live (window 4). In [generated rooms](../research/chests.md#window-5-2026-12-28-the-generated-rooms) the check was sent and confirmed once on Steam: a local Awake MJ018 came back as one grant, an outbound one reached the other slot with nothing for Vein (window 5). The Heavy Axe as the chest's own-world AP item, an opening logged offline and sent on reconnect, an opening interrupted by a save unload, and a restored chest making no check have portable tests only |
| Boss reward | wip | — | — | n/a | Final-phase observer with four configured lists, checked on [Oliver](../research/checks-rcu.md) and a Depths miniboss (#70, #9). A research probe withheld Oliver's Sledgehammer for one reward call in an assisted win: no weapon, while Haze, `Boss_St02` and the outro stayed native ([withheld victory](../research/bosses.md#oliver-the-withheld-victory-114-window-4), #114). The mod now replaces it the same way through its existing award guard, without writing the list: only Oliver's single host row to the local player, at `IsLastPhase`, reported as check 611003 through the placements' paths; vanilla without a config, in the rig and for the other kind of room ([reward replacement](../research/bosses.md#oliver-the-reward-replacement-115), #115). In two assisted live wins it withheld the Sledgehammer and sent 611003 once per fresh room, with `Boss_St02` native ([real win](../research/bosses.md#the-replacement-in-a-real-win-115-2026-12-28)). The Core, travel, a cold Continue, an unassisted win, Haze, the notice and the owned-weapon case are unverified |
| Boss kill | wip | n/a | — | n/a | Final-phase reward event includes the defeat symbol; the write can follow the award (#70). Oliver's event, with his award withheld or not, is the Underground preview's [goal](../research/bosses.md#oliver-the-goal-116): reported through the library's `Goal()` once the session is quiet, never from his check, a flag or a grant. One quiet offline live win reached the server once after a cold Continue; a loss, a busy win and a pending reload are tested portably only (#116). Matching server Goal broadcasts trigger one native confirmation in loopback tests. [An assisted Steam victory](../research/bosses.md#seal-room-on-steam) showed the confirmation during the transition. Unassisted victory remains open |
| Vestige pickup | wip | — | — | n/a | Uses the field-item observer. Live placed vestige sample pending |
| Vestige restoration | wip | — | — | n/a | Io repair reward and memory lookup joined against the census (#71) |
| Blood Code grant (memory, NPC, core) | — | — | — | n/a | The scripted [RCU Core](../research/checks-rcu.md) has a native item gain and acquisition flag alongside the Blood Code unlock |
| NPC gift / quest | — | — | — | n/a | |
| Shop slot | wip | — | — | — | native purchase with trader and product row, quantity, price and stock type (#59) |
| Murasame "found joins stock" | — | — | n/a | n/a | must follow received items, not taken locations |
| Gift purchase | — | — | — | n/a | option, off |
| Gift mastery | — | — | — | n/a | Optional, off by default. First mastery through proficiency or Awake materials (#15, #130) |
| Area reached | — | n/a | — | n/a | option, off |
| Mistle / Bloodspring | — | n/a | — | n/a | Option off. Independent [RCU checks](../research/checks-rcu.md) observed Mistle arrival flags and the separate Bloodspring's hold state |
| Depths (all of the above) | — | — | — | n/a | |

## Archipelago runtime

| Capability | Status | Evidence |
|---|---|---|
| Character readiness | wip | [Steam 1.53.93354](../research/save.md#first-save-completion) verified attachment in the first field, the same ID on cold Offline Continue, and refusal for a legacy character (#96). In a [data version 3 Steam trial](../research/ap-test-rig.md#steam-underground-attempt), declining left both ledgers empty and accepting the next offer bound the character once before the tutorial Mistle save. With a room configured, one field notice per load says why a character [can't play](../research/save.md#verification-after-loading): no record, an unreadable record, or another room. The notice suggests loading another character. Loopback tests cover the messages and verify that a mismatched room kind prevents automatic connection and delivery. Steam verification and automatic return to character selection remain open (#99). |
| Title screen mod indicator | done | `Archipelago <version> · Mod loaded` above the version bar on [Steam 1.53.93354](../research/connection-ui.md#title-screen-label): cold launch, return to title, reload and unload (#100). It claims no connection. With a room configured it reads `· Choose Offline`: seen on Steam at Press Any Key, the choice and the menu, cold and after a return (#117). |
| Connection menus | wip | The development inventory preview tints the card. [Reopening Stats](../research/connection-ui.md#settings-follow-up-on-steam) showed the new connection state on Steam. The [player controls](scope.md#connection-menus) for New Game, Load Game, Continue and the inventory remain open. [Settings tickets](../research/connection-ui.md#settings-requests-from-the-inventory) and [manual disconnect and endpoint change](../research/connection-ui.md#field-connection-requests) on loopback. [Field identity](../research/connection-ui.md#field-identity) from a matching carrier and attachment. [Keyboard Back](../research/connection-ui.md#keyboard-back-with-dummy-text) returned to the same menu from a masked dummy field on Steam once. The [passive panel](../research/connection-ui.md#field-menu-panel) showed the pair and server snapshot and closed on tutorial Back. It covered the Underground map on Stats. Automatic display removed. The [dev preview on Steam](../research/connection-ui.md#steam-stats-trial) showed the full slot and seed with a green Online snapshot below Switch Display on 4K Stats. [Automatic snapshots](../research/connection-ui.md#automatic-stats-on-steam) on Steam after dev opt-in, cleared by Back or disable. Off after reload. [Inventory mouse policy](../research/connection-ui.md#inventory-mouse-policy) tested offline, including refusals across an unknown retry state. [Read-only Settings](../research/connection-ui.md#read-only-settings-probe) rendered in a Steam experiment. No hover was observed and no click was sent. That probe was removed. A [new development checkbox](../research/connection-ui.md#settings-on-steam) took one left click after hover and opened the dimmed read-only view on Steam. Disabling it restored stock Stats. [Seven settled samples](../research/connection-ui.md#settings-timing-on-steam) stayed within the tick budget, including hover and the open dialog. [Mouse diagnostics](../research/connection-ui.md#inventory-pointer-samples) sample stock input state in development. Automatic Stats requests the native [inventory cursor](../research/connection-ui.md#automatic-inventory-cursor) during ownership. One [Steam move](../research/connection-ui.md#steam-inventory-cursor-trial) after idle highlighted the Inventory tab with no visible camera shift. [Re-enabling in place](../research/connection-ui.md#re-enabling-the-cursor-on-an-open-inventory) kept the cursor and card visible after idle on both loads. One left click over a weapon behind the dimmer left the dialog open. Full click-through and capture-loss checks remain open. The [Settings adapter](../research/connection-ui.md#settings-adapter-on-matched-edges) handles matched pointer releases and simulated native button events on loopback. It accepts standard Unreal clicks and drives the private editors in offline tests. If editor creation fails, Connect and Reconnect cannot use saved credentials until a later opening creates the editors successfully. The development `settings-actions` command wires private native buttons to configured first binding and bound connection changes. [First binding](../research/connection-ui.md#first-binding-on-steam) worked with the mouse on Steam. Isolation needs more checks. The [editor reader](../research/connection-ui.md#text-entry-and-ownership) handles dummy text on a fake engine. The [development command](../research/connection-ui.md#dummy-draft-read) matched once in an unmounted box on Steam. Settings creates no editor boxes. Editing, teardown and broader input checks remain open (#97, #99). Save card labels and pre-load identity display are deferred until after the MVP. |
| Connection from config and character binding | wip | [Post-save consent](../research/connection-ui.md#archipelago-boundary) on loopback with the updated client. The [development dialog](../research/connection-ui.md#configured-settings-buttons) uses the pinned client's current proposal. [First binding on Steam](../research/connection-ui.md#first-binding-on-steam) covered decline, retry and confirmation with empty ledgers. Credential entry remains open. [Development rig lifecycle](../research/ap-test-rig.md#client-check-sync) (#75) |
| Report ground pickup offline and synchronize | wip | Add4 maps to #19 location 591001 in the rig and to the catalog's 611000 by its placement key in a generated room, where Steam reported it once and a reconnect's resend gave no second item, also when it was pending across a reload (#79, [generated rooms](../research/ap-test-rig.md#generated-rooms)). UC4 (611001) and the locker Coin (611004) report their own IDs by placement key; the Coin only when the bound room enables `extra_pickups`, waiting while that is unknown. On Steam both Awake placements reported separately with the same item flag, a disabled Coin reported nothing, and an enabled Coin and Add4 taken offline were confirmed after a reload and reconnect (#109). A Coin can't be taken while `extra_pickups` is unknown, so none is left unresolved at exit; on Steam the refusal gave no gain, finish or check, and its notice showed in two of [three runs](../research/pickups.md#notice-runs) (#111). An enabled Coin taken with the session down queued 611004 and was reported once on the reconnect; the server's item was absorbed with no second gain across a hot reload, a native save and a cold Continue ([acceptance run](../research/pickups.md#acceptance-run), #111). A disabled Coin in a fresh room A again reported nothing and received nothing ([disabled Coin run](../research/pickups.md#disabled-coin-run), #111). An outbound Add4 taken offline by an unbound character went to the unbound log, merged on the reconnect after a reload, and the server sent its item once; later connections, the cold Continue's included, resent the check and got no second item ([ground replacement](../research/pickups.md#ground-replacement), #111). Its unbound and bound offline logs both synchronized on reconnect (#75). [Offline replay and reconnect were repeated on Steam](../research/save.md#first-save-completion) (#96). |
| Deliver received items | wip | Portable tests cover partial stacks, refused and zero-add grants and both Regen modes. On Steam the rig's Regen Inducer and Queen Iron arrived once each through hot reload, an open menu, an older-save restore, an offline Found pickup and its absorbed receipt, and cold Continue; items wait in the prologue, whose inventory isn't saved. A probe build gave a factor as an article. Later changes were not run on Steam ([builds](../research/ap-test-rig.md#game-delivery), #76). On Steam (#18) a spent item, an older save, a stop before a save and a completed save each matched their binding; both Regen modes delivered and matched after a save, a process restart and Continue; a limited stack the game refused was held and retried ([evidence](../research/ap-test-rig.md#save-reconnect-and-rollback)). A partial grant and a stop during a save's write have no Steam run. A held Found item at the 4,096-byte limit [stops deliveries](../research/save.md#delivery-budget) (#106). A factor found offline before the room's Regen option is known waits for the next connection. The library can't fail a report on demand, so the repeated reports have no failing test. A generated room's four catalog items map to their articles: on Steam two Awake MJ018 receipts arrived once each at distinct indices, and neither `!collect` nor a reconnect gave anything again (#79, [generated rooms](../research/ap-test-rig.md#generated-rooms)). Slot data the mod can't read gives nothing. Until a connection's slot data has matched, a generated-room character keeps an own-world item it found offline after a cold start for that connection (the rig gives it offline); that wait has no test or Steam run. |
| Reconcile remotely checked rewards in game | wip | [Server and portable tests](../research/ap-test-rig.md#remote-checks) (#79, #95). A remote check alone produces no local report, goal, grant or notice. Only ground triggers are hidden for the attached slot. Portable tests cover 27 hidden triggers and the older four-record layout. Three placements can be hidden in the preview. The chest keeps its normal opening with the vanilla award withheld. Real actions still report and a released own item arrives once. [Steam 111dabc](../research/ap-test-rig.md#opening-a-remotely-collected-chest-95) kept `Open` after collection. One press opened the chest without a reward or visible notice. Reconnect and reload left it open with no second award. In a separate [Coin trial](../research/ap-test-rig.md#collecting-the-coin-at-a-visible-prompt-95) the prompt cleared before one E. The hold stayed untouched with no gain or local report. Input consumption, mesh visibility, races, own receipts, re-entry and cold Continue still need live checks. |

## Item kinds

| Kind | Grant | Idempotent | Auto-equip | Notes |
|---|---|---|---|---|
| Consumable, material | dev | n/a (counted) | n/a | |
| Weapon (+0) | dev | n/a | — | |
| Blood Veil | dev | n/a | — | |
| Blood Code | dev | dev | — | |
| Vestige part / core | dev | dev | n/a | |
| Gift unlock | dev | dev | n/a | option |
| Key item, Depths map / key | dev | dev | n/a | |
| Regen factor | dev | dev (direct upgrade only) | n/a | Vanilla consumable by default. Both unused factors persisted in carried inventory after cold Continue. The optional [direct upgrade](../research/regen.md) is replay-safe. Delivery follows the room's option and holds a factor until it is known ([Delivery](../research/regen.md#delivery)). |
| Haze (Loss Shards) | dev | n/a | n/a | |
| Mod items: Seal, access, Mistle, shop tier, level cap | n/a | n/a (derived from received items) | n/a | Seal: Oliver Collins is applied with no game effect and read from the save's receipts, also after an offline reload and as a Found item (portable tests, #120). [One Steam receipt](../research/bosses.md#seal-room-on-steam) opened the gate. Access, Mistle, shop tier and level cap: — |
| Other games' items (sent) | n/a | n/a | n/a | needs the AP icons and native notice |

`dev` marks the Offline game-side implementation verified through the development commands.
[Granting research](../research/granting.md) records the inventory checks and native notices.
Received items reach these grants through the [Archipelago runtime](#archipelago-runtime) (#76).

## Gates

| Gate | Block | Notice | Unblocks live | Can't trap | Notes |
|---|---|---|---|---|---|
| Boss Seal | — | — | — | — | Oliver's Seal in the generator's logic and the tracker under `oliver_seal`, off by default (#120); the mod's entry policy from the setting and the save's receipt (open, missing or unknown), and the arena gate that enforces it (the `AreaActivate` brush blocked to pawns until the Seal), proved live on one approach: the first entry blocked, the Seal opening it, the gate open after a loss (W1); then a cold Continue offline of the save written after that loss, a reconnect and the retry, won with an assist (W2). E traced two west pushes to blocking capsule hits on the held brush with a retreat between them, then verified stationary opening on receipt. W1 warned at the Mistle on close. The centered warning now requires a blocking hit against that brush with inward player input, once until separation. [Steam F](../research/bosses.md#west-approach-warning-on-steam-121-f) verified the west approach only. Travel, Mistle reload and reconnect were silent. Each blocked push showed one warning with a retreat between pushes. Stationary receipt reopened the gate in 16 ms. Real hit samples were below the suite's 1,000-call threshold and both first ticks exceeded 50 ms (#89). The closed gate after a cold Continue or a loss without the Seal, and on the other approaches, isn't proved, so off by default (#121) |
| Area access | — | — | — | — | [Static area graph](../research/story-order.md#static-area-graph) (#12); live classification #13 |
| Mistle item | — | — | — | — | if R1 allows |
| Shop tier | — | — | — | — | option |
| Gift unlock | — | — | — | — | option |
| Level cap | — | — | — | — | option |
| Partner off | wip | wip | n/a | wip | `partner: none` sets aside a partner picked or brought into the Underground after its story, with a popup. Oliver, and Louis until `e02100`, stay, so a first run is vanilla. Built and unit-tested. In the game (W2 to W4) the hook, the Underground's detection, an absent partner with no calls, and Mistle picks were checked: Oliver was counted once and kept; a chosen Mia was counted once, kept in `vanilla` and set aside in `none`. The notice was not observed; a development build now logs each set-aside call (the reset, the popup, the destroy, or why no destroy: the actor already absent or something changed). Travel and a title return with the partner still saved are unit-tested; neither, nor a revisit, was checked in the game; other areas untouched ([story-order.md](../research/story-order.md#partner), #118) |
| Online off | wip | — | n/a | — | Grants, binding changes and check reports require Offline, rescue state `Idle` and no other player; pickup evidence is kept and reported once quiet (portable tests; live in Offline with a synthetic refusal, [network](../research/engine.md#network-mode-and-sessions), #117). With a room configured, an Online load attaches nothing, refuses the ground placements and the first chest with an Online reason and logs once; the first clear field requests one warning, with separate advice for a new game. An Online boss win still gives its vanilla reward and loses the check (portable tests only, #117). With a room configured the title label asks to choose Offline, seen on Steam at the cold title and after a return; Continue, a reconnect and a reload worked in Offline (#117, #127's window). Stock Offline menu guards are documented from bytecode. The title choice's native lock is found statically; a read-only dev probe (`title-probe`) awaits Steam, so no lock or decision is made yet ([opening probe](../research/engine.md#the-titles-network-choice-opening-probe), #117). Open work includes the title choice, rescue and join refusal with a notice, verifying warning visibility and a notice for a held check |

## Exceptions

Vanilla sources not blocked yet, and why. Empty until the first kind is worked on.

| Location / source | What stays vanilla | Why | Plan |
|---|---|---|---|

## Missable locations

Kept in the pool and marked missable (`missable_location_behavior`). This list is the reviewed
record; the location table's `missable` column is generated from it or checked against it.

| Location | Why it can be missed | Since |
|---|---|---|

## Reward presentation

The [prompt experiment](../research/pickup-ui.md) stayed separate from the mod. Ground and
chest prompts remain generic. [Grant tests](../research/granting.md) verified native item
notices and a Blood Code dialog. The [presentation matrix](../research/pickup-ui.md#reward-presentation-matrix)
maps each source and reward kind to its native surface. The
[UI checklist](../research/pickup-ui.md#native-ui-work-by-check-type) tracks separate
work for victory, shop offers, Blood Code dialogs, Gifts and vestige restoration.
The [outbound notice](../research/pickup-ui.md#outbound-notice-123) waits for
a confirmed local check and both names. In the [Steam drop test](../research/pickup-ui.md#confirmed-send-on-steam-2026-12-29)
the chest opened silently. One temporary centered popup appeared after confirmation
on reconnect. Neither the next reconnect nor a hot reload repeated it.
Portable tests cover remote collection before the first send, a stale handshake and
two confirmed sends held alongside two incoming items. Confirmed sends use the same native
submission path as previews. A refused row is consumed without retry or popup.
Gift purchases and vestige interactions have no verified stack integration.
The [mixed burst check](../research/pickup-ui.md#mixed-page-regression) expects a
surviving page to keep all submitted rows across detach.
The [Steam previews](../research/native-ui.md#recipient-first-previews)
showed mixed stock and custom rows draining naturally with the Chemical Light icon.
A [confirmed chest send](../research/pickup-ui.md#native-chest-send-on-steam) showed
`Script's Map Height` ×1 once below the minimap. Script received it once, Vein gained
nothing and reload showed no repeat. Mixed real grants and sends remain untested.
The separate [stock renderer study](../research/native-ui.md#stock-renderer-trials-a-and-b)
stopped on a crash during the text trial. The [Archipelago icon](../research/native-ui.md#a-texture-package-135)
appeared on four send previews over two native pages and on a fresh preview after reload.
The [required build](../research/native-ui.md#required-pak-on-steam) repeated those
results on Steam (16/16). Neither icon trial included real grants or room traffic.
An offline pickup can miss its notice if reconnect precedes the next empty poll. The earlier popup
showed once, `Awake MJ018 for Script`, for the first chest's sent check to another Code Vein
slot, with no native notice; in a separate step a vanilla Coin kept its own row
([live window](../research/pickup-ui.md#live-window-room-d-2026-12-29)). For another game it
showed once as `Map Height for Script`, a ChecksFinder item, with one `ItemSend` and nothing for
Vein ([mixed room](../research/pickup-ui.md#live-window-mixed-room-2026-12-29)).
The [foreign run](../research/pickup-ui.md#live-window-foreign-room-2026-12-29) showed
native rows on receipt, reconnect and menu close.
The [shared pickup indicator](../research/granting.md#shared-pickup-indicator) showed one
gift ×1 before reload and one Regeneration row ×2 afterward on Steam.
The [stock display control](../research/native-ui.md#stock-display-control) showed
eight notices in native order (1–4 then 8–5) without awarding any Chemical Lights.
The [name and texture checks](../research/native-ui.md#direct-item-assignment) passed on Steam
for the stock item before and after reload. Both loads resolved the stock fields at
startup. Only offline fixtures exercised relocated fields.
[Queue retention](../research/native-ui.md#how-collection-can-reach-the-queued-article)
has replay evidence and a matching live class stream. Collection during overflow
and custom text still need Steam proof.
The [construction check](../research/native-ui.md#checking-construction-alone)
passed on Steam before and after reload with no observed grant or save change.
The separate [label check](../research/native-ui.md#label-assignment-check)
passed on Steam across reload. The custom name and Chemical Light texture matched
on the temporary item, with no observed gain or save change.
Neither command submits to the HUD.
The [single label preview](../research/native-ui.md#single-label-preview)
showed one fixed send with the stock icon and count on Steam in development.
It expired without a grant or replay after reload. The [recipient-first previews](../research/native-ui.md#recipient-first-previews)
showed all 29 samples including mixed eight- and twelve-row stacks on Steam.
The 62-character name stayed intact but became small at 4K.
The [offline fixture](../research/native-ui.md#display-item-handoff) passed eight
Archipelago labels to the fake indicator, preserving duplicate sends and Unicode
recipients. The [text ownership model](../research/native-ui.md#who-keeps-the-pickup-label)
kept each label through simulated article release and row reuse. The earlier Steam runs used
the centered popup before the native handoff.
The [temporary display article
trial](../research/native-ui.md#smallest-design-and-gates) with real grants, delayed
names and a seed switch still need Steam proof (#107, #123). The stock count can
stay. The Archipelago pak ships with the mod and is required at startup (#135).

## PopTracker

The [Underground pack](../poptracker/README.md) tracks the 33 default checks and
the optional locker check, with access requirements and no reward tallies. A cleared check
shows DONE; any other shows its reachability. Each state has a word, a shape and a colour, and
clearing never changes reachability. Checks Only supports
manual marking and direct Archipelago tracking. The optional check follows the world
setting, and mismatched slot data shows unknown availability. Its only gate is Oliver's Seal
under **Oliver Seal**, whose receipts are the only ones it counts (#120).
[Pack verification](../research/poptracker.md#check-state-128) used the packaged ZIP and a
loopback room. The map variant, drawn from the game's map meshes with the five preview
markers [calibrated](../research/poptracker.md#map-calibration) (#129), is built only for the
five-check fixture: the other 29 checks have no marker yet, so the default pack is Checks Only
alone (#124).
