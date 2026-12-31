# Pickup prompts and reward presentation

This note covers two things on Steam 1.53.93354. The
[presentation matrix](#reward-presentation-matrix) (#126) separates when an interaction may
reveal a reward from how the reward the character receives is shown. The
[prompt study](#prompt-study-91) (#91) traced the native ground and chest prompts. Its
preview experiment tested a design retired with #103. The current
[scope](../docs/scope.md#reward-disclosure-and-acquisition) keeps both prompts unchanged.
The [pickup](pickups.md) and [chest](chests.md) notes cover the award.
[Granting](granting.md) covers the grant calls.

## Reward presentation matrix

**Status:** partial. The prologue's item, equipment and Blood Code presentation is verified,
the item notice's stacking and focus live in [the #126 window](#live-window-126). Shop, Gift,
vestige restoration and boss rows are static or later work, and sound is unverified.

Each fact is marked with its evidence:

*   **seen**: a screenshot of the game.
*   **logged**: a Frida or journal log of the call, without a screenshot.
*   **static**: the cooked Blueprint bytecode (the story audit's decompiled
    `UserInterface/FieldIndicator`, `HideoutMenu/Parts/WDT_BuildDoneDialog` and
    `BP_ScenarioGetBC`) or the mod's source, never run for this question.

A **dev grant** is the development `give` command. It uses the same
`CharacterHelper` calls as delivery, so its presentation is the same. It is not an Archipelago
delivery: no library batch, mode or receipt is involved. A **true delivery** is the library's
`PendingItems` path ([game delivery](ap-test-rig.md#game-delivery)).

### Native UI work by check type

For each new location, record the player's decision, the event that commits it and the
surface for the resulting reward. A shop selling another player's item needs a shop offer
before payment and a confirmed send afterwards. A chest holding a Blood Code needs the
ordinary opening animation followed by the acquisition dialog. These are design targets
under [reward disclosure](../docs/scope.md#reward-disclosure-and-acquisition).

| Source | Native UI to keep or investigate | Proof needed before enabling |
|---|---|---|
| Ground and chest | Generic prompts and native animations | Cancellation, remote collection and retries produce no duplicate reward or send |
| Boss | Oliver's final-phase reward event, separate from any later physical pickup | Test victory, cutscene, transition and reload with local and foreign rewards. Preserve story progress |
| Shop (#132) | Offer and confirmation with item, quantity, recipient, classification and full price | Check affordability, cancel, payment and sold-out state. Show the result once after success |
| Blood Code source | Preserve the NPC, memory or story sequence. A received code has its own acquisition dialog | Suppress the original award without skipping story progress. Test safe timing, focus and the next pending grant |
| Gift learning and mastery (#130, #131) | Investigate the list and mastery notice. Native stack compatibility for purchases is unknown | Distinguish learning, combat mastery and material mastery. Check first completion once and avoid confusing mastery with an incoming Gift |
| Vestige pickup and restoration (#131) | Investigate loose parts and Io's restoration list separately. Native stack compatibility is unknown | Verify part consumption, cancellation, memory playback and the timing of any award or send |

For each source test local rewards, confirmed foreign sends and incoming deliveries during
the interaction. Check that any blocking menu clears before the next grant. Record the
vanilla feedback alongside the randomized result so a second notice is easy to spot.
The [Steam previews](native-ui.md#recipient-first-previews) exercise the row layout and
queue. The [chest send](#native-chest-send-on-steam) exercised production routing.
The later menu interactions remain unverified.

### Placement and delivery counts

In Archipelago 0.6.8, `MultiServer.register_location_checks` processes each new known
location once. The placement supplies one item ID, target slot and flags. A group target
can distribute that item to multiple members. Extra pool entries cannot turn a location
into a list of rewards. In `Fill.py` the final check can warn about unplaced items when
all locations are full. Treat surplus as a generator defect in this world.

[Underground generation](../apworld/codevein/__init__.py) contributes one pool item per
active address. The Coin adds a pair and Oliver's Seal replaces one Awake MJ018. Oliver's
completion event is separate. Keep the [pool tests](../apworld/tests/test_underground.py)
balanced for every option combination. If one purchase offers a bundle, define its
quantity in the item semantics and test the grant independently of the check count.

The [network protocol](https://github.com/ArchipelagoMW/Archipelago/blob/0.6.8/docs/network%20protocol.md#receiveditems)
batches indexed receipts and can resend history. Use the client library's pending items
and outcomes for delivery. Two equal names at distinct receipt indices can both be due.
A repeated packet or an acknowledgment of an already applied Found item adds no grant.
A displayed quantity, a four-row page and a packet length are independent of one another.

### Source interactions: when a reward may show

The interaction decides when anything about the reward may appear. Nothing before the
success of the action names it.

| Source | Before the action | The action | The reward appears | Evidence |
|---|---|---|---|---|
| Ground item (Add4, UC4, the locker Coin) | prompt `Pick Up`, no icon or name | take animation; the gain and its notice run inside the release's `ProcessInputButtonEvent` ([award boundary](pickups.md#award-boundary)) | after release, same tick as the gain | prompt and Add4 notice seen; UC4 logged |
| Chest (`BP_ItemBox2_1139`) | prompt `Open` | opening animation; the spawned contents are taken in one tick | after the opening, same tick as the gain | prompt logged (#91) and seen ([chests](chests.md#opening-and-cancellation)); Heavy Axe notice seen |
| Boss (Oliver) | nothing | the fight; the reward multicast after the last phase ([bosses](bosses.md)) | at victory | gain logged; presentation not recorded (#114) |
| Scripted Berserker reward | the red vestige's prompt | story sequence and memory | Blood Code dialog in the sequence; the Core's gain logged in the same sequence ([checks-rcu](checks-rcu.md#berserker-vestige-core)) | dialog seen, Core gain logged |
| Shop (later) | full offer before the purchase: name, icon, price | `BuyItem` ([shops](shops.md)) | after the purchase | purchase logged; presentation not traced |
| Vestige restoration at Io (later) | the restoration list names the vestige | repair, then the memory opens | reward gain in the repair's tick ([restorations](restorations.md)) | gain logged; presentation not traced |
| Gift learning and mastery (later) | the Gift list at a Mistle | learn for Haze; mastery through proficiency | mastery: `NotifyKetsugiMastered` | static only |

Mistles, the Bloodspring and message triggers give no reward. Shop, Gift and restoration
lists are decisions: the scope lets them show the outcome and recipient before the player
spends anything (#131). Ground and chest prompts stay `Pick Up` and `Open`.

### Reward kinds: how a received reward shows

| Reward | Game call | Surface | Contents | Evidence |
|---|---|---|---|---|
| Item stack (consumable, material, key, map, vestige part or core) | `ItemComponent` gain, then `BP_FieldIndicatorUIComponent_C:NotifyItemGet(Item, Count, 0, 0)` | item notice (`WDT_NoticeGetItemPage_C` row) | icon, name, `x <count>` | Add4 `Awake MJ018 x 1` seen; dev grants logged ([granting](granting.md#awards)) |
| Weapon or Blood Veil | `GetItemOrWeaponOrJinkaku`; `NotifyItemGet` with `Grind`; no `ItemGained` ([granting](granting.md#awards)); #14's private notice trace, which logged `RPCClient_GainItem` for its item grants, logged none for the Heavy Axe and Queenslayer Thorn | item notice | icon, name from `GetWeaponSpecificNameByArticle` or `GetJinkakuSpecificNameByArticle` with level and transformation, the transformation's icon, count | Heavy Axe `x 1` seen; dev grants seen as `Heavy Axe +3`, `Queenslayer Thorn +2` and `Heavy Axe` at +0 (#126) |
| Blood Code | `CharacterHelper:AcquireBloodCode(bIsForced, NoIndication=false)` | acquisition dialog (`WDT_BuildDoneDialog_C`) | icon, name, code owner, description, `You acquired a new blood code.`, OK | seen: #14's dev grant of `DA_BloodCode_Fionn` (shown as Artemis, private `bloodcode.png`), #126's of `DA_BloodCode_Atlas`, and Berserker ([checks-rcu](checks-rcu.md#berserker-vestige-core)) |
| Gift | `AcquireKetsugi` is silent; the mod then calls `NotifyItemGet` | item notice | the Gift's icon and name | logged (dev grant) |
| Regen factor level | the level setter; the mod calls `NotifyItemGet` with the factor's article | item notice | icon, name, added levels as count | logged ([regen](regen.md)) |
| Haze | `CharacterHelper:AddExp` | Haze counter, `UpdateAddExpIndicator(+N)` | `+N` beside the balance | logged |
| Gift mastery (later) | `NotifyKetsugiMastered` | `WDT_NoticeGetKetsugiPage_C` | not traced | static |

The item notice and the Blood Code dialog differ in focus:

*   **Item notice**: no input of its own (static). `DisplayItemGet` reports
    `OnExclusiveUIEffectStarted('NotifyItemGet')` to the UI manager when the first row shows and
    `OnExclusiveUIEffectEnded` when the page hides. Seen: the character walked while rows
    showed, and the rows stayed.
*   **Blood Code dialog**: `OnStartOpening` sets a temporary input mask, cleared at `OnClose`
    and `OnFinish`; Decide, Cancel and a click on OK all take the same exit (static). The
    grant guard refuses the next grant while the dialog is the mouse-blocking menu
    ([granting](granting.md#timing)). Seen: held W did not move the character, a grant during
    the dialog was refused (`close the open menu or dialog before granting items`), one Enter
    closed it, and no item notice showed with it. The next grant showed its notice normally.

Audible playback is **unverified**. No capture recorded audio. The page delegates to
`WDT_NoticeGetItemParts_C:PlayAnimationGetItem`, which tries the `UISoundInterface`
and requests `ITEM_TICKER_00` on success before playing `GetItemNoticeAnimation`
(Steam 1.53.93354 cooked bytecode). The dialog plays UI sound 0 on a click and 2 on Cancel.

### Lifetime and stacking of the item notice

Static, Steam 1.53.93354, from the [cooked page and row](native-ui.md#what-the-page-accepts):

*   `WDT_NoticeGetItemPage_C` builds `MaxDisplayNumber` children at construction.
    Four is the cooked class default and the observed capacity in these bursts.
    Check each live instance for overrides.
*   On the visible path `DisplayItemGet` clears the old timer, calls `StartShowing`
    and sets a one-shot `HideIndication` for 5 s. A full page only appends to
    `NotifyItemQueue`. A queued arrival alone does not extend the current page.
*   `HideIndication` hides all rows, then starts hiding the page if empty or drains
    from the tail. Each drained entry re-enters `DisplayItemGet`. The comparison
    against 4 in `DisplayQueuedItem` uses a **local** `DisplayCount`. Its cooked
    property owner is that function, and the SDK places it in the function frame.
    The earlier inference of an external reset came from treating it as a page
    member. The drain limit is a literal, separate from `MaxDisplayNumber`.
*   No article or name comparison merges identical entries.

Seen, from dev grants about 80 ms apart, captured once a second (#126):

| Burst | Page 1 | Page 2 | Page 3 | Closed |
|---|---|---|---|---|
| 8 items, the third burst | grants 1–4 in grant order, about 1–6 s | grants 8, 7, 6, 5, about 6.6–10.4 s | | by 11.4 s |
| 12 items, after three earlier bursts | grants 1–4 in order, about 1–6 s | grants 12, 11, 10, 9, about 6–11 s | grants 8, 7, 6, 5, about 11–16 s | by 17 s |

Every row of both captured bursts showed. Each page stays about 5 s. An overflow shows newest first,
four at a time, so a catch-up of N items holds the corner for about 5 × ⌈N / 4⌉ seconds.

### Actions: whose reward, and who presents it

| Action | What happens in the game | Presentation | Owner |
|---|---|---|---|
| **Local**: this slot's item at this slot's location | the player's action succeeds; the library offers the item as **Found** at once, online or offline | the received kind's native surface, once, at the action's moment; the vanilla article and its notice withheld | #111, #127 |
| **Acknowledgment**: the server's receipt for that Found item | absorbed into the save's `pickups`; no second grant ([game delivery](ap-test-rig.md#game-delivery)) | nothing | library |
| **Incoming**: an item for this slot from another location or slot (Live, CatchUp, Retry) | applied at a safe point; the prologue character waits | the same native surface per item; the log summarizes a catch-up batch once ([scope](../docs/scope.md#internal-structure-interfaces-to-build)) | #127 |
| **Outbound**: this slot's location holding another slot's item | the action succeeds; nothing enters the inventory | item and recipient once after confirmation, neutral stock icon allowed, native ×1 allowed, no inventory article | #107, #123 |
| **Remotely checked**: `!collect`, `!release`, host action | the placement is reconciled; no action took place | no notice, no grant, no prompt text | #95 |

The native surfaces exist only for the game's own articles. An outbound or foreign item has
no article, so the item notice cannot show it without a display-only article, which the scope
rules out for the inventory (#107).

### Duplicate risks

| Risk | Cause | Guard |
|---|---|---|
| Vanilla notice beside the AP notice | the vanilla gain at a ground or chest award not suppressed | suppress at the award boundary (#111, #112); the null `NotifyItemGet` there is unverified on screen ([pickups](pickups.md#award-boundary)) |
| A second notice for a local item | presenting the acknowledgment receipt as an incoming item | the library absorbs it; present only applied items |
| A notice for a held or refused item | a notice raised before the inventory changed | the grant reports the counted change; the mod's own notices (Gift, Regen) are sent only when the count rose ([`src/cv/grants.cc`](../src/cv/grants.cc)) |
| A long burst of rows | catch-up or many Live items in one tick | rows queue natively and all showed in bursts of 8 and 12 (seen), four per 5 s page; check a long catch-up without changing the page clock (#127) |
| Blood Code dialog over another acquisition | a grant during the dialog | the grant guard refuses it, and the dialog showed alone (seen, #126) |
| Two Blood Code dialogs at Berserker | the scripted grant and an AP Blood Code | the scripted sequence stays separate; it waits for the dialog to close before it completes (`BP_ScenarioGetBC`, static); a suppressed Berserker is #20's |
| A remote check shown as a pickup | presenting a reconciled location | no local presentation (#95) |

### Recommended path for #107 and #123

Retain generic `Pick Up` and `Open` and the native surface of every real receipt.
Send only a confirmed local outbound check with both names to the
[shared game page](native-ui.md#smallest-design-and-gates). Keep both names in
the label, for example `Alice's Hookshot`. A neutral icon is acceptable
until #135. The native count of one can stay.
The [confirmed send path](#outbound-notice-123) hands one row to the native page per
poll step. Centered messages remain available for other feedback such as Seal denials.

### Mixed page regression

**Offline comparison only.** [The fixture](../tools/test_pickup_page.py) uses
the two recorded #126 orders above as independent expectations. The mixed inputs
are synthetic. No mixed burst has been shown on this page. Run
`python3 -P -m unittest discover -s tools -t tools -p test_pickup_page.py`.

| Submissions | Expected visible rows in order |
|---|---|
| 1–4, both bursts | Heavy Axe ×1, Bow to Script, Heavy Axe ×1, Hookshot to Script |
| 9–12, second page of twelve only | Heavy Axe ×1, Bow to Alice, Awake MJ018 ×1, Sledgehammer ×1 |
| 5–8, last page of both | Awake MJ018 to Alice, Antique Coin ×1, Map Height to Script, Awake MJ018 ×2 |

For archived `mixed-8.json` and `mixed-12.json`, pass `inputs` and `expected` to
`check_pages` as item, label and icon triples. Both matched. The portable
`SelectOutboundRow` also reproduced the send labels for those pairs and stayed
silent for missing names and own-world inputs. The original fixture's AP icon tag
models the later #135 resource. It cannot verify pixels or identify a prologue
send that shares an icon with a gain.

In the prologue fixture all eight rows share a stock icon and `x 1`. The queued
Hookshots at ordinals 5 and 7 keep their respective destinations Alice and Bob.
Normal overflow shows 8, 7, 6, 5 even if the mod detaches before expiry and the
page survives. No sender flag or removal list is needed.

For a later capture, record a unique submission ordinal independently of the
text, the initial admissions (exclude internal drain calls) and one complete
snapshot per page. Compare these with `check_burst`. A repeated name, recipient
or even an identical pair must retain its own ordinal. Changing the eight-row
overflow to FIFO made the test fail. The validator also rejects missing or
repeated pages, swapped identities, wrong counts or icons, a stale recipient and
a shortened destination.

Use `check_silent` for an initially empty field with work held behind a menu and
again for replay after completion. Resume once and compare the whole burst.
For detach during page one of twelve submissions, use the same `check_pages`
comparison. The previous detach validator rejected a complete native trace for
keeping the sends. The regression now accepts that trace and rejects missing
sends or gains from each page. If the game destroys the page, do not replay it.

These tests compare supplied observations. Verify timing, motion, focus and
[ownership after submission](native-ui.md#native-expiry-after-submission) separately.

### Acquisition feedback (#127)

**Status:** a static audit of the mod's code at `a1e81e1` and the recorded windows, and two live
windows in #108's rooms. In the [swaps room](#live-window-swaps-room-2026-12-29), Add4's swapped
Heavy Axe and the first chest's Awake MJ018 each showed one native row and no vanilla row. In the
[foreign room](#live-window-foreign-room-2026-12-29), items from a ChecksFinder slot showed one
native row each:

*   live;
*   delayed by a dropped connection, as two stacked rows;
*   held while the field menu was open, then shown when it closed.

The chest's outbound item showed only its popup. The audit found no defect in how the mod
presents a local or incoming item. Some paths have not been seen on screen yet.

**The path that exists.** Every item the library offers goes through one function, `Apply`:
Found, Retry, CatchUp and Live alike. `DeliverOnGameThread` pulls one item per tick
(`PendingItems(1)`) ([`src/ap/delivery.cc`](../src/ap/delivery.cc),
[`src/cv/grants.cc`](../src/cv/grants.cc)). `Apply` grants an article through `cv::Give`, and a
Regeneration factor through `cv::EnsureRegeneration` unless the regeneration mode is manual.
It grants the Seal through no game call, because the binding's applied receipt is the Seal. The
game then shows a granted item itself:

*   An article, weapon or veil goes through the game's `GetItemOrWeaponOrJinkaku`, inside the
    mod's `GrantScope`. The game raises its own `NotifyItemGet`, with a weapon's level (seen for
    dev grants, #126).
*   A Blood Code goes through `AcquireBloodCode(bIsForced, NoIndication=false)`, which opens
    its acquisition dialog.
*   The mod adds a notice of its own only for a Gift and a Regen level, and only when the count
    rose.

Nothing is shown in these cases:

*   A grant that adds nothing.
*   A grant refused while a menu or the Blood Code dialog is open. It is held and retried.
*   The server's receipt for a Found item, which the library absorbs.
*   The Seal's applied receipt.
*   An item the mod doesn't know, or a Regeneration level past its cap. Both are held as
    unsupported.
*   A remote check.

The withheld award shows nothing: the ground replacement nulls its `RPCServer_GainItem`, and the
chest and Oliver guard withhold their vanilla call. An outbound item gets only the
[outbound notice](#outbound-notice-123). So #127 needs no new presentation path.

**What a mode means.** The library's modes are labels; nothing in it depends on how the mod
presents them (SPEC.md, "Items"). In the pinned `items.cc` (`ItemTracker::OnReceived`), every
item of a `ReceivedItems` packet with index 0 is offered as CatchUp. The library can't tell a
slot's first live item from a full sync at connection. The mod uses the mode only in its log: it
counts the items applied as CatchUp in the line `received N items while away`, and names the
mode in the line for any other item (`gave live item`). Two earlier runs logged the first line
for a slot's first receipt:

*   [Game delivery](ap-test-rig.md#game-delivery): the rig's first Inducer.
*   [Chests, window 5](chests.md#window-5-2026-12-28-the-generated-rooms) room `c`: the chest's
    own Awake MJ018 while online. The server's receipt came before the delivery job pulled the
    Found offer, which the library allows ("gives way to the server's entry"). The game's
    `Awake MJ018 x 1` notice followed three ticks after the confirmation, once.

The [swaps window](#live-window-swaps-room-2026-12-29) logged the same line for Add4's Heavy
Axe, the slot's first receipt, and `gave live item` for the chest's, its second. The
[foreign window](#live-window-foreign-room-2026-12-29) logged it for the first item from
Script, sent while Vein played. It logged it again for the two sent while Vein was
disconnected, which the reconnect's packet brought together. The item held behind the menu came
in a later packet and logged `gave live item`. Each mode showed the same native row: what the
game shows doesn't depend on the label. The scope's "only Live and Found items equip"
([auto-equip](../docs/scope.md#auto-equip), not built) would read the label. That question
belongs to auto-equip, not to #127.

**Not seen on screen yet** (logged or untested, not shown to be wrong):

*   the `Found` reward's notice offline at a ground pickup (the
    [acceptance run](pickups.md#acceptance-run) logged one gain; online, the
    [swaps window](#live-window-swaps-room-2026-12-29) got the server's receipt first);
*   UC4's weapon (#108's Sledgehammer);
*   Oliver's local Awake MJ018 beside the scripted Berserker sequence;
*   an incoming item held behind the Blood Code dialog, or for a load (the
    [foreign window](#live-window-foreign-room-2026-12-29) held one behind the field menu);
*   a catch-up burst of true deliveries (dev-grant bursts of 8 and 12 all showed);
*   a pickup or opening cancelled before its release.

**Setup points.** `goto` has three verified points: `coin`, `heavy-axe-chest` and
`oliver-outside` ([engine](engine.md#positions-and-approach-points)). Add4 and UC4 have none.
Earlier windows reached both with a one-off Frida move 87 units above the live actor. Add4 was
reached several times. UC4 is unsafe: enemies there killed the character twice in #109's room B
and once in #110's control. A point for either needs its own cleared calibration, as #134's
were made.

**The foreign window's plan.** One window in #108's foreign room on a T clone, run as
[below](#live-window-foreign-room-2026-12-29). Script plays ChecksFinder. Vein's first chest
holds Script's Map Height, and Script's tiles hold Vein's Heavy Axe, Sledgehammer and two Awake
MJ018. The window covers the chest as an outbound
control, a first incoming item, two delayed by a dropped forward, one held behind the field
menu, and the vanilla Coin. Each step has an exact server-side gate: both slots' full receipt
lists and the server's ordered `ItemSend` lines. Map Height must reach Script exactly once, and
Vein must have no receipt before the first incoming check. The gates passed a loopback rehearsal
with a scripted Vein. Each failed once on purpose: on a wrong state, and on a doubled send.

#### Live window, swaps room (2026-12-29)

**Status:** one bounded window on Steam 1.53.93354, Offline at both titles (Offline highlighted
before Enter, no Online Mode label). The build was `a1e81e1` plus a local, uncommitted
calibration that adds a `goto add4` point at +87 z (`code-vein-ap.dll` SHA-256 `e0595e80…fd44`).
The deployed files matched the candidate's hashes. The character was a fresh T clone (#111's
unbound character). Steam Cloud was off and no Frida was attached. The room was #108's swaps room
(seed name `81884490062645558975`, `extra_pickups` and `oliver_seal` off), served fresh, with
Vein's four checks all local. #108's record is in [ap-test-rig](ap-test-rig.md). This section
covers what was shown.

*   **Before.** The server had no check for Vein, and generation 0 was loaded. The log read
    `character bound to slot 1, 0 offline checks merged`, and the session was quiet. After
    `teleport 1 0`: Heavy Axe, Juggernaut Sledgehammer and Awake MJ018 were each 0 and 0, and
    `WAF_Hammer_B` and `IAF_BuildUp_EnhanceBc_1` were false.
*   **Add4 (611000 → Heavy Axe).** One `goto add4` reached its point exactly, with the trigger
    untouched, the generic `Pick Up` and 845 of 845 HP. A Lost stood far down the corridor and
    never engaged. Then one E. The log read in order:
    *   the game's award withheld;
    *   `LocationTaken` with `gained=0`;
    *   `sending check 611000`;
    *   `received 1 items while away`;
    *   `confirmed check 611000`;
    *   `WAF_Hammer_B` 0 → 1, 30 ms after the withheld line.

    The Heavy Axe went 0 → 1, with Awake MJ018 and the Sledgehammer unchanged at 0. A capture
    every ~400 ms showed one native row, `Heavy Axe x 1` with its weapon icon. It was opening
    about 0.5 s after the flag write, in full from about 0.9 s, and gone by about 5.2 s. No row
    for the vanilla Awake MJ018 showed, and no empty notice.
*   **First chest (611002 → Awake MJ018).** One `goto heavy-axe-chest`: the chest untouched,
    the generic `Open`, full HP. One E. The log read:
    *   the game's award withheld (`ChestOpened … withheld=1`);
    *   `sending check 611002`;
    *   `gave live item 610000 from location 611002`;
    *   `confirmed check 611002`;
    *   one `ItemGained` of Awake MJ018 and `IAF_BuildUp_EnhanceBc_1` 0 → 1, 16 ms after.

    Awake MJ018 went 0 → 1, the Heavy Axe stayed at 1, and the chest read opened. The capture
    showed one row, `Awake MJ018 x 1`, opening about 0.25 s after the gain and still up when the
    capture ended about 5.5 s later. No Heavy Axe row showed.
*   **Server.** After the game exited, Vein had checked exactly 611000 and 611002. Its
    receipts were index 0, the Heavy Axe from 611000, and index 1, Awake MJ018 from 611002, each
    sent once. The only other `LocationChecks` was the reconnect's resend of both after the
    suites' reload.
*   **Cost.**
    *   The ground input hook had 3 real calls, mean 121 µs and worst 202.6 µs (2 over 10 µs).
        It is recorded as measured, with no cause assumed; earlier windows measured 2.7 to
        12.7 µs.
    *   The load's first tick was 64.3 ms. The queue's longest job step was 9.5 ms
        (Archipelago events).
    *   No save ran.
    *   `task game-test` ran once, last: 15 of 16. Only `performance` failed, on the first tick:
        57.1 ms against 50 ms (#89).
*   **Also seen.** Opening the field menu at the end showed the native popup `You acquired a new
    voiced phrase.` again, as in [#126's window](#live-window-126).

Everything was put back and hash-checked: 190 of 190 from the shell and from the desktop
session, and Steam Cloud stayed off. The captures, contact sheets, logs and manifests are private.

#### Live window, foreign room (2026-12-29)

**Status:** one bounded window on Steam 1.53.93354, Offline at both titles. The build was #117's
`6d22d65` stage (`code-vein-ap.dll` SHA-256 `337711e7…9cc4`), whose deployed files matched the
candidate's hashes. The character was a fresh T clone. Steam Cloud was off and no Frida was
attached. The room was #108's foreign room (seed name `59010807195084800806`, features off),
served fresh, with Script playing ChecksFinder. #108's record of the server's side is in
[ap-test-rig](ap-test-rig.md), and #117 owns the title label. This section covers what was
shown. The scripted gates read the server after each step. They are in the
[plan](#acquisition-feedback-127), and all seven passed.

*   **Before.** The server had no check and no receipt for either slot, and generation 0 was
    loaded. The log read `character bound to slot 1, 0 offline checks merged`. `session` read
    online false, Idle, multiplay false, no other player, quiet. After `teleport 1 0`, the four
    items were each 0 and 0, and `WAF_Hammer_B` and `IAF_BuildUp_EnhanceBc_1` were false:
    *   Heavy Axe;
    *   Juggernaut Sledgehammer;
    *   Awake MJ018;
    *   Antique Coin.

    The title showed `Archipelago 0.1.0 · Choose Offline` at the bottom left. It sat above the
    footer and clear of the choice, at Press Any Key, at the Online/Offline choice and on the
    main menu. Online was preselected, and Offline was highlighted before Enter.
*   **First chest (611002 → Script's Map Height).** One `goto heavy-axe-chest`: the chest
    untouched, the generic `Open`, 845 of 845 HP. Then one E. The log read in order:
    *   the game's award withheld (`ChestOpened … withheld=1`, contents the Heavy Axe);
    *   `sending check 611002`;
    *   `confirmed check 611002`, 13 ms later.

    The capture showed the native popup `Map Height for Script` within about 1.2 s of the
    confirmation, gone by about 4.5 s. No item row showed. All four items and both flags
    were unchanged. Script received Map Height once.
*   **Live incoming (Script's 81013 → Heavy Axe).** The log read:
    *   `received 1 items while away`;
    *   `WAF_Hammer_B` 0 → 1, 15 ms later.

    The Heavy Axe went 0 → 1. The capture showed one native row, `Heavy Axe x 1` with its weapon
    icon, within about 0.7 s of the flag write and gone by about 10 s.
*   **Delayed (81000 and 81015 while Vein was away).** Dropping the forward logged
    `disconnected`. Script's two checks then changed nothing in the game. The restored forward
    reconnected 36 s after the drop:
    *   `connected as slot 1`;
    *   `received 2 items while away`;
    *   one `ItemGained` of Awake MJ018 and `WAF_Hammer_A_Col2` 0 → 1 in the same tick.

    The Sledgehammer and Awake MJ018 each went 0 → 1. The capture showed two stacked rows,
    `Juggernaut Sledgehammer x 1` above `Awake MJ018 x 1`, within about 0.6 s of the grant and
    together for about 4 s.
*   **Held behind the field menu (81018).** The field menu was opened before the check. It
    showed the native popup `You acquired a new voiced phrase.` (`CountedVoiceNum` 0 → 15), as
    in the [swaps window](#live-window-swaps-room-2026-12-29). Script's check reached the
    server. For more than a minute with the menu open, the log had no grant, two reads left
    Awake MJ018 at 1, and no row showed. Closing the menu logged `gave live item 610000 from location
    81018` and one `ItemGained`, 16 ms apart. Awake MJ018 went 1 → 2, and one `Awake MJ018 x 1`
    row showed within about 0.5 s of the grant, as the menu closed.
*   **Vanilla Coin.** One `goto coin`: the trigger untouched, the generic `Pick Up`. Then one E.
    The log read `PickupEvidence`, one `ItemGained` of the Coin and `LocationTaken` with
    `gained=1`. Nothing was sent, and the Coin went 0 → 1. The capture showed one native row,
    `Antique Coin x 1`. No `not a check` line was logged.
*   **Server.** After the game exited, Vein had checked only 611002. Its receipts were indexes 0
    to 3, each sent once:
    *   the Heavy Axe from 81013;
    *   the Sledgehammer from 81000;
    *   Awake MJ018 from 81015;
    *   Awake MJ018 from 81018.

    Script had Map Height once. The gates' Tracker connections didn't displace Vein's.
*   **Cost and reload.**
    *   The ground input hook had 3 calls, mean 70.5 µs and worst 209.0 µs. The chest input hook
        had 2 calls, mean 82.5 µs and worst 161.9 µs. Both are recorded as measured.
    *   The load's first tick was 68.5 ms. The queue's longest job step was 8.6 ms (Archipelago
        events).
    *   No save ran.
    *   `task game-test` ran once, last: 15 of 16. Only `performance` failed, on the first tick:
        53.4 ms against 50 ms (#89).
    *   The reload reconnected as slot 1 and granted nothing again. The items, flags and
        receipts were unchanged, and the session was still quiet.
*   **Quit.** The normal in-game quit returned to the title, where the label was unchanged and
    clear of the footer and the choice. Offline was highlighted before Enter, then Quit Game.
    The mod's log had no warning and no Online line. The game's log had one `LogOnline` line,
    Steam's `No game present to join` at engine start, before the title. An earlier cold-title
    run also logged it.

Everything was put back and hash-checked: 190 of 190 from the shell and from the desktop
session, and Steam Cloud stayed off. The full-screen title captures, the captures at each step,
the logs and the manifests are private.

### Outbound notice (#123)

**Status:** partial, game-mod-libs `5aa6765`. The [confirmed send on Steam](#confirmed-send-on-steam-2026-12-29)
used the temporary centered field popup. The earlier room d and mixed room windows
showed a popup at collection time. Those captures predate the native handoff below.

**Which action counts.** Ground, chest and Oliver evidence reaches `ReportPickups` after
the action. Approach, cancel and menu inspection never reach it. A new local `Check`
records a candidate for this attachment, even offline, unbound or without a scout.
An already collected location cannot arm it. A report, a send attempt, a scout, server
chat and receipt delivery each produce zero outbound notices. Own-world items keep
[their native delivery](#acquisition-feedback-127).

**What confirms it.** The pinned apclientpp `Connected` handler passes the whole
`checked_locations` list to its location callback after the slot callback. `RoomUpdate`
passes new locations. In game-mod-libs, `Client::Impl::OnChecked` requires a matching
session and a logged check without a confirmation. It appends the confirmation **before**
publishing `CheckConfirmed`. While waiting for scouts and packages it defers the ID.
`OnDisconnected` releases deferred IDs with whatever details it has. A reconnect resends
the log. A recorded confirmation prevents a second event, including on a fresh client.

**Scope and restart.** At attachment, before connecting, restore only unconfirmed checks
for the configured placements from `Client::Checks()`. An offline pickup can therefore
show after a cold reconnect. A confirmed check never becomes eligible just by reloading.
Detach clears all presentation state. The pinned client's `DetachSave` resets the tracker
but leaves deferred IDs, and the event itself carries no seed. For an armed ID, require
the attached client's own `Checks()` to say confirmed as well. It counts a logged ID
confirmed by the log or by the matching seed and slot's server set. Never copy names
from the event. A remote check alone has no local check entry.

**Cost and late names.** `Checks()` holds the client mutex, walks the in-memory log,
copies each check including its time string and looks up confirmation in ordered sets.
It reads no file. Use it once at attachment and once per matching confirmation, never
on a timer. Three bit sets track the five supported placements until
an empty poll, a matching connection and confirmation. Each confirmed candidate enters
an attachment-local list in confirmation order. After confirmation, retry
`Lookup` in the quiet attached field. After an unsuccessful pass, skip 30 poll
steps before trying again. A new confirmation permits an immediate retry.
`CacheIsSaves` requires the bound seed and slot.
A package can fill an empty item name, and a new scout after reconnect can supply a
missing alias. An item-link group can stay unnamed indefinitely. Leave it silent.

**Native handoff.** Consume one ready row per poll step in confirmation order. A
missing name cannot block another complete pair. Validate the single-line UTF-8 label,
then use the same synchronous path as the [Steam previews](native-ui.md#recipient-first-previews).
Check the Chemical Light source, load the [Archipelago texture](native-ui.md#a-texture-package-135),
recheck the player, resolve the field
indicator and prepare a fresh item named `Alice's Hookshot`. Submit it once with
count one through `NotifyItemGet`. Never call a grant. The game owns display,
overflow order and expiry. A failure is logged once with the location. Do not retry
an uncertain submission or open a centered popup. No three-second delay remains.

**Bursts.** The loopback case holds two incoming axes and two confirmed sends
behind a menu. It checks both grants and both submissions in reverse placement order,
including refusal, reload and detach before submission. The fake game records calls
only. Shop, Gift purchase and vestige interactions still need their own UI studies.

**Limits.** A confirmed notice still
waiting in the mod is lost across detach, reload or process exit, including a stop between
the log append and event delivery. There is no presentation journal. As the pinned spec
notes, an unwritable confirmation followed by process exit can allow a repeat event.
A real opening after a remote collect still reports
the check. The server can ignore that duplicate, leaving the same bare check on disk as
a send whose acknowledgment was lost. For restored pending checks, require the first
matching connection to list the location as missing before the resend. This can omit one
notice after a lost acknowledgment across restart.

**Before the first send.** The pinned `Client::Check` returns `kSavedOffline` or
`kSavedUnbound` without queuing a send. Require the same missing-location evidence
for these checks even in the original attachment. Otherwise a remote collection
before reconnect could trigger a false notice. With `kSending` the client queued
the report and may have lost the reply. Keep that check eligible in this attachment
even if reconnect already lists it as checked. These rules only gate the notice.
The library still owns the log, reporting and confirmation.

**Which connection counts.** A matching handshake can already be in the current
event batch, a binding follow-up or the client's buffer when the pickup job runs.
The pinned `Client::Poll` exchanges its event vector under the client lock. For a
new offline or unbound check, wait for the regular poll to return empty after
the older batches drain. Only then can a matching connection arm its notice.
This adds one placement mask and a constant-time transfer, with no extra poll,
log scan or retry. If a genuine reconnect beats that empty poll, its notice can
be missed. An earlier missing list cannot prove that this pickup sent anything.
Restored checks start at attachment, before connecting, and do not wait for this
extra boundary.

**Portable evidence.** `tests/ap/delivery_test.cc` uses the pinned client and loopback
fixture. With the old path, dropping `LocationChecks` after the name cache filled still
showed the send, UC4 showed a queued message, and a disconnect before package delivery
lost the notice. The tests require silence until confirmed, both sends exactly once on
reconnect, a new client with only disk state, a replay, a change of seed at the same
location, delayed package and recipient names and a busy session. A chest
opening after remote collection reproduced a false notice on
restart before the missing-location guard. With the same client, the lost reply still
results in one notice on confirmation.

In a separate loopback case, the character took UC4 and Add4 offline. Another player
collected UC4 before the first send. The original guard announced both the Bow
and Hookshot. The updated guard permits only Add4's Hookshot, with both checks
still reported and UC4 confirmed by replay. The test covers bound and unbound
characters, with and without a cold restart. A further test connected and dropped
without game ticks, took UC4 offline and let the server collect it before reconnect.
The stale handshake announced the Bow before the poll guard. The same confirmation
now stays silent. Both guards postdate the December 29 Steam run
and have portable coverage only for those races. The historical independent
[display study](native-ui.md#stock-renderer-trials-a-and-b) ran separately on
stock Steam. The game crashed during the neutral text trial before any recorded
mount. The approved icon and width tests never ran.

#### Native chest send on Steam

On December 30, 2026 (Babylon local time), Steam 1.53.93354 ran strict build
`992683c` (DLL SHA-256 `4ce70e20057e2588e79fd842ebeba75ac3d86747ddb754c357ca840894e3d34b`).
Offline, disposable character T, AP 0.6.8 seed `59010807195084800806`, Vein slot 1.
The room started empty. After one teleport and the guarded approach, a single E
opened `BP_ItemBox2_1139`. The host logged the withheld Heavy Axe at 19:00:08.160,
sent 611002 at .180 and confirmed at .193.

Of 51 samples, frame 26 had no row, 27 started the animation, 29–43 showed
`Script's Map Height` with the Chemical Light icon and ×1 below the minimap, and 44
was clear. No centered send popup appeared. After expiry, one game-test reload
reconnected and reported 611002 again. No repeat appeared in the 50 reload samples.
After exit the server showed one send, one Script receipt (80001 from 611002),
only 611002 checked for Vein and no Vein receipts. Heavy Axe and Chemical Light
stayed at 0/0 and `WAF_Hammer_B` stayed false through reload. The sampled save
files matched throughout. Normal exit returned 0. Two independent audits matched
the original deployment and all 384 Saved entries after restoration.

Both loads resolved 31 groups without errors. First ticks were 43.0 and 33.5 ms.
`task game-test` passed 16/16. Queue measurements include development commands.

*   The initial Archipelago events step peaked at 10.4 ms. Before opening, the
    worst queue tick was 49.7 ms and the longest step 96.9 µs.
*   During opening, two chest input calls averaged 1.7 µs (peak 3.1 µs), the
    award guard took 200 ns and one ground input observation took 195.9 µs
    (over 10 µs). The worst queue tick was 50.0 ms. The 3.5 ms pickup check
    exceeded the 2 ms carry budget. This measures the whole step including
    check work and cannot isolate the notification.
*   The suite peaked at 217.5 ms per queue tick with 28 ticks carrying work
    and a 3.9 ms character save hook step. After settling, the worst queue
    tick was 377 µs and the longest step 99.1 µs.

This trial covered a single foreign chest send. The mixed previews used synthetic
submissions. Real interleaved grants, remote collection races on this build, delayed
names and other check sources still need separate evidence.

#### Confirmed send on Steam (2026-12-29)

**Verified live in D** on Steam 1.53.93354 Offline at `b03dc53` with the temporary
centered popup (`code-vein-ap.dll` SHA-256 `98110c10…a46a`). All four windows used
that revision and a disposable tutorial save.
The mixed room had seed `59010807195084800806`, Vein in slot 1 and ChecksFinder's
Script in slot 2. The scout cache already named both `Map Height` and Script for
`first_chest` (611002). To separate collection from confirmation, a loopback relay
dropped the first `LocationChecks` before the server, closed the connection and held
the reconnect. It passed through real server messages unchanged.

*   **Before input.** Generation 0 bound slot 1 with zero offline checks merged.
    After `teleport 1 0`, wait for the field player and stable position, then
    `goto heavy-axe-chest`. `nearest 300` showed `St02_Underpass_GameBP.BP_ItemBox2_1139`
    untouched. At full HP in a quiet session the prompt showed only `Open` and E.
*   **Drop.** One foreground-guarded E with a requested 100 ms hold ran between
    frames 34 and 35 (17:26:05.444–05.554 on the game PC). At 17:26:06.860
    `ChestOpened` recorded `withheld=1`, followed by `sending check 611002` at
    06.879 and `disconnected` at 06.893. The chest opened. During the 14.66 s
    hold the server saw zero reports and the screen showed no queued message,
    popup or acquisition row.
*   **Resume.** The server still listed 611002 as missing. The client reported it
    again and logged `confirmed check 611002` at 17:26:21.550. Frame 85 at 21.434
    was clear. One popup began in frame 86 at 21.733, read `Map Height · Sent to Script`
    and faded in frame 96. Frames 97–141 (25.069–38.681) were clear. Heavy Axe
    stayed at 0 carried and 0 stored, `WAF_Hammer_B` stayed false and the gain
    hook counted zero items.
*   **Replay.** Close only the transport, wait for reconnect, then run
    `task game-test` once for the sole reload (generation 1). Both connections
    reported 611002 again with no second popup. Across four connections the server
    received three reports and emitted one checked-location update and one
    `ItemSend`. Script had only index 0 (item 80001, location 611002, player 1).
    Vein received nothing. The chest, replay and reload captures had 142, 62 and
    69 frames respectively. Every sampled foreground owner matched the game.
    Frame starts were 295–362 ms apart within each capture. Shorter changes
    between samples cannot be excluded.

**Performance.** The opening interval included one `ProcessInputButtonEvent` hook
call at 136.2 µs and a 3.1 ms Archipelago pickup check step, both over budget.
After resume the longest queue step was 498.8 µs (Archipelago events). On replay
it was 127.8 µs. The reload passed 15 of 16 suites with no skips. Performance
failed on the 55.6 ms first tick against 50 ms (#89). The measurements do not
isolate the popup's cost.

**Earlier stops.** A single shortcut attempt in A left the chest untouched with
no report in 65 captured frames. In B the forward exited after teleport, before
approach or input. C opened the chest and dropped the report, but one of 134
foreground samples differed from the game PID. Frame 42 still showed `Open`.
The other process was unidentified and the exact key-down time unknown. C stopped
before resume. None of A–C establishes confirmation timing. Each window ended
by normal exit with Cloud off. In each, two independent rehashes matched the
original 190-entry manifest after restoration.

#### Live window, room d (2026-12-29)

**Status:** one bounded window on Steam 1.53.93354, Offline at every title, the mod built from
`e4adb67` with game-mod-libs `5aa6765` (`code-vein-ap.dll` SHA-256 `203188a8…206b`), on #113's
disposable copy of the fixture. Generated room d (seed `58101706869025490448`) had Vein's
`first_chest` (611002) hold Awake MJ018 for Script, the other Code Vein slot, and
`extra_pickups` false in both slots. Before any input the character was bound to slot 1 with
0 offline checks merged, the session was quiet, and the cache
`locations-58101706869025490448-1.txt` held, under its `seed 58101706869025490448 slot 1 count 4`
line, `611002 610000 2 0 Awake%20MJ018 Script Code%20Vein`: the names were known before the
press.

*   **Chest (outbound).** One `teleport 1 0`, one `goto heavy-axe-chest`, the generic `Open`
    prompt, full HP, Heavy Axe and Awake MJ018 0 and 0, `WAF_Hammer_B` false, one E. The award:
    the game's award withheld, `ChestOpened … hold_value=1 … withheld=1`, `sending check 611002`
    19 ms later and `confirmed check 611002` 14 ms after that. No gain, the counts and the flag
    unchanged, the chest opened. The server logged one `LocationChecks` for 611002 and an
    `ItemSend` of Awake MJ018 from Vein to Script, and Script received it. The notice, from a
    capture every ~400 ms: one popup `Awake MJ018 for Script`, first in the frame about 0.4 s
    after the send, fading out about 3 s later, none in the frame before. There was no native item
    notice, and no second popup in the rest of the capture (about 4 s after the send). The mod
    logged nothing more about the check, and no `the notice for check … failed` line.
*   **Coin (vanilla control).** One `goto coin`, the trigger untouched, generic `Pick Up`, one E.
    The award: one `ItemGained` and `LocationTaken … gained=1 … hold_persistent=1`, Antique Coin 0
    and 0 → 1 and 0, no withheld, refused, `Found`, sending or queued line, and nothing new in the
    server's log. The notice: the game's own `Antique Coin x 1` row showed in the frames looked
    at, about 0.9 s and 2.4 s after the gain, with no popup. #111's
    [disabled Coin run](pickups.md#disabled-coin-run) had not seen it.
*   **Cost.** Before the chest, the queue's longest job step was 8.0 ms (Archipelago events) and
    the load's first tick 64.9 ms. After both presses, the longest step was 3.6 ms ("Archipelago
    pickup check", the step that shows the notice; #113's window 5 measured 3.1 ms for the same
    step without one), 1 over its budget. The chest input hook: 2 calls, mean 1.6 µs. `task
    game-test` ran once, last: 15 of 16, with only `performance` failing on the first tick
    (55.9 ms over 50 ms, #89; window 5 measured 52.5 ms).

Everything was put back and hash-checked (190 files, from the shell and the desktop session).
The screenshots and logs are private.

#### Live window, mixed room (2026-12-29)

**Status:** one bounded window on Steam 1.53.93354, Offline at every title, the same disposable
fixture. The build was candidate `0bd1cc4`: this notice with #116's goal report, whose
pickup-check step calls the pickup's report, the goal's, then the notice. It was deployed from a
read-only copy of its development stage, unchanged, and the deployed files matched the candidate's
hashes (`code-vein-ap.dll` SHA-256 `87ec7082…920d`); #116 ran `task game-test` on that DLL, so
the suites didn't run again. The room was generated seed `59010807195084800806`: Vein plays Code
Vein, Script plays ChecksFinder (bundled with Archipelago 0.6.8), and Vein's `first_chest`
(611002) holds Script's Map Height, a progression item. Before the press: bound to slot 1 with 0
offline checks merged, the session quiet, and the cache held
`611002 80001 2 1 Map%20Height Script ChecksFinder` beside `datapackage-ChecksFinder.json`, so the
names were known.

*   **Chest.** One `teleport 1 0`, one `goto heavy-axe-chest`, the generic `Open` prompt, full
    HP, Heavy Axe 0 and 0, `WAF_Hammer_B` false, one E. The award: withheld
    (`ChestOpened … withheld=1`), `sending check 611002` 20 ms later and `confirmed` 13 ms after
    that; no gain, the counts and the flag unchanged, the chest opened, no later line about the
    check. The server logged exactly one `LocationChecks` for 611002 and one `ItemSend` of Map
    Height (80001, flags 1) from Vein to Script.
*   **Notice.** From a capture every ~400 ms: nothing 0.2 s before the send. At 0.19 s after it
    the popup's frame was opening, its text not drawn yet. From 0.6 s to 2.6 s it read
    `Map Height for Script` in full, and by 3.4 s it was gone. It was the only popup, with no
    native item notice. Room d's capture had no frame inside the opening.
*   **Cost.** After the press the queue's longest job step was 3.8 ms ("Archipelago pickup
    check"), 1 over its budget, against 3.6 ms in room d; the chest input hook, 2 calls, mean
    1.7 µs.

Everything was put back and hash-checked (190 files, from the shell and the desktop session).

Live checks still to run: delayed names, a queued collection and its reconnect, a collected
location, a long recipient name, a seed switch and an incoming local item, on a disposable
Offline save.

### Live window (#126)

**Status:** verified live on Steam 1.53.93354, Offline, one bounded window. Every grant was a
**dev grant**, not an Archipelago delivery. No pickup, chest, prompt or story sequence was
touched; Berserker was not.

*   **Setup.** A disposable copy of `issue9-fresh` (prologue), the deployed development build
    unchanged, no `archipelago.cfg`, no Frida. `teleport 1 0` spawned `BP_Player_C` at the
    Underground Entrance Mistle. The title showed no Online Mode label both times.
*   **Steps.** Bursts of 8, 8, 8 and 12 distinct consumables; a +3 Heavy Axe, a +2 Queenslayer
    Thorn and a +0 Heavy Axe; W held while rows showed; Atlas, then a grant and W during its
    dialog, Enter, and one more grant. The first burst was seen only in single screenshots
    (four rows at once); the second was not captured.
*   **Also seen.** Walking back into the Mistle's range opened the game's first-visit
    "Resting at Mistle" tutorial over the notice rows; E closed it. Opening the field menu
    afterwards showed the native popup `You acquired a new voiced phrase.`, whose trigger was
    not traced.
*   **Evidence.** Private, in the worktree's ignored `local/reward-presentation/`: the plan,
    the burst scripts and their logs (`burst*.log`), the mod's `host-log.txt`, screenshots
    `01-entrance.png` to `11-after-dialog-item.png` and the once-a-second captures `cap3` to
    `cap5` with contact sheets.
*   **Restoration.** After a normal quit from the field menu and the title: `Saved` matched
    its 384-row manifest, `SaveGames` matched bt's `20261227-165835-126-before` backup, and
    the loader, logs, scripts, crash folder and `deployed.json` matched their backup, checked
    again independently from the desktop session. The tunnel, lock and desktop were released.

## Prompt study (#91)

### Player scenarios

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
| Delayed names, offline cache, missing data, travel, hot reload | | unverified in #91 |

### The vanilla prompt names nothing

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

### Order and timing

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

### Refresh: observed behavior only

**Status:** partial. The probe called the native `FieldTriggerBase:UpdateActionButtonString`
with the player at 16738 ms while the supplied Add4 text was shown. Frida does not run its
listeners for calls made from inside another listener, so the probe could neither see nor
rewrite any `GetActionButtonString` call nested in that refresh. No call was logged.

| Screenshot | Time | Prompt |
|---|---|---|
| `08-add4-supplied-pending.png` | after the refresh call | still `Pick Up: item details pending` |
| `09-add4-after-update-vanilla.png` | about 12 s later, after the popup call at 27638 ms | `Pick Up` |

What restored the vanilla text, and when, is not established. Whether a native hook can
rewrite a refreshed prompt in place was left open in this study.

### Supplying the text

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

### The award and its notice stay native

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
fallback for previews. The false is the popup's only answer
([native-ui](native-ui.md#the-field-huds-native-surfaces)), so it doesn't say the call was
refused.

### The `Lookup` contract

**Status:** library contract at game-mod-libs `e64ae13` (`archipelago/SPEC.md`, "Location
contents"; `LocationContents` in `location_cache.h`). Not exercised in #91.

`Lookup` gives the item ID and name, the receiving slot, its name and game, `own_world` and the
progression, useful and trap flags. It gives no count. The count of this world's item comes from
the shared item table's `count` ([data contract](../data/README.md)). A remote item has no count
in Archipelago. The cache is per seed and slot, works offline once the slot has connected, keeps
an empty name until the data package arrives, and a damaged file is not used at all.

| Case | Historical proposal for #91 | Status |
|---|---|---|
| Own item, name known | `<action>: <name> ×<count>` (no `×1`) | unverified |
| Remote item, names known | `<action>: <item> for <player>` | unverified |
| Contents cached, item name empty | `<action>: item details pending`, with `for <player>` when known | unverified in #91 |
| No cached contents for this seed and slot | `<action>: no Archipelago data` | unverified |
| Location already collected | the scope's collected state (#95) | unverified |

The proposal ruled out showing the vanilla article or another slot's data. It kept the
game's action word from the original text.

### Reuse for shops

The display path does not carry over: shop slots are a list widget with names, icons and prices
([shops.md](shops.md)), not a field trigger. These parts carry over: the `Lookup` text rules,
`FText` from `Conv_StringToText`, and the rule that a foreign item is shown and never placed in
the inventory. A shop slot shows an icon, so the display-only article and texture question in
the scope stays open there.

### Historical candidates

These options were unverified in #91 and are outside the current plan.

*   Replace `Func` on the two Blueprint `UFunction`s with a mod thunk that runs the original and
    rewrites the return value, instead of a global `ProcessEvent` hook. The Blueprint classes
    load with the level and leave at the title and at garbage collection
    ([engine.md](engine.md#blueprint-classes-when-they-load)), so the binding and its undo would
    follow them.
*   Hook the native caller of `GetActionButtonString` and rewrite after it.

### Evidence and cleanup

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

*   What resets the item page's `DisplayCount`, and `MaxDisplayNumber`'s authored value (four
    rows were seen) ([lifetime](#lifetime-and-stacking-of-the-item-notice)).
*   Sound for every surface: no audio was captured.
*   The trigger of the `You acquired a new voiced phrase.` popup seen in the #126 window.
*   Presentation of the boss reward (#114), shops, Gift learning and mastery (#131) and vestige
    restorations, and of true deliveries and randomized local rewards on screen
    ([#127's list](#acquisition-feedback-127)). For the
    [outbound notice](#outbound-notice-123), verify interleaving with real grants, delayed
    names, cold restart and a seed switch on Steam (#107, #123).
*   Whether the null `NotifyItemGet` at a withheld ground award shows anything (#111).
