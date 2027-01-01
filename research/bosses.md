# Boss area rewards

Steam 1.53.93354. The [census](locations.md#keys) supplies the arena identities and
configured rewards. The [flag experiments](progress-flags.md#underground-entrance-and-home-base)
show why a symbol is context for a reward observation. Setting `Boss_St02` or advancing past
it can imply defeat without awarding Oliver's items. A Mistle can set a Depths defeat symbol
back to false.

## Native entry points

Static analysis of the Steam executable and the reflected declarations in the Dumper-7 dump:

*   `/Script/Extensions.BossAreaBase:MulticastGainRewards` is a multicast RPC with no arguments.
    The thunk tail-jumps through the arena's vtable at byte offset `0x5F0`
    ([engine.md](engine.md#hooking-a-member-function)) to a jump stub (RVA `0x6B1CB0`) and the
    common implementation at RVA `0x6A0B170`, described below.
*   `/Script/Extensions.BossAreaBase:IsLastPhase` returns the comparison directly. Its
    implementation at RVA `0x6979770` reads `CurrentPhase` (enum at `+0x388`) and compares it
    with the result of the last-phase helper at RVA `0x6AD140`, which the multicast also calls.
    The names in `EBossAreaPhase` are `PrePhase1` (0), `Phase1` (1), `PrePhase2` (2) and
    `Phase2` (3).
*   `BossAreaRewards` and `BossAreaRewardsToGuest` use the reflected struct `BossAreaReward`
    (`0x40` bytes); `CooperativePlayRewardToHost` and `CooperativePlayRewardToGuest` use
    `BossAreaCooperativePlayReward` (`0x10` bytes). The configured lists include entries the
    original call can skip, such as a one-time reward that has already been given.

The common implementation, found from the vtable slot above, in call order (`llvm-objdump` of
the Steam 1.53.93354 exe; the addresses are RVAs on that build, and the order and the field
offsets are how to find them on another):

1.  The first call gets the world; the second (RVA `0x4F4630`) checks it, and the function
    returns at once when the check is true.
2.  The third call is the last-phase helper (RVA `0x6AD140`), compared with `+0x388`. At the
    last phase, or with `bGetAchievementAtPhase1End` (`+0x5BA`), the function calls the
    achievement helper (RVA `0x9CFA20`, passing `bIsAragami` at `+0x4A9`) and then a helper at
    RVA `0x6AACE0` (a jump stub to `0x696BCD0`).
3.  It calls the last-phase helper again; only at the last phase does it call RVA `0x6AB1A0`
    (a jump stub to `0x696C4B0`). That helper reads only the co-op lists: it sets the byte at
    `+0x5B8` and passes `CooperativePlayRewardToHost` (`+0x578`) when the arena's net role is
    authority, else `CooperativePlayRewardToGuest` (`+0x588`), behind a check at RVA
    `0x828C80`.
4.  It ends with a tail jump to RVA `0x6AAD50` (a jump stub to `0x696BED0`). That helper checks
    the last phase (or `+0x5BA`) again and walks `BossAreaRewards` (`+0x598`, a `TArray` whose
    count is at `+0x5A0`), with `BossAreaRewardsToGuest` (`+0x5A8`) beside it.

```text
146a0b1c4: call 0x1406ad140        ; last-phase helper
146a0b1c9: cmp  %al, 0x388(%rbx)   ; CurrentPhase
146a0b1d4: call 0x1406ab1a0        ; co-op lists, last phase only
146a0b1e1: jmp  0x1406aad50        ; tail helper
14696c055: lea  0x5a8(%r15), %rdx  ; in the tail helper: BossAreaRewardsToGuest
14696c05c: lea  0x598(%r15), %rcx  ; BossAreaRewards
14696c068: mov  0x598(%r15), %rdi  ; its data
14696c06f: movslq 0x5a0(%r15), %r12 ; its count
```

Both helpers run inside the one multicast call, so the host list's count is the narrowest place
to withhold one arena's host reward without skipping the call or the co-op and guest paths.
Oliver's single host row (`DA_WeaponArticle_Hammer_A_Col2`, count 1) has
`GainOnlyOnce = false` with an empty `SymbolForGainOnlyOnce` and `ArticlesForGainOnlyOnce` in
the census: the table alone does not say whether an owner receives a second Sledgehammer.

The census has at most six entries across an arena's four lists. The observer keeps each
call's tick, object slot, address and phase in a fixed, game-thread-local buffer. A job processes
one call per step. It rechecks the slot and phase before calling `IsLastPhase`. The journal
includes the battle phase number (1 or 2) and the call's tick, which consumers can use to
correlate with separately logged flag and item events.

## Live battles

The Steam 1.53.93354 runs used an Offline disposable Underground Entrance save. Checkpoint
teleports shortened travel. The test harness reduced selected enemies' HP so the fights
could finish from ordinary combat hits. The game ran its own death, reward and flag paths.

Oliver Collins (`St02_Underpass_Enemy.BP_BossArea_St02`) called the reward multicast once
with `CurrentPhase = Phase1` and `IsLastPhase = true`. The configured host list contained
one Juggernaut Sledgehammer (`DA_WeaponArticle_Hammer_A_Col2`), the guest list was empty,
and each co-op list contained one `DA_Item_Other_EnhanceOath_2`. Frida saw the weapon's
`WAF_Hammer_A_Col2 = true` write inside the reward call, followed by
`SetGameProgress("Boss_St02", true)` after it returned. The journal recorded the reward
and weapon flag together:

```text
journal BossRewards tick=7927 actor=BP_BossArea_St02 level=St02_Underpass_Enemy ... defeat_symbol=Boss_St02 ... phase=1 ... host_0_article=DA_WeaponArticle_Hammer_A_Col2 host_0_count=1 ...
journal FlagSet tick=7927 name=WAF_Hammer_A_Col2 map=BoolMap old=0 new=1 setter=SetGameProgress
```

The reward observer did not need a change in the ordered story symbol to identify the event.

The Swirling Flood miniboss Ghastly Flesh
(`PDFixed13_Enemy.BP_BossArea1`, `bNotGoal=true`) also called the multicast once in its final
Phase 1. We continued the same disposable save in a fresh Offline session, positioned the
player and Yakumo in the arena, lowered the enemy's HP and sent normal weak-attack input
through `BaseInputController:InputKeyForAction`. Combat awarded Swirling Flood Key 1.
The reward row was one-time with an empty `SymbolForGainOnlyOnce`.

```text
journal BossRewards tick=2458 actor=BP_BossArea1 level=PDFixed13_Enemy ... defeat_symbol=Boss_PDFixed13_Sub1 ... phase=1 not_goal=1 ... host_0_article=DA_DungeonBossKey5_1 host_0_count=1 ...
journal ItemGained tick=2458 article=DA_DungeonBossKey5_1 count=1 owner=BP_Player_C_0
journal FlagSet tick=2458 name=IAF_DungeonBossKey5_1 map=BoolMap old=0 new=1 setter=SetGameProgress
journal FlagSet tick=2504 name=Boss_PDFixed13_Sub1 map=BoolMap old=0 new=1 setter=SetGameProgress
```

The miniboss's defeat write lagged the award by 46 ticks. The reward event carries the
arena's configured defeat symbol even when the progress journal reports the write later.

Both sampled arena Blueprints had vtable `0x2D06FD0` and entry `0x6B1CB0`, shared with
the native class's default object. The in-game suite also compared the reward dispatch on
three loaded Void District arenas against the native default object, after hot reload.
The performance suite called the native RPC on that default object through `ProcessEvent`.
It has no world or recipients and produced no journal event. Its 1,000 idle calls averaged
22 ns after integration with #69. The Swirling Flood reward observer took 800 ns on its
recorded call. The first tick took 38.8 ms after the integrated hot reload, compared with
39.9 ms for the preceding #69 build after a reload in the Underground.

The live suite failed at the reward dispatch check with its expected implementation RVA
increased by one. With the correct expectation and game-thread-local buffer, all 14 suites
passed again after hot reload at the Underground Entrance. The first tick took 40.8 ms
and the 1,000 idle reward observations averaged 20 ns.

At the Underground Entrance Mistle, two 12-second stationary samples in the same Offline
save and game process measured 8.3 and 7.8 µs mean mod tick work on #69, then 8.2 and
8.2 µs after deploying #70. Frida was detached for all four samples. Mean frame time was
16.7 ms throughout, and neither build walked the object array during the samples.

## Oliver: lost fight and the boss checkpoint (#114)

Steam 1.53.93354, 2026-12-27, Offline, a disposable copy of the Underground Entrance baseline
(the one #70 used), the deployed development build. A Frida probe recorded the reward call,
`BossAreaBase` functions and progress writes without changing anything. Before the fight the
`inventory` command reported no Juggernaut Sledgehammer carried or stored.

The development command `teleport 1 3` asks for a spawn at `St02_Underpass_GameBP.BP_CheckPoint_Boss`.
It put the player straight into Oliver's intro, with no walk through the mist wall. The only
flag it changed was `DecideBuddy` (0 to 1). When the intro ended, the arena called
`OnPolyFinished`, `MulticastOnEnemySpawned`, `OnPlayerSpawned` and `MulticastStartBossBattle`,
and the scenario rewrote `e01700` with its unchanged value.

The player then stood idle and lost. Each death called the arena's
`OnAbortByPleyerCharacterDeath` about 5 s before the respawn. The mod journaled `PlayerDied`,
and the respawn rewrote 60 boss defeat symbols with their unchanged values (`FlagWritesUnchanged
count=60`). There was no reward call, no `Boss_St02` write, no `WAF_Hammer_A_Col2` write and no
`MulticastFinishBossBattle`. The Sledgehammer count stayed zero. A lost fight leaves the
reward and defeat evidence untouched, and `OnAbortByPleyerCharacterDeath` marks it.

```text
journal FlagSet tick=7992 name=DecideBuddy map=BoolMap old=0 new=1 setter=SetGameProgress
probe t=24809 call BossAreaBase:MulticastStartBossBattle on BP_BossArea_St02
probe t=69614 call BossAreaBase:OnAbortByPleyerCharacterDeath on BP_BossArea_St02
journal FlagWritesUnchanged tick=13592 count=60 setter=SetGameProgress
probe t=74535 call BossAreaBase:OnStartPhase1BySkipPrePhase1 on BP_BossArea_St02
probe t=74596 call BossAreaBase:MulticastStartBossBattle on BP_BossArea_St02
```

Journal ticks are the mod's; probe times are milliseconds since the probe attached. The probe's
six `OnAbortByPleyerCharacterDeath` calls came with no `reward-enter` event.

**The boss checkpoint is a confound.** Every respawn after the spawn request returned the player
to Oliver's arena, not to the last Mistle. The first respawn restarted the battle through
`OnStartPhase1BySkipPrePhase1` and `MulticastStartBossBattle`. Later respawns called the arena's
`OnPlayerSpawned` while Oliver kept attacking. The probe recorded six deaths in 5.3 minutes
with no input sent. Oliver's hits closed the pause menu before its exit could be chosen, so the
window ended by closing the game window while no save was in progress. Presumably the spawn
request made `BP_CheckPoint_Boss` the respawn point. Don't use `teleport 1 3`, or any spawn at a
boss checkpoint, to reach a boss. Start from a save at an ordinary Mistle and walk in, so that a
death returns the player to that Mistle.

The withheld victory, the scripted Berserker Core, the cold Continue and the already-owned
control did not run here. The withheld victory ran in a later window (next section).

## Oliver: the withheld victory (#114, window 4)

Steam 1.53.93354, 2026-12-28, Offline, the mod at 1ea5112 (the development build), a disposable
copy of the #9 all-items save at Mistle 2 (`Boss_St02` absent, `WAF_Hammer_A_Col2` false, the
boss checkpoint unset, the arena inactive, undefeated, phase 0, no Sledgehammer carried or
stored). That save has an assisted history from #9: 27 pickups, six chests and two Mistles
reached with help. Nothing here says anything about the ordinary route or a respawn.

**The approach.** One `goto oliver-outside` put the player at (-17973.0, -10341.0, 40800.2), and
10 s later the arena still read inactive, undefeated, phase 0. With the probe attached and
reporting a healthy status every 2 s, the player walked east on foot in short taps:
-17784.7, -17589.0, -17386.0, -17190.4. During the fifth tap the arena called
`OnActorBeginOverlap` and `MulticastExecuteFlowDiagramWithCallback`. The game then moved the
player to `BP_ScenarioPlayerStart_BossArea` (-16159.2, -10342.0, 40861.1) and played the intro.
The trace doesn't show where the overlap happened, so it doesn't place the entry point.

**The fight was assisted.** Once the battle started (`CurrentPhase` 1), a callback the probe
ran on the game thread every 120 ms or so set the player's health to 845, set Oliver's health
to 1 once at the start of the phase, and alternated an `AttackA` press and release, at least
210 ms apart, through the current, freshly resolved player controller. Oliver died 6.8 s after
`MulticastStartBossBattle`. This shows what the reward call does, not how a normal fight goes.

**The award was withheld for one call.** The probe hooked the arena's `MulticastGainRewards`
vtable entry, the jump stub at RVA `0x6B1CB0` that leads to the implementation at `0x6A0B170`.
On entry, the arena was `BP_BossArea_St02`, `IsLastPhase` true, phase 1, active, not yet
defeated, and its host list held exactly one row, `DA_WeaponArticle_Hammer_A_Col2` ×1. The
probe set the host list's count (`+0x5A0`) to zero for that call and put it back on return. The
other three lists were untouched (counts 1, 0, 1, 1 before, 0, 0, 1, 1 during). The rest ran
natively, in this order:

```text
probe t=134320 call BossAreaBase:MulticastOnEnemyDead on BP_BossArea_St02
probe t=134998 call HumanContextComponent:Client_AddExp on HumanContext
probe t=134999 reward-enter last=true rows=[Hammer_A_Col2 x1] counts=[1,0,1,1]
probe t=134999 withheld counts=[0,0,1,1]
probe t=135000 reward-return counts=[1,0,1,1]
probe t=136215 call BossAreaBase:MulticastFinishBossBattle on BP_BossArea_St02
probe t=136215 progress Boss_St02=1
probe t=195282 progress e01803=1
journal BossRewards tick=21809 actor=BP_BossArea_St02 defeat_symbol=Boss_St02 phase=1
```

After the win, `inventory` reported no Sledgehammer carried or stored, and no `WAF_Hammer_A_Col2`
write was traced. Haze (`Client_AddExp`), `Boss_St02`, the end of the battle, the outro
(`OnPolyPlayed`, `OnPolyFinished`, `OnFinish`) and `e01803` came as in a normal victory. The game
also wrote `WAF_Hammer_B` = 1 twelve times, at each spawn or cutscene change, through another
caller. That symbol is a different hammer. Apart from two hitch notices, the unfiltered trace
had no tick errors and no stale-actor or fault events. The probe was ready to stop changing
anything if one had appeared.

**The Berserker Core was not reached.** At the red vestige, E played the story scene. `e01806`
was written, then `e01900` 1 s later, and the memory `Memory_e01900` loaded. Walking it on foot
played two of its scenes and then reached no further: every path ended at an edge. The memory's
end is the overlap of `TriggerBox6_3` at its gate, near (-2960, -2280, 330), which plays
`Memory_e00000_End1sec` and calls `BP_MuseumUtility:FinishMuseum`. Nothing else in the level's
cooked script finishes it, and the pause menu didn't open inside it: no skip was found in that
script or in the menus seen. #9 reached the gate only by placing the player at the trigger
boxes. Its record of that includes a read below the floor and two resets to `PlayerStart_1`, so
it isn't a route to repeat. After the
probe detached, `IAF_BloodCrystal_CrystalCore_154` read false, and the journal had no
`ItemGained`.

**Recovery.** There was no way out of the memory, so the window ended by closing the game window
while no save was in progress. The original saves and the deployment were restored and checked
against their backup: all six save files matched.

**Still open.** Whether the Core, the travel afterwards and a cold Continue are unchanged after a
withheld win, and the already-owned control, did not run. They need the memory finished first.

## Oliver: the reward replacement (#115)

**Status: partial.** Two assisted Steam 1.53.93354 wins verified replacement and delivery
to Script. The second exercised the revised guard that keeps the check before withholding.
Reloading between the award and its journal event was tested on fakes only.
The static findings use `llvm-objdump` and Dumper-7's `FunctionsInfo.json`.

**The award call.** In the tail helper (stub at RVA `0x6AAD50`, body at `0x696BED0`; see "Native
entry points"), the walk over `BossAreaRewards` awards each row with one direct call to
`CharacterHelper:GetItemOrWeaponOrJinkaku`'s body (RVA `0x4E3110`, the one the mod already guards for
chests: [chests.md](chests.md#award-call)). The call comes after the row's probability check and
passes the row's article (`+0x0`), count (`+0x8`), degeneration (`+0xC`) and grind (`+0x10`). After
it, the row's `SymbolForGainOnlyOnce` is written only when `GainOnlyOnce` is set, which Oliver's row
isn't. To find the call on another build, look in the tail helper's row loop (stride `0x40` from
`+0x598`) for the `call` to the guarded body. Neither the co-op helper (`0x696C4B0`) nor the
achievement helper (`0x696BCD0`) calls that body directly.

```text
14696bf05: mov  %r15, %rcx             ; the arena
14696bf08: call 0x141df4250            ; r13 = the award's target
14696c068: mov  0x598(%r15), %rdi      ; BossAreaRewards
14696c26d: mov  %r13, %rcx             ; target
14696c279: mov  -0x38(%rdi), %rdx      ; the row's article
14696c281: call 0x1404e3110            ; GetItemOrWeaponOrJinkaku's body
```

**The recipient.** The target is the result of RVA `0x1DF4250` called with the arena and 0.
`GameplayStatics:GetPlayerCharacter`'s exec thunk (RVA `0x2334B60`, through a jump stub) calls the
same function. The award therefore goes to `GetPlayerCharacter(arena, 0)`, the local player, which
`cv::Player` also finds through `GetPlayerCharacter`. The helper returns before any row if that
character is null, is flagged in the object array, or fails a further check (RVA `0x4F4630`).

**Not proof of the final phase.** The tail helper walks the host list when the phase is the last one
*or* when `bGetAchievementAtPhase1End` (`+0x5BA`, reflected) is set. A host award alone therefore
doesn't prove a final-phase win.

**The replacement.** The mod uses the existing guard and does not write the host list. The probe's
`Num = 0` from window 4 isn't used: the mod has no write to game memory.

*   Before the reward call, the hook arms only when the AP layer's rule matches. The arena's
    `BossDefeatSymbol` must be the rule's (`Boss_St02`), the host list must hold exactly one row of
    the catalog's vanilla article and count (`DA_WeaponArticle_Hammer_A_Col2` x1), `IsLastPhase`
    must return true in that call, and a local player must exist.
*   Inside the call, the guard withholds the first award that matches the armed target, article and
    count, once, on the game thread. Other awards go through: the co-op row, a second identical
    call, another recipient, another article, and the mod's own grants, which pass the guard first.
*   The guard first keeps the check in the attached character's placement set. If that fails,
    the game gives the weapon. The guard marks the call's journal entry immediately. A later
    nested reward or a phase change cannot undo it. The hook disarms on return.
*   The original always runs, so Haze, `Boss_St02`, the battle's end and the story stay the game's.
    Without the award guard, every boss stays vanilla, and the first tick logs why.

**The check.** Oliver is one more placement in #111/#113's set (`Ground::kOliver`, catalog
location 611003, key `Boss_St02`). The matched host award is the evidence. A defeat flag,
a vanilla award, another arena or a received Sledgehammer never counts. The journal's
`BossRewards` reports `award_withheld` for inspection. Reporting to the server uses the
placement set and the library's check log.
The library also delivers the replacement item, as a Found item for an own-world
placement or as the server's item otherwise. The goal is #116's and isn't reported here.

The rule depends on the state, since a boss can't be refused at its reward: the fight is the point
of no return.

| State | Rule | A win |
|---|---|---|
| No config, the rig (no catalog location), a save proven to have no binding | vanilla | the game's Sledgehammer, no check, no error |
| A character of the other kind of room (`pickup_eligible` false) | vanilla | the game's Sledgehammer, no check, no error (no cross-credit) |
| Attached, the configured kind of room, Oliver a check | replaced | withheld, evidence kept with the attached character |
| The same, while a report waits (the snapshot blocked), the log is validated or blocked, the session is busy or the room unreachable | replaced | as above. The report waits for `HasUnreportedPickup` and goes out once |
| Unattached, not proven (attempt pending, delayed or failed, awaiting the first snapshot, a title load) | vanilla | the game's Sledgehammer, and an error: check 611003 isn't recorded |

In the transient rows, the evidence goes straight to the attached character's host set
(`RequireAttachedSlotForEvidence`). It skips the ground placements' `snapshot_blocked` drop, which
exists there because a refused pickup can be taken again later. In the unattached row nothing tells
the mod whose check it would be, so it gives the vanilla weapon and logs an error. The fix belongs
to the entry gate (#119, #121), which should refuse the fight in that state. It isn't handled here.

**Where a win is durable.** The guard sets the placement bit before skipping the award.
The host keeps it by save ID and kind of room across a hot reload. Losing the queued journal
event on reload or losing the arena before inspection no longer loses the check. The server
report still waits for a quiet session. A normal shutdown tries to report when safe.

Once the library successfully writes the check log, the check can survive process exit.
A bound character uses the slot log. An unbound character uses its save-specific log until
binding. The portable offline restart test wipes the host's state and still sees 611003 reach
the server. Deleting the log as well makes that test fail.

**Risk on process exit.** A check accepted in memory by `Check()` can still fail to reach disk.
If the game exits before the check is persisted or received by the server, the win can be lost.
The same risk applies while a report is blocked or a session is busy. The fight may already be
saved as defeated. The mod has no second store and never infers a reward from `Boss_St02`.

A reward call that the 16-entry buffer per tick can't record is never armed, so it stays vanilla.

Two additional portable cases cover a nested call after withholding and a hot reload before
the arena event runs. Both keep the check. The assisted win below predates this change.

Portable tests (`tests/cv/pickups_test.cc`, `tests/ap/delivery_test.cc`), each proved red once
(`local/115/red-*.log`, ignored). The cv tests: one withheld award inside the call; a second
identical award and the co-op row given; no withholding without the rule, for another symbol,
another count, a second row, another recipient, another article or a call not at the last phase; a
withheld event kept through a phase change; nothing armed after a call with no award. The AP tests:
one check sent once from the withheld award only; a received Sledgehammer, a vanilla award and
another arena counted nothing; an own-world item given once with no Sledgehammer; an already
checked Oliver still replaced with nothing more given; a busy session held the report until quiet;
evidence taken while the snapshot was blocked was sent once afterwards; offline, a reload, then
reconnect sent it once with no second report; offline, then a restart with the host's state wiped,
reached the server from the check log alone; no config, the rig and the other kind of room stayed
vanilla with no error.

### The replacement in a real win (#115, 2026-12-28)

Steam 1.53.93354, Offline, the mod at a5018c9 (the development build), generated room `a` (seed
name 60093394692345760402: Vein's 611003 gives Script Awake MJ018), a disposable copy of the
unbound #111 fixture T (save ID 91a31d3fc6f9d391). Before entry the character bound to slot 1
with no offline checks, the real session read quiet, `Boss_St02`, `WAF_Hammer_A_Col2` and
`e01803` read false, no Sledgehammer was carried or stored, and neither slot had a check or a
receipt. One `teleport 1 0`, one `goto oliver-outside` (its arena guard passed), and seven short
taps east. The arena activated with the player at x −16933, and the intro played.

**The fight was assisted**, as in window 4 but without its reward interceptor. A disposable Frida
script, attached from 10 s after the move, held the player's HP at the value it read at attach
(844.21 of 844.21; window 4's 845 was another save's). It set Oliver's HP to 1 once at the start of
phase 1 and alternated `AttackA`. It writes nothing to the reward lists or the progress flags. It
stopped and removed its hooks when it read the arena defeated (121 s after attach), and its session
then ended on its own timer. This shows what the mod does at a real reward call, not how a normal
fight goes.

**What the mod did.** The journal logged `BossRewards` for `BP_BossArea_St02`: `Boss_St02`,
phase 1, `award_withheld=1`, one host row `DA_WeaponArticle_Hammer_A_Col2` ×1. Then
`sending check 611003` and `confirmed check 611003`, and no error or warning. After the win:

*   `Boss_St02` read true and `WAF_Hammer_A_Col2` false;
*   no Sledgehammer was carried or stored;
*   `RPCServer_GainItem` had given nothing;
*   the game wrote `e01803` itself later.

The server received one `LocationChecks [611003]` from Vein ("Vein sent Awake MJ018 to Script"),
and Script's receipt 0 is item 610000 from location 611003, slot 1. Haze and an on-screen notice
weren't read.

**Where the check lives.** The mod's durable check log for the slot holds `check 611003` and
`confirmed 611003`, written at the win. The game wrote no native save in the window: the save
files' hashes were unchanged when they were restored. So the server and the check log have the
win, and the character's save doesn't. A player whose game ends before the next save would load
before the fight with 611003 already checked, the case the portable "already checked" test covers.
That case wasn't run in the game.

**Timing.** Kept apart, because they measure different things:

*   **The win, instrumented.** `perf` read right after the win, before any reload: `hook
    BossAreaBase:MulticastGainRewards` made 1 call, 247.2 µs (mean and worst), over the 10 µs
    slow threshold and the 1 µs mean budget. `guard CharacterHelper:GetItemOrWeaponOrJinkaku` made
    1 call, 400 ns, within its 2 ms budget. Frida's `ProcessEvent` hook was attached during that
    call, and the hook's armed path calls `ProcessEvent` (`IsLastPhase`, `GetPlayerCharacter`),
    so the number includes Frida's cost. It is one instrumented sample, not a verdict on the budget.
*   **The idle benchmark.** `task game-test` (after Frida had gone): the same hook, 1,000 calls
    on the default object, mean 21 ns, worst 200 ns. That is the path that doesn't arm.
*   **Unknown.** The armed path's cost without Frida hasn't been measured.

**`task game-test`**, once, last, after the assist's session had ended and no Frida process was
left: 14 of 16 suites passed. `bosses` was skipped (no boss arena loaded after the win), and
`performance` failed on the first tick after the reload: 55.1 ms against its 50 ms budget (#89).

**The exit.** After the win the field showed no HUD next to the red vestige, and Esc opened no
menu, so there was no way to the title without the vestige (the Core) or more travel. With no
save icon on screen and no `Save` or `SaveASync` call since the last read, one `CloseMainWindow`
from the desktop session closed the game in 4 s with no crash report (window 4's fallback). Saves,
configuration and deployment were then restored and checked independently: 190 entries, no
difference.

Not covered: the Core, travel, a cold Continue and a revisit after the replaced win; a win
without assistance; an own-world replacement's grant and notice; a player who already owns a
Sledgehammer; `bGetAchievementAtPhase1End` on Oliver's arena.

### Recording in the guard (#115, 2026-12-28)

On `dd68ebb` the guard validated the slot and kept the check before skipping the award.
The same assist and route ran on a fresh copy of fixture T in a fresh room `a`, Offline.
The journal showed phase 1 and `award_withheld=1`. The mod sent and confirmed 611003.
The server saw one `LocationChecks [611003]`. Script received exactly one Awake MJ018
(610000) from Vein at that location. The game set `Boss_St02`. The Sledgehammer was
still 0 carried and 0 stored, and `WAF_Hammer_A_Col2` stayed false.

With Frida's `ProcessEvent` hook attached, the single reward observer call took 183.7 us
(over the 10 us slow threshold). The award guard took 15.6 us on its one call (under 2 ms).
These measurements include instrumentation. The unassisted cost remains unknown.

## Oliver: the goal (#116)

**Status: partial.** Tested on fakes, and one assisted live win on the combined build
([live](#the-goal-in-a-real-win-116-2026-12-29)). No loss, busy session or reload while pending
has been run in the game.

**The victory signal.** The goal is the catalog's `goal_location` (611003, key `oliver`, defeat
symbol `Boss_St02`). The mod's evidence for it is the `BossRewards` event of that arena, which
`cv/bosses.cc` emits only for a reward multicast at the last phase: `IsLastPhase` read inside the
call when the award was withheld, read again when the job runs otherwise. It counts with the award
withheld or given by the game, so it doesn't depend on check 611003. #114 showed that a lost fight
makes no reward call, only `OnAbortByPleyerCharacterDeath`
([lost fight](#oliver-lost-fight-and-the-boss-checkpoint-114)). In #115 each of the two assisted
wins emitted one such event ([real win](#the-replacement-in-a-real-win-115-2026-12-28),
[recording in the guard](#recording-in-the-guard-115-2026-12-28)). None of these produce the event,
so none can claim the goal: 611003 already checked on the server (a release or `!collect`),
`Collected()`, a received Sledgehammer, `Boss_St02` or any other flag, a grant, or another
arena's reward.

**Recording and reporting.** No new hook or store. The victory is kept as a pending flag in the
host's state beside the character's pickup evidence. It has the same key form, by character and
kind of room (`cvap.<kind>-goal.binding.v1.<save>`), and is separate from Oliver's numbered
placement. It is kept in one of two places, never both:

*   **The withheld award.** The award guard (`KeepOliverCheck`) sets the flag together with
    611003, inside the reward call that it has proved final. The queued `BossRewards` job then
    skips it (`award_withheld`), so the win is reported once.
*   **The game's own award.** The `BossRewards` event sets it, for example when the guard
    couldn't keep the check. It does so only for the attached character of a generated room, in
    its Offline field and with the same active slot (`RequireAttachedSlotForEvidence`).

Otherwise:

*   no config, the rig, or a character proven to have no binding: nothing is recorded, as for the
    check;
*   unattached while that isn't known, or a changed slot: an error (`recording the Archipelago goal:
    ... the goal is not recorded`).

The report waits on the existing pickup job. It runs in the field once the session is quiet and
the slot is unchanged (`RequireAttachedField`). It has the pickup evidence's gates: it waits while
a grant's unfinished binding write or report blocks the snapshot, while an unbound log is being
validated, or while that log is blocked. A busy session, a time out of the field (such as a
cutscene) or one of those gates only delays it. A save unloaded with its snapshot blocked leaves
the victory in the host, unreported, for that save's next attachment. The flag survives a hot
reload. A busy departure leaves it in the host for the character's next attachment, as it leaves
the pickup evidence. Another character
never reports it. The pickup job then calls the library's `Goal()` once, clears the flag and logs
`goal reached; reported to the client library`.

`Goal()` returns nothing, so the submission log stops there. The library writes the `goal` line to
the slot's check log and sends `StatusUpdate` (`CLIENT_GOAL`) if connected. It sends both again on
every connection (game-mod-libs' `archipelago/SPEC.md` at the pinned commit, "Checks belong
to the slot"). That covers offline, reconnect and a cold restart. An unbound
character's goal goes in its unbound log, which is merged when it binds. A replayed or later win
reports again, and the server treats that as idempotent. Log warnings come out through the existing
diagnostics.

**Server confirmation (#116).** In Archipelago 0.6.8, `MultiServer.update_client_status` calls
`on_goal_achieved` on the first transition to `CLIENT_GOAL`. Its `broadcast_text_all` sends a
`PrintJSON` of type `Goal` with the winner's team and slot. The pinned session's `OnPrint` retains
both. The mod accepts that pair only after a compatible generated room handshake matching the bound
seed, slot and name. A disconnect clears the pair. The room-wide congratulations text, the local
report, a check confirmation and another slot's victory cannot trigger the notice.

The existing event job waits for a quiet attached field, grant readiness and the HUD indicator,
then attempts one centered native **Archipelago goal complete!** notice per attachment.
The fixed caption uses no packet text. There is no grant, chat, new protocol traffic or
replay queue. Detaching discards a pending notice. A disconnect after acceptance but before receipt
can leave a completed slot without a notice. Replaying the status does not repeat the broadcast.
The packet carries no seed or connection ID of its own.

Loopback tests use the server packet shape for a live report and a cold replay of an offline win.
Both lacked the notice before the change. Subsequent check confirmations fence the unrelated and
duplicate messages in the live-report test. A covered field, a different active save slot
and a missing HUD after the player becomes ready each defer the notice.

An isolated 0.6.8 MultiServer run used the pinned client and a simulated Oliver win in the
swaps room (seed `81884490062645558975`). The server saw one check for 611003 and one
`StatusUpdate` with status 30, then broadcast one `Goal` for team 0, slot 1. The fake game
recorded one completion notice, one Awake MJ018 and no Sledgehammer. This checks the packet
handling and the replacement reward together. Steam visibility through Oliver's outro remains
to be verified.

**Where it can be lost.** The host's state ends with the game process, as the pickup evidence's
does. If the game exits while the session is busy or outside the field, before the report, the
victory is gone. A quiet shutdown reports it first (`FinishChecks`).

Portable tests (`tests/ap/delivery_test.cc`), each proved red once (`local/116/red-goal.log`,
`local/116/red-busy.log`, `local/116/red-host-state.log`, `local/116/red-host-reload.log`,
`local/116/red-gates.log`, ignored):

*   only the goal arena's call reports it, with the award withheld or the game's; 611003 already
    on the server, a received Sledgehammer, another arena or no win send no `StatusUpdate`;
*   a busy session, then a time out of the field (standing in for the outro), sends nothing,
    and the goal is sent once in the quiet field;
*   offline, then the game exits with the host's state wiped: the goal reaches the server from
    the check log alone, and a replayed win only repeats it;
*   a changed slot logs one error for the check and one for the goal, and sends neither.
*   a busy win then a hot reload: the goal is sent once in the quiet field;
*   a busy win, then the title: another character of the same room sends nothing, and the
    winner's return in a quiet session sends the goal once;
*   a win while a failed grant write keeps the snapshot blocked sends nothing, nor does the
    title; loading that save again sends the goal once.

The blocked log and the unbound log's validation have no goal test of their own. The goal uses
the same gates as the pickup evidence. A departure forced by validation, with the snapshot
blocked, is untested too.

The test harness's hot reload keeps the module's static state, so it can't fail on state lost
from a plain field. The reload test went red only once host state was taken away (follow-up,
standards review of #116).

### The goal in a real win (#116, 2026-12-29)

One window on the Steam build, with the combined dev build `0bd1cc4` (#123's `e4adb67` and #116's
three commits, conflict resolved as the pickup report, then the goal, then the display), DLL
`87EC7082…`, so it is not this branch's head alone. The room was generated room a from the v1
world, served fresh (seed `60093394692345760402`; Vein's 611003 holds 610000 for Script). The
disposable fixture T was booted Offline and bound quietly to slot 1 with 0 offline checks merged.
Then came one `teleport 1 0` and one rest at the Entrance Mistle, the native save: GameData
`19AF022A…` became `5095C03D…`, and the log said `character binding: snapshot slot 1`. Only the
server forward was dropped. The mod logged `Archipelago: disconnected` and the session read quiet.
After that: one guarded `goto oliver-outside` and #115's unchanged assist (`d06bfa72…`), with the
arena inactive, undefeated, at phase 0 and HP 844 before the fight. The first seven forward taps went
west, because the camera faced west after the goto. Walking back east activated the arena. There
was one win, by the assist alone.

In the game, in this session:

*   `BossRewards` tick 36327 at 01:18:10.684, `Boss_St02`, `award_withheld=1`; then `check 611003
    queued for reconnect` (.687) and `goal reached; reported to the client library` (.689): 5 ms
    after the event, offline, quiet and in the field. The report came during the death sequence,
    before the outro. The outro didn't delay it, and its delay is still unmeasured for a session
    busy at that moment.
*   Read after the win, before any exit: `Boss_St02` true, Sledgehammer 0 carried and 0 stored. No
    native save followed the win: the save files kept their 01:13:44 hashes up to the close.

Durable AP progress, kept apart from the game's state:

*   Before any reconnect, after the close, the slot's check log held `check 611003` and one `goal`
    line, both at 09:18:10Z. The server transcript had no `LocationChecks`, `StatusUpdate` or goal
    from Vein, and both slots had nothing checked.
*   With the forward restored, a cold start, Offline and Continue. The Continue loaded the 01:13:44
    Entrance save from before the fight, so the game's own state after it is the pre-fight state.
    `Boss_St02` wasn't read after the Continue. The first connection sent `LocationChecks`
    [611003], then `StatusUpdate` 30. The server logged `Vein (Team #1) has completed their goal`
    once, and Script received 610000 from 611003. The mod logged `confirmed check 611003` and no
    new goal line. The check log only gained `confirmed 611003`.
*   The game-test's reload made a second connection, which resent both (the library's replay).
    The whole transcript has one item send, one goal notice and one `Goal` broadcast. No second
    reward call was seen: there was no fight after the Continue, and the mod log read at 01:27:10
    has no `BossRewards`. That session's full mod log wasn't kept.

Cost: `MulticastGainRewards`' observer took 171.8 us on its one call (#115: 183.7 us), and the
guard took 14.2 us. The pickup job's step that carried the goal took 5.8 ms, 1 over the queue's
budget (#115's check alone: 3.2 ms). The game-test after the Continue passed 15 of 16. Performance
failed: the first tick took 54.5 ms against 50 ms, as #115's run failed at 68.5 ms. After its reload
the queue had no step over budget.

Exit: after the win the field showed no HUD and Esc opened no menu, as in #115. One
`CloseMainWindow` from the desktop session closed the game. The saves were unchanged and no save
icon showed. The same call over SSH had reached no window. The Continue session ended through the
menu's Quit Game.

Not run in the game: a loss before a later win, a win in a busy session or outside the field, and a
reload while the goal is pending. Offline and quiet, the report is immediate, so no reload was
tried with the assist attached. These remain portable tests only.

## Oliver: the entry path (#119)

**Status: partial.** The code path is static: `llvm-objdump` of the Steam 1.53.93354 exe, the
Dumper-7 declarations and the cooked Blueprints' Kismet (the story audit's readers). The addresses
are RVAs on that build, and how to find each one is given with it. Live, under "Where" below: the
west wall's position and a standing point outside it (#134), a first on-foot approach that stopped
short (#114, window 3), the first recorded activation in #114's window 4, and #119's passive trace
of a first activation (window A), and window B2's simulated closed gate: the chosen refusal set
and cleared by command on the #9 fixture, with no Seal involved (below).

The census lists three `BP_BossWall_C` actors as `Walls` of `St02_Underpass_Enemy.BP_BossArea_St02`
(`BP_BossWall01` to `03`). Each has a `BP_MistWall` attached. `AreaActivate` is the trigger volume
`BossArea_ActivateVolume_2`. A `BossWallBase` (`/Script/Extensions.BossWallBase`) holds a
`BlockWall` (`ABlockingVolume`, `+0x380`), its `MistWall` (`+0x388`), a `MoveDistance` and the
block wall's collision profile names before and after. Its only reflected function is
`OnActorHit`. The disassembly gives this order of events:

1.  **Approach.** The native `BossAreaBase:OnActorBeginOverlap` body (RVA `0x6A0E770`, reached
    from its exec thunk through a jump stub at `0x6B2B80`) acts only with authority, with
    `bIsActiveBossArea` (`+0x3E5`) false, the host actor as the other actor and `AreaActivate`
    (`+0x4D0`) as the overlapped one. It then calls a helper at `0x6BAAD0`, not yet identified,
    that sets an unnamed byte (`+0x4E0`) while it runs and, if `AreaActivate` overlaps the
    host, calls another unidentified function (`0x69EF40`). No write to `bIsActiveBossArea` has
    been traced statically on this path; live, it was set during the `0x69EF40` call (window A,
    under "Where").
    `BP_BossArea` binds its own `ActivateAreaBeginOverlap`, which grows `AreaActivate` from
    `PreBattleScale` (0.7 for Oliver) to 1.0 once the host enters, then unbinds itself. Its
    Kismet (the story audit's decoder on the cooked `BP_BossArea`): `ReceiveBeginPlay`, with
    authority, sets `AreaActivate`'s scale to `PreBattleScaleAtPrePhase1Skipping` if
    `IsPrePhase1Skip()`, else `PreBattleScale`, and adds the binding to `AreaActivate`'s
    `OnActorBeginOverlap`; `ActivateAreaBeginOverlap`, if `GetHostActor` is the other actor, sets
    the scale to (1, 1, 1) and removes that binding. It activates nothing. The census gives both
    scales as 0.7 on `BP_BossArea_St02`.
2.  **The mist.** The native `BossWallBase:OnActorHit` exec thunk has one caller of its body
    (`0x6B2BE0`). The body continues only for a character whose wall has a `BossAreaBase` owner
    (`AActor::Owner`, `+0x90`). The host must overlap the owner's `AreaActivate`, and a facing or
    velocity test against the hit must pass. It then calls the pass-through helper (stub
    `0x6A9650`) with the wall, `BlockWall`, the actor and the arena. It sets the wall's byte at
    `+0x3B9`. A second wall function makes the same checks and also calls the pass-through when
    the actor is inside `BlockWall`. It may be a tick. To find it, look for the pass-through
    stub's only other call site (call at RVA `0x6A30E8F`): a scan of every `call`/`jmp` rel32
    in the executable sections finds those two callers and no others. The function is not
    named yet: no reflected function or vtable slot leading to it has been traced.
3.  **The start.** `MulticastTryStartBossBattle` reaches its body (`0x6A0C300`) through vtable
    slot `+0x610`, beside `MulticastGainRewards` at `+0x5F0`. The body sets a pending byte
    (`+0x3E7`). With `bIsActiveBossArea` set and the predicate at `0x6AF470` true, it clears the
    byte and tail-calls the start helper at `0x6C0010`. The same scan finds three other call
    sites of that helper, each after a call to the predicate (`0x6A0B9FC`, `0x6A14B71`,
    `0x6A302A6`). Their functions are not identified. A start that is not ready yet stays
    pending.

```text
1406b2fd1: call 0x1404e2b80          ; wall hit body: host actor
1406b2fd6: mov  0x4d0(%r15), %rcx    ; owner's AreaActivate
1406b2fe0: call 0x141af34a0          ; overlap test, else return
1406b32ba: mov  0x380(%rdi), %rdx    ; BlockWall
1406b32ca: call 0x1406a9650          ; pass-through
146a30cc4: mov  0x4d0(%rbp), %rcx    ; second wall function: the same overlap test
146a30e76: call 0x1422bb980          ; the actor's position inside BlockWall, else return
146a30e8f: call 0x1406a9650          ; pass-through
146a0c310: movb $0x1, 0x3e7(%rcx)    ; TryStart body: pending
146a0c325: cmpb $0x0, 0x3e5(%rbx)    ; bIsActiveBossArea
146a0c331: call 0x1406af470          ; ready predicate
146a0c33d: movb $0x0, 0x3e7(%rbx)
146a0c349: jmp  0x1406c0010          ; start helper
146a0e7a4: cmp  0x4d0(%rbx), %rdi    ; overlap body: the overlapped actor is AreaActivate
146a0e7b0: call 0x1406baad0          ; unidentified helper (sets +0x4e0)
```

`OnAbortByPleyerCharacterDeath`, `OnStartPhase1BySkipPrePhase1`, `OnBeginPolyPlay`, `OnFinish` and
`OnTransitionToPhase2` have no native exec: they are Blueprint events the native code fires.
`BP_BossAreaBase` also defines `GetActionButtonString`, which returns 「中に入る」 ("Enter"). The
arena class is an `AActor`, not a `FieldTriggerBase`, and nothing native has been traced
calling it.

The static path suggested the wall hit, before the pass-through, as the earliest point to refuse,
assuming the block wall holds a player outside until then. The live approaches don't support that
for a first encounter: on foot, the player went past the west wall's position without being stopped,
and in window 4 the intro followed an arena overlap callback instead (under "Where"). The leading
hypothesis was that a first entry starts at the `AreaActivate` overlap (1), and window A supports
it for one first entry: the player's overlap of `AreaActivate` activated the arena, with no wall
hit or pass-through before the intro. Three things limit a gate at the wall in any case:

*   **Activation may come before the wall.** The approach overlap (1) calls its helpers
    before any wall hit, and they may activate the arena. In vanilla that would happen whenever
    a player walks up to the mist, so a gate at the wall couldn't prevent it. The live check has
    to record the arena's state before and after the approach, and then compare refusal against
    the state after the approach.
*   **There is a second pass-through.** The second wall function (2) can pass a player into the
    arena without a hit. Skipping the `OnActorHit` body alone therefore can't prove refusal. A
    live window has to show that no pass-through comes from that path while refusal is on.
*   **A start can wait.** A start can stay pending (`+0x3E7`) and begin later from one of the
    other callers. Refusal has to show no pending byte and no start at all, not just an
    immediate start that didn't happen. Refusing at the pending stage (3) would also be too
    late, because the player is already inside.

First encounter and retry are separate cases. Both on-foot approaches so far (#114, under "Where")
were first encounters: `Boss_St02` and the boss checkpoint unset. For a retry, in the [lost fight
above](#oliver-lost-fight-and-the-boss-checkpoint-114) a death called
`OnAbortByPleyerCharacterDeath` and the restarted battle went through
`OnStartPhase1BySkipPrePhase1`, but `teleport 1 3` had spawned the player in the arena, so that run
never crossed a wall. Whether a death after an on-foot entry resets the walls, `bIsActiveBossArea`
and `AreaActivate`'s scale for the next entry is open.

Where, kept apart by evidence:

*   **Verified live** (#134's first walk: Steam 1.53.93354, 2026-12-28, the mod at 98c7321, Offline,
    a disposable copy of the #9 all-items save). At Mistle 2, `goto oliver-outside` (a development
    command) refused without moving and read the west wall `BossWall_Block01_2` at (-17473.0,
    -10381.0, 40860.0): its level position plus 40,000 in z, the frame the arena actor also has. The
    arena read inactive, undefeated, phase 0, and the same after a death in the corridor and the
    respawn at Mistle 2. That death came before any wall, so it says nothing about a reset after an
    entry. In #134's floor window (same fixture) one guarded `goto oliver-outside` stood the
    player on the ramp at `(-500, 40, -59.8)` from that wall, and the arena read the same right
    after and 10 seconds after (engine.md, "Positions and approach points"). No wall was crossed.
*   **Live, a first approach that stopped short** (#114, window 3: Steam 1.53.93354, 2026-12-28, the
    mod at 1ea5112, Offline, a disposable copy of the #9 all-items save with `Boss_St02` and the
    boss checkpoint unset). One `goto oliver-outside` put the player at (-17973.0, -10341.0,
    40800.2), and 10 s later the arena read inactive, undefeated, phase 0. Walking east on foot then
    reached (-17140, -10459, 40870), 333 east of the west wall's centre, with no mist seen and no
    boss UI. That no boss event was recorded is inconclusive: #114's ProcessEvent trace logged no
    event of any kind after attaching, its filter doesn't name Blueprint-only functions such as
    `ActivateAreaBeginOverlap`, and it logged 482 tick errors (access violations) with no
    timestamps, so when they happened during the window isn't known. The arena's state wasn't read
    at the end point.
*   **Live, the first recorded activation** (#114, window 4,
    [above](#oliver-the-withheld-victory-114-window-4): the same build, fixture and `goto`). Short
    taps east read -17784.7, -17589.0, -17386.0 and -17190.4 (y about -10347, z rising to 40860.5):
    on foot past the projected west wall slab. During the next tap the arena logged
    `BossAreaBase:OnActorBeginOverlap` and, 1 ms later, `MulticastExecuteFlowDiagramWithCallback`.
    The probe's 2-s status read `bIsActiveBossArea` 0 just before (94 ms before the overlap) and 1
    at the next one, about 1.9 s after it; the phase stayed 0 through the intro. The game then put a
    new pawn (`BP_Player_C_1`, `OnPlayerSpawned`) at `BP_ScenarioPlayerStart_BossArea` (-16159.2,
    -10342.0, 40861.1), and more `OnActorBeginOverlap` calls came around that spawn. The intro movie
    ran 45 s, then `e01700` was written and `MulticastStartBossBattle` came 0.6 s later; phase 1 by
    the next status. The trace's filter named only `BossAreaBase:` functions, so it shows no wall
    function either way; it doesn't log the overlap's actors, `MulticastTryStartBossBattle` or the
    pending byte.
*   **Live, a passive trace of a first activation** (#119, window A: Steam 1.53.93354, 2026-12-28,
    the mod at c505fa9, Offline, the same fixture and one `goto`, which landed at (-17973.0,
    -10341.0, 40800.2), the arena unchanged 10 s later). An attach-only Frida probe logged the arena's
    bytes at the entry and return of the overlap path's native functions, the reflected overlap and
    wall-hit parameters, and the player's position every 250 ms. Taps east read -17777.3, -17581.6,
    -17385.9 and -17190.3; then the pawn drifted to -16989.
    *   **The overlap.** Between position samples at x -17054 and -17010 (y -10345), the reflected
        `OnActorBeginOverlap` came with `BossArea_ActivateVolume_2` as the overlapped actor (the
        arena's `AreaActivate`) and `BP_Player_C_0`, the player, as the other, beside
        `ActivateAreaBeginOverlap`. The arena's bytes were all 0. Nested inside it: the body's stub
        (`0x6B2B80`), the helper `0x6BAAD0`, then `0x69EF40`, at whose entry `+0x4E0` was already 1.
        `MulticastExecuteFlowDiagramWithCallback` ran during `0x69EF40`, and at its return
        `bIsActiveBossArea` was 1; at `0x6BAAD0`'s return `+0x4E0` was 0 again. So the arena became
        active within the `0x69EF40` call; which instruction, there or in a function it calls, wrote
        it isn't traced. `DecideBuddy` was written 7 ms later.
    *   **Walls.** Before the intro, no wall hit (native body or reflected `OnActorHit`) and no
        pass-through call was logged. The walls' block profiles read `GEZ_BossWallBefore` until the
        fight.
    *   **The intro and the start.** A new pawn (`BP_Player_C_1`) appeared at the scenario start,
        overlapped `AreaActivate` twice with the arena already active (the overlap body ran, its
        helpers didn't), and the intro ran 45 s. When it ended (`OnPolyFinished`) the three mist
        walls activated, and with `MulticastOnEnemySpawned` the predicate (`0x6AF470`) first ran
        with the pending byte (`+0x3E7`) at 1; `e01700` came 6 ms later. The probe's last reading of
        0 was at a 250-ms sample shortly before. Neither the TryStart stub nor a reflected
        `MulticastTryStartBossBattle` was logged. The stub (`0x6B20D0`) is a lone `jmp` to the body
        (`0x6A0C300`); the exe holds one pointer to it, presumably the vtable slot, and no other
        rel32 `call`/`jmp` to the body. So no call of the body was seen, and what set the pending
        byte is open: no other writer of `+0x3E7` has been traced.
        The fight pawn (`BP_Player_C_2`) appeared at (-17038, -10345, 40899) and overlapped
        `AreaActivate`, and so did Oliver and Louis, with no change. The predicate then ran about
        every frame from one caller, and 0.6 s after the intro the start helper (`0x6C0010`) was
        called from the call site at `0x6A302A6`, with the pending byte already 0, followed by
        `MulticastStartBossBattle` and phase 1. The block profiles then read `GEZ_BossWallAfter`.
    *   **The loss.** The player stood idle. The native wall-hit body ran at least 60 times in the
        fight (the probe logged its 1st and 60th call, no 120th), with no pass-through and no
        reflected `OnActorHit` for Oliver's walls. On the death came
        `OnAbortByPleyerCharacterDeath`, the mist walls deactivated, and the `Boss_PDFixed*` and
        `Boss_Tower*` flags were written 0; `Boss_St02` and `WAF_Hammer_A*` weren't written. The
        probe stopped by design when the arena went stale on the reload, and the player respawned at
        Mistle 2. The arena's state after the respawn wasn't read.
*   **Static only.** #134's dump of the cooked level, in level coordinates: the east wall
    `BossWall_Block02` at (-14340, -9684, 850), the north wall `BossWall_Block03` at (-15593, -8392,
    840), and `AreaActivate` at (-15900, -10050, 800) with a box of half-extents 1550 × 1650 × 600.
    Assuming the box keeps that centre when scaled, the west wall's centre is about 23 units outside
    the box at full scale and about 488 at 0.7. If the west slab's half-extents (50 × 500 × 500, yaw
    0) include its actor's scale, #114's window 3 walk crossed the slab's volume. On the same
    fixed-centre assumption at 0.7, its end point is 155 west of the box's west edge (-16985) and
    inside it in y and z. Whether a player overlaps the box depends on the actors' extents (the
    capsule's) and where the contact is, so these numbers don't predict the overlap test or say what
    starts the fight. Window 4's last reading before its overlap call (-17190.4) is 205 west of that
    0.7 edge, and a tap moved about 200: consistent with an `AreaActivate` contact on those
    assumptions, not a measurement of it. Window A's overlap came between samples 69 and 25 west of
    that edge, and the capsule's radius is 55 (#134): consistent with a contact at the 0.7 box, and
    again not a measurement.
*   **Not seen.** The instruction that wrote `bIsActiveBossArea`, what set the pending byte, a
    wall hit or pass-through before a start, the arena after a loss, and any retry on foot. #134's
    own walk from
    Mistle 2 was stopped by a Lost in the corridor north of it, so the corridor-to-ramp route is
    unwalked.

Static, from the cooked `St02_Underpass_Enemy` level (`_0_P` pak, tagged properties read with the
story audit's package reader) and the pak's `DefaultEngine.ini`:

*   **`AreaActivate`'s collision.** `BossArea_ActivateVolume_2.BrushComponent0` has profile
    `GEZ_BossWall_OverlapPawn` (QueryOnly in the ini) and object type `ECC_WorldStatic`, and its
    serialized responses equal the profile: Pawn Overlap; WorldStatic, WorldDynamic, Visibility,
    Camera, PhysicsBody, Vehicle, Destructible and `GEZ_Bullets` Ignore. Its body
    (`BodySetup_519`) is simple-as-complex.
*   **The west block wall.** `BossWall_Block01_2` is a `BlockingVolume` cooked with `BlockAll`,
    no overlap events and no step-up; window A read `GEZ_BossWallBefore` on it at run time. Both
    `GEZ_BossWallBefore` and `GEZ_BossWallAfter` (object type `GEZ_PawnBlockVolume`) block Pawn,
    and `GEZ_Pawn`, the game's profile for a character's root, blocks `GEZ_PawnBlockVolume`, yet
    window A's player walked about 440 past the wall before activation and was stopped at -17368
    during the fight. So before the fight something other than its responses (its position or its
    collision enabled, not traced) keeps it from blocking.
*   **Walls against the box.** The walls sit on the full-scale box's faces (west -17473, east
    -14340, north y -8392, against the centre (-15900, -10050) and half-extents 1550 × 1650). At
    0.7 every wall is 475 to 503 outside the box (west 488, east 475, north 503), on the
    fixed-centre assumption, so no player at a wall can meet either wall path's `AreaActivate`
    precondition while the box is at 0.7.
*   **Past the arena.** `FieldTrigger_Item_UC7` ("Near tunnel to City Center", census
    (-11931, -8433, 792)) is at the arena's height, east of the east wall.

Refusing a first entry, the chosen approach: while the gate is closed (the Seal not received), set
`BrushComponent0`'s Pawn response to Block, and put back its original named profile before the
next approach. The static reasoning follows; window B2 (below) checked parts of it once, with the
gate simulated by command:

*   **A real block.** The brush's object type is WorldStatic and `GEZ_Pawn` blocks WorldStatic,
    so with Pawn set to Block both halves block. Character movement sweeps are queries, and the
    brush is QueryOnly.
*   **No overlap.** A blocking pair makes no overlap, so neither of the arena's two bindings fires
    (the Blueprint's `ActivateAreaBeginOverlap` and the native `OnActorBeginOverlap`). The scale
    stays at 0.7, and the binding stays in place. Skipping only the native body would leave the box
    grown and the binding gone.
*   **No new reach.** A player kept out of the 0.7 box reaches only what a vanilla player reaches
    before the trigger. Leaving the trigger open but inert would open the inactive arena instead,
    with the east exit beyond it.
*   **Other actors.** Every Pawn-type mover that blocks WorldStatic is kept out too: Lost, and an
    NPC (`GEZ_PawnForNPC`). Oliver spawns at `MulticastOnEnemySpawned`, and Louis joins at
    `e01700`. Bullets, camera, sight and physics keep their responses. Hit events on the volume and
    navigation aren't traced.
*   **Restoration.** In UE 4.18 a per-channel change makes the body's profile name read `Custom`,
    so the restore is `SetCollisionProfileName` with the original name, compared on all 32
    channels, the type and enabled. Whether the restore alone begins an entry, or the next step
    does, is what the window has to show.
*   **The block wall as a fallback.** It can't serve: its responses already block before the fight
    and it doesn't, so it would need a position or enable change.

Live, the first attempt stopped before any change (#119, window B: Steam 1.53.93354, 2026-12-29,
the mod at 876f52f's source, Offline, the same fixture). The precheck matched window A's, and one
`goto oliver-outside` landed at (-17973.0, -10341.0, 40800.2). A 200 ms w+d tap moved the player
to x -17836 at yaw 0. The probe attached with the arena at S0. On the block command its check of
the player's root class (`CapsuleComponent` by exact name) failed before the setter, so nothing
was written and there was no entry. The game exited normally from the menu, the saves came back
identical to the window's backup, and the disposable saves were unchanged. The SDK dump names
`BP_Player_C`'s `CollisionCylinder` an `AppCharacterCapsuleComponent`, a `CapsuleComponent`
subclass, which explains the failure; the next probe checks the player's
`Character.CapsuleComponent` (+0x3F8) by `isA` instead. The bundle that ran in B is no longer
kept (its copy on Babylon was overwritten by B2's); B's logs are.

Live, a simulated closed gate (#119, window B2: Steam 1.53.93354, 2026-12-29, the mod at 876f52f's
source, Offline, the same #9 fixture). The gate was simulated: the probe set and cleared the block
on an operator command. No Archipelago Seal was checked, sent or received, and the mod's own gate
wasn't involved. The precheck matched window A's (`Boss_St02` absent, `WAF_Hammer_A_Col2` false),
and one `goto oliver-outside` landed at (-17973.0, -10341.0, 40800.2). The probe attached with the
arena's bytes all 0. Once, in this one approach:

*   **Before.** `BrushComponent0`: `GEZ_BossWall_OverlapPawn`, object type WorldStatic, enabled
    QueryOnly, responses as cooked (Pawn Overlap). The player's capsule
    (`AppCharacterCapsuleComponent`, the root of `BP_Player_C_0`): `GEZ_Pawn`, Pawn,
    QueryAndPhysics, blocking WorldStatic, radius 55. `AreaActivate` at scale 0.7, its bounds
    centred on (-15900, -10050, 40800) with half-extents 1085 × 1155 × 420 (west face -16985), no
    overlaps.
*   **Blocked.** `SetCollisionResponseToChannel(Pawn, Block)` read back with the profile name
    `Custom` and only the Pawn response changed, and not overlapping. Four taps east (w+d) moved the
    player to -17648, -17452, -17257 and -17072. A push of 300 ms moved 32 to -17040: the face
    less the capsule's radius. No overlap call, arena call, wall pass, mist change or arena byte
    change was logged while blocked, and the mod's journal has no progress write in that time.
*   **Restored.** `SetCollisionProfileName(GEZ_BossWall_OverlapPawn)` read back the original name,
    type, enabled state and all 32 responses. The restore alone, with the player standing at the
    face, started nothing in 24 s.
*   **The next step.** The next tap east gave the vanilla first entry, as in window A:
    `ActivateAreaBeginOverlap` and the overlap call with `BP_Player_C_0` and the arena's bytes at 0,
    then `MulticastExecuteFlowDiagramWithCallback`. A new pawn followed at the scenario start,
    `DecideBuddy` was written (0 to 1), and the intro ran 45 s. Then came the mist walls,
    `MulticastOnEnemySpawned` with the pending byte at 1, and `MulticastStartBossBattle`.
*   **The loss.** The player stood idle. On the death came `OnAbortByPleyerCharacterDeath`, the
    mist walls deactivated, and the probe stopped when the arena went stale. The player respawned
    beside a Mistle (a screenshot; the position wasn't read). The journal shows no `Boss_St02`
    write. The game exited normally from the menu. The saves came back identical to the window's
    backup, the deployment matched, and the disposable fixture was unchanged.

This shows, for one first approach on one fixture, that the block kept the player out with no
overlap, that the named profile put back the cooked settings, and that the next step ran the
vanilla entry. It doesn't show: a real Seal gate, a retry after a death or any later approach, an
approach from another side or speed, other actors (Lost, NPCs) against the block, the block's hit
events, or a level reload while blocked.

The comparable state is in memory only: the arena's six bytes, the walls' mist bytes, `+0x3B9`
and block profile, `AreaActivate`'s scale and overlap state, the arena's reflected calls, every
`SetGameProgress` write (the mod's journal; `DecideBuddy` and `e01700` come with a real entry),
and the player pawn. `SetGameTempProgress` isn't hooked, and the save files change with position
and play time, so restoring the fixture with its hashes is the only check on them. The windows'
plans, probes and logs are local (`local/119/b/`, `local/119/b2/`).

## Oliver: the Seal gate policy (#121)

**Status: partial.** A portable policy, tested on fakes (`tests/ap/delivery_test.cc`). The gate
that enforces it in the game is [below](#oliver-the-seal-gate-in-the-game-121). The containment
mechanism is #119's ([entry path](#oliver-the-entry-path-119)); the policy doesn't depend on it.

`ap::OliverEntryFor(game_thread)` gives `kOpen`, `kSealMissing` or `kUnknown` for the current
character, in this order:

1.  No config: open, which is vanilla play.
2.  No attachment: open only where the load proved the save has no binding (the ground
    placements' `UnattachedAward`), otherwise unknown.
3.  A character of another kind of room than the configured one: unknown.
4.  The rig: open, because its room has no Seal.
5.  A generated room with `oliver_seal` false: open.
6.  The save's own Seal (`OliverSealReceived`: an applied receipt, or a Found Seal in the
    binding's pickups): open, whether `oliver_seal` is true or not read yet, as in a cold Continue
    offline. The exception is a character whose room was refused as incompatible since its load
    (`RefuseIncompatibleRoom`): an incompatible Connected leaves the setting empty and suppresses
    the connection, and the policy then gives unknown.
7.  `oliver_seal` true without the Seal: missing. Unknown while the setting isn't read, or while
    the client can't list the receipts below the save's N (an item list that doesn't verify, or a
    server rollback).

The setting is read from the bound character's Connected with the existing `OliverSeal`, the same
way as `extra_pickups`. It stays with the character across a disconnect, and the next character
on the same connection takes it over. The receipt is read from the binding with the existing
helper. There is no new persistence: the mod keeps only a cached result, which is cleared when a
binding is attached and after a successful report of a Seal. It is read again on the next query,
never on a tick. A checked 611003 (a release or `!collect`), a received Sledgehammer, the goal or
any game flag is never an input, so none can open the gate. #116's goal path is unchanged.

Portable tests, the first run red against a stub that always answered open
(`local/121/red-entry.log`, ignored, six failures); then green:

*   no config, the rig and a room with `oliver_seal` off: open; the rig's character under a
    generated-room config: unknown;
*   enabled, with 611003 checked on the server and a Sledgehammer received: missing, and no
    `StatusUpdate`; the Seal given while waiting opens the gate once delivered, with no reload;
*   enabled, with the Seal: open, still open after a disconnect, and open after a cold Continue
    offline (host state wiped) from the save's receipt and the item list cache, before the room is
    read (`local/121/red-cold-receipt.log` against the stricter first version, which waited for
    the setting);
*   no connection this session and no Seal: unknown; an incompatible room loaded after an open
    one: unknown, despite the Seal in the save (`local/121/red-incompatible.log` with the
    incompatible exception removed);
*   with the invalidation after a recorded Seal removed, the arrival-while-waiting case failed
    (`local/121/red-record.log`).
*   against a stub that always answered unknown, every assertion that expects open failed (no
    config, the rig, the setting off, the Seal's arrival, the disconnect, the cold Continue before
    and after the room is read, and the open start of the incompatible and first-bind cases), as
    did both missing checks (`local/121/red-open.log`, from the standards review of 6067f56).

*   a new, unbound character loaded after one with the Seal, binding on its first connection to
    the same seed and slot, whose server history is then empty, so it receives no Seal: missing
    as soon as it is bound. The existing bind handling gives it the room's setting from that
    connection. With the cache's clearing at attachment removed, this case read open
    (`local/121/red-attach.log`). In the same run the no-connection case also failed, from the
    previous test case's cached receipt: the test harness keeps the module's state between cases.

## Oliver: the Seal gate in the game (#121)

**Status: partial.** Tested on fakes and in two live windows on one approach (below). In W1 the
first entry without the Seal was blocked, the Seal opened it, and the gate stayed open across a
loss. In W2 the save written after that loss, which held the Seal, was continued cold and
offline, reconnected, and the retry was won with an assist. The closed gate was seen only after a
teleport and after a hot reload, on the west approach: not after a cold Continue or a loss while
the Seal is missing, nor on the other approaches. So `oliver_seal` stays off by default.

The gate uses #119's window B2 mechanism. While the arena is idle, it sets the `AreaActivate`
brush's Pawn response to Block, and it opens by `SetCollisionProfileName` with the profile name
read before the block. The work is split in two:

*   `ap/oliver_gate.cc` asks the policy and decides.
*   `cv/arena_gate.cc` does the collision work.

No flag, position or arena field is written. Only the Pawn channel changes.

**When the gate is checked.** It is checked on a new settled field, a Connected, a new character
(`ResetDelivery`) and a recorded Seal. Each of these is tried at the next tick. A deferred
attempt waits 30 ticks before the next one. A deferred attempt is one with:

*   no quiet Offline field or grant safe point;
*   the arena's level not loaded;
*   or the player or partner in the trigger.

Nothing runs while the gate isn't due.

**Closing.** The arena closes unless the policy says open, and kUnknown closes too. Closing needs
a quiet Offline field and `GrantReady`, but not an attachment. So an unknown answer while waiting
for the first binding still closes, and a stale block can't be stranded. An open answer while
the native slot isn't the attached save's counts as unknown.

**Opening.** The arena opens at once, with no field or session condition, and only if this module
holds it. The release before unload runs in `FinishChecks`' game-thread step, before the step
returns early when there is no client.

**Finding the arena.** The lookup is bounded and runs only at a due job:

1.  The world comes from `GameViewportClient.World`.
2.  In `World.StreamingLevels`, the lookup takes the entry whose `GetWorldAssetPackageFName` is
    `/Game/Environment/St02_Underpass/Maps/St02_Underpass_Enemy`, then its `LoadedLevel`.
3.  It reads that level's `Actors` in place (`ue::FindLevelActor`). Before the walk, it checks
    that the count is between 0 and Max, that Max is at most 8192, and that the data can be read.
    There is no walk while the level is listed but not loaded (kNotLoaded). A loaded level without
    the arena (kAbsent) is not retried; a new connection or character in that field walks it once
    more. A deferred retry in the same level
    reuses the arena found before, checked with `StillAt` and the rule, so it doesn't walk again.
    Dev builds log each walk's level, actor count and time.
4.  It skips holes and dead or foreign entries: each one is checked to be live in its slot and
    outered to the level.
5.  It takes the `BossAreaBase` whose `BossDefeatSymbol` is `Boss_St02`.

`ULevel::Actors` at +0xA0 isn't reflected. It is sourced from the Dumper-7 SDK (Steam
1.53.93354) and confirmed live in W1: the bosses suite requires every arena the object walk finds
to be found by the lookup in its own level, and it found `BP_BossArea_St02` in
`St02_Underpass_Enemy`'s PersistentLevel (278 actors).

**Identity checks.** The arena's `AreaActivate` must be a `TriggerVolume` outered to the level.
Its `K2_GetRootComponent` must be a `BrushComponent` outered to the volume.

**What a close requires.** All of these must hold before the write:

*   The arena is idle: not active, not defeated, `PrePhase1`.
*   The brush reads `GEZ_BossWall_OverlapPawn`, WorldStatic, QueryOnly and Pawn Overlap.
    Anything else is left alone, as someone else's change.
*   `IsOverlappingActor` is false for the player character and for the partner's actor.

After the write, the brush must read `Custom`, Pawn Block, WorldStatic and QueryOnly. Otherwise
the profile is put back.

**What an open requires.** The brush must still read `Custom`, Pawn Block, WorldStatic and
QueryOnly. A replacement profile that blocks pawns is someone else's and is left alone. After
the restore, the original name, WorldStatic, QueryOnly and Pawn Overlap are checked.

**The record.** What was closed is kept in the host's state as plain data, so a later load of
the DLL can still open it after a reload whose release didn't run:

*   the arena's and brush's slots and addresses;
*   the original profile name.

Before any use, the record is checked against the game:

*   both slots still hold their objects;
*   the arena is a boss arena whose trigger's root is the brush;
*   the original name is `GEZ_BossWall_OverlapPawn`;
*   for an open or a repeated close, the brush reads Custom, Pawn Block, WorldStatic and QueryOnly.

Otherwise the record is dropped and nothing is touched. There is only ever one record.

**Log lines.** A close logs `arena gate: closed <brush>: <before> -> <after>`, and an open logs
`arena gate: opened ...`. Each gives the profile name, object type, collision kind and Pawn
response read back. Only those four values are read, not all 32 responses.

**Each tick.** The gate checks two slots and the arena's three fields in O(1). After a hit,
the warning also tracks that capsule until separation (below). An arena that becomes
non-idle behind the block queues an open. A record whose objects are gone is dropped at
the next open or close.

**Limits:**

*   Only the player and the partner are checked for overlap. Listing a trigger's overlaps
    allocates in the game, so another pawn in the trigger (an enemy or a co-op player) isn't
    checked.
*   A busy or online session doesn't close the gate; the close stays due until the session is
    quiet.
*   An unknown answer closes silently. The centered notice now requires a denied attempt
    with a known missing Seal (below). The earlier W1 build warned once per field on close.

**Tests on fakes:**

*   The gate closes once, silently even on reconnect, and
    opens at the next tick after the Seal is delivered.
*   A loaded level without the arena is tried once, not retried.
*   No config, the rig and a room with the gate off end open.
*   Unknown and a first bind close.
*   In a busy session, then with an occupied trigger, the gate doesn't close; it closes once
    cleared.
*   The unload opens it.

Each of these went red under a mutation (`local/121/red-gate-*.log`):

*   the earlier 30-tick throttle before every attempt;
*   no release before unload;
*   no due after a recorded Seal;
*   closing without a quiet field;
*   closing whatever the entry (`red-gate-open`: no config, the rig, the setting off, the Seal's
    arrival);
*   unknown treated as open (`red-gate-unknown`: the rig's character, no connection, the first
    bind);
*   the old once-per-field notice on every close (`red-gate-notice`, the reconnect);
*   a kAbsent retried (`red-gate-absent`).

The line numbers in the logs taken before the reconnect step was added are off by its length.

The level lookup's checks are in `tests/ue/ue_test.cc` (`local/121/red-level-actors.log`).

**Not tested portably:** the cv collision checks themselves (the cooked, Custom and foreign-state
guards, and the read-backs), the host-state record's checks, and the arena cache. Faking the
streaming level, the level's actors and six collision functions was out of proportion; the live
proof covers them.

**In the game (W1, 2026-12-29).** Steam 1.53.93354, commit 0a3ddfb, `code-vein-ap.dll` SHA-256
4d0a25ad… (dev build). It ran on a disposable clone of test character T in slot 1, in the isolated
v2 room (seed 30997681394277782889, slot Vein). The server's Connected gave slot data version 2
with `oliver_seal` true and `partner` none, missing 611000 to 611003 and nothing checked; its log
had no earlier connection. Times are the mod log's (Babylon's clock). There was no Frida and no
assist. Evidence: `local/121/live/run/`.

1.  At the Underground Entrance Mistle, after one `teleport`, at 08:31:19.745. The lookup walked
    the PersistentLevel (278 actors) in 145.8 µs and closed the gate: `profile
    GEZ_BossWall_OverlapPawn, type 0, enabled 1, Pawn 1 -> profile Custom, type 0, enabled 1,
    Pawn 2`. The notice showed in a screenshot burst at 08:31:20.8, and was gone by 08:31:47.
2.  `perf`, before the suite: first tick 71.0 ms, worst tick 78.1 ms. The queue's longest step
    was 8.5 ms, for Archipelago events, which went over its budget 3 times; there were 35 walks.
3.  `task game-test`: 15 of 16 suites passed, bosses included. Only performance failed, with a
    first tick of 54.0 ms over its 50 ms budget (#89, not retried). Its reload:
    1.  The gate opened before the unload, at 08:32:25.231: `Custom, type 0, enabled 1, Pawn 2
        -> GEZ_BossWall_OverlapPawn, type 0, enabled 1, Pawn 1`.
    2.  Generation 1 walked 278 actors in 143.8 µs and closed again at 08:32:25.660, with the
        same read-back. This was before its "connected" line, at 08:32:25.676, on the unknown
        answer.
    3.  After that, `perf` gave a worst frame of 16.7 ms, a worst tick of 383.6 µs and a
        longest queue step of 102.9 µs, with 13 walks.

    No burst ran during the suite, so the notice after the reload wasn't observed.
4.  One `goto oliver-outside` put T at (-17973.0, -10341.0, 40800.2), outside the west wall.
    A 200 ms `w` gave x -18103.6, so `s` is +X. Two 600 ms taps reached -17782.5, then -17454.7.
    A 2 s push stopped at x -17040.1, with y unchanged: the same point as #119's B2 stop. There
    was no activation, intro, journal or gate line, and no notice; HP was 845/845.
5.  The Seal was sent once (`fixture.py send`). The server shows the Script slot's one
    `LocationChecks [611000]` and one ItemSend of 610004 to Vein, with no StatusUpdate and no
    611003. The mod logged `received 1 items while away` at 08:35:31.271, although it was
    connected. It logged `opened … Custom, type 0, enabled 1, Pawn 2 -> GEZ_BossWall_OverlapPawn,
    type 0, enabled 1, Pawn 1` at 08:35:31.286, 15 ms later. The burst started for the receipt
    produced no frames, so its notice on screen wasn't captured.
6.  One 600 ms `s` from the stop started the intro and the fight, as in B2. The journal logged
    `DecideBuddy` 0 -> 1.
7.  T died with no input at 08:37:06.682 and woke at the Mistle (-15840.7, -4968.5, 38371.8),
    with a "Stranger" partner shown. There was no close line, no notice and no gate error.
8.  The game was left by the in-game exit: the field menu's Quit Game, Yes, the title (Offline),
    Quit Game. A mouse resting on the menu moved the tab selection; that cost one extra left and
    right in the menu, with no input to the character. The restore and an independent rehash
    matched all 190 entries of the manifest taken before, the deployment included, and Steam
    Cloud was still off for the game.

W1 proves:

*   the lookup, +0xA0 and the package name;
*   the close and open read-backs and the release before an unload, then the close again after
    the reload;
*   the blocked stop;
*   the open on the Seal's receipt, then the entry;
*   a loss that leaves the gate open.

**In the game (W2, 2026-12-29): persistence, the retry and a win.** The same Steam build and
the same DLL as W1 (4d0a25ad…; `src/`, `cmake/` and the build files are the same trees in
0a3ddfb and 677d70b), host generation 0. The save was a copy of W1's used T, its SaveGames
exactly as W1 hashed it after the loss (CommonData 664771AC…, GameData F82C79DF…, written at
08:37:11.399, with W1's `character binding: snapshot slot 1` at 08:37:11.356, and the item list
cache `0 610004 611000 2 1`); a copy script refused any other content. The room was served
fresh with the same seed, since its server keeps no state. Script checked 611000 once, and a
tracker read showed Vein's receipt 0 as W1's (610004 from 611000, player 2, flags 1) with nothing
checked, all before the game could reach the server. Times are the mod log's. Evidence:
`local/121r/run/` (ignored).

1.  A cold start, Offline, Continue with the forward down: `SaveLoaded` at 09:47:32.878,
    `character binding: restored slot 1 (128 bytes)`, then `connecting`. There was no gate line,
    no notice in a burst over the load, and no error. T stood at the Mistle (-15840.7, -4968.5,
    38371.8), where W1's loss had woken it, with HP 845/845 and Haze 0.
2.  With the forward up, `connected as slot 1` at 09:48:54.035. The server's Connected had
    nothing checked and its `ReceivedItems` index 0 was W1's item. There was no rollback, no
    `received` line, no binding flag write and no gate line; Vein sent no check or status.
3.  One `goto oliver-outside`, as W1. #115's unchanged assist (`d06bfa72…`) read
    `BP_BossArea_St02` at phase 0, inactive and undefeated, and T at 844.21 of 844.21.
4.  The retry. A 200 ms `w` gave x -18116.8, so `s` was +X. Three 600 ms taps reached -17816.0,
    -17487.5 and -17152.3; a 350 ms tap reached -16946.7, past B2's stop at -17040.1 with no
    block, and the arena activated. There was no input after that.
5.  The assist prepared phase 1 (`BP_DevilOliver_C`) and was done about 5 s later. The journal
    logged `BossRewards` at 09:50:31.162 with `award_withheld=1`. The mod logged `sending check
    611003` (.166), `goal reached` (.168) and `confirmed check 611003` (.178). The first
    screenshot after the tap (`local/121r/run/shots/w2/2-win-outbound-notice.png`) already showed
    "Greater Lost Dispersed" and the outbound notice "Juggernaut Sledgehammer for Script". The
    server had one `LocationChecks [611003]`, one ItemSend of 610002 to Script, one
    `StatusUpdate` 30 and one goal notice. The intro wasn't seen: no burst ran during the fight.
6.  No native save followed: the save files kept the copy's hashes up to the close, and the
    slot's check log holds `check 611003`, `goal` and `confirmed 611003`. After the cutscene the
    field had no HUD next to the red vestige, and one Esc opened no menu, as in #115 and #116.
    With no save icon and no save line, one `CloseMainWindow` closed the game within 60 s, with
    no crash report. The restore and an independent rehash matched all 190 entries.

W2 proves, on the west approach and with the Seal received: the Seal's receipt kept by the
native save after a loss, the gate open after a cold Continue offline and after the reconnect,
with no second receipt, and a retry that starts the fight and can be won. The game's own
`St02_NewPosition23_FirstTime` was set after the goto.

**Still unknown, live:**

*   the gate closed after a cold Continue into the field while the Seal is missing, and after a
    loss while it is missing (the retry it must refuse);
*   the arena's other approaches closed while the Seal is missing (#119's walls);
*   an unassisted win, and the Core and travel after a win;
*   the notice across a reload while pressing against the gate;
*   whether a level reload restores the cooked profile.

### Warning on denied entry (#121)

The original rule warned on close. W1 showed the warning at the Mistle, then none at the
blocked push. B2 and W1 agree on the west stop at x -17040.1. Neither traced a player hit on
the brush. B2 watched arena overlaps and wall pass-through. A successful overlap starts the
entry and cannot identify a refusal. W2 tested an open gate. None of these runs proves a
denial signal, including on another approach.

**Passive test E, verified on the west approach.** Steam 1.53.93354, 2026-12-29,
dev `14b97f6` generation 0, disposable tutorial save T, Offline slot 1, seed
`30997681394277782889`, Oliver Seal on, no partner or extra pickups. C stopped when
two capture workers exited without frames or diagnostics. D stopped before staging
when a marker worker could not load the security module to read execution policy.
Neither measured contact. E passed a marker without that query and a stationary
capture. Continue, teleport to field 1 point 0, wait for the named close, then
`goto oliver-outside`. Facing west, W 200 ms, S twice for 600 ms each and S 200 ms
stopped short at x -17303.0. All positions below had y -10341.

Observe `/Script/Engine.Actor:ReceiveHit` at Actor dispatch and sample movement at
the base engine tick. One passive attachment, 3600 ticks, maximum gap 18 ms, 60 s
cutoff (end reported at 60002 ms). The probe checked the possessed pawn, its root
`CollisionCylinder` and the held `BossArea_ActivateVolume_2.BrushComponent0` each tick.
It counted 294 hits on the player with that pair, 294 reciprocal hits on the volume
and 169 other hits on those receivers. It retained 27 records including motion,
sampling each hit stream at most once per 400 ms. These counts exclude other actors.

*   S for 2 s stopped at x -17040.1. At frame 346 the player moved its capsule
    against the exact volume and brush. `bSelfMoved` was true, `Hit.bBlockingHit` set,
    `bStartPenetrating` clear, impact x -16985, normal (-1, 0, 0). The sweep ran
    from x -17042.125 to -17039.979. Input x was +1 and acceleration x +2048.
    Frames 370, 394 and 419 repeated the hit with sweep time zero under pressure.
    Frame 426 had zero input and velocity at the stop.
*   W for 600 ms moved away. Frame 925 showed input x -1 at x -17194.44.
    The settled position was -17375.2. S for 2 s returned to the same stop.
    Frames 1473, 1497 and 1521 matched the first push's components, flags, normal
    and intent. Frame 1542 showed release. Across the seven samples the capsule's
    x spread was under 0.3 units. Four retained unrelated hits had different
    components and upward normals. The 149-frame capture, unchanged journal and
    save hashes, 845 HP and idle arena agreed with the holds and releases.
*   After clean detach, stationary at the stop, Script checked 611000 once.
    Vein received 610004 at index 0. Receipt at 17:40:09.006, named restore
    `Custom` Pawn 2 to `GEZ_BossWall_OverlapPawn` Pawn 1 at 17:40:09.022, no entry,
    status or Vein checks. Both independent comparisons after normal exit matched
    all 190 baseline entries. No reload, fight or warning change in E.

**Event source.** All 18 retained hits returned to Steam 1.53.93354 RVA
`0x10126C7F`. The wrapper at RVA `0x10126B00` calls vtable slot `0x3F` at +0x179
with the reflected 0xC8-byte parameter block (`MyComp`, `Other`, `OtherComp`,
`bSelfMoved` at 0, 8, 16, 24 and 136-byte `Hit` at 64). The first 39 bytes matched
once in the executable. This identifies a candidate for a narrow observer. The
probe measured dispatch, not the cost or correctness of a production wrapper hook.
Before attachment the first tick was 73.2 ms and the queue reported three steps
over budget, longest 8.0 ms (Archipelago events). The later interval included the
probe. A separate 338 quiet ticks after detach averaged 24.6 µs of tick work.

**Wrapper and arguments, checked offline.** Find `receive_hit` in
`src/build/internal/build/signatures.inc`. On this Steam executable the file offset
is 0xFB83700 and the image base is 0x140000000, giving VA 0x150126B00 after mapping
the executable section. The caller at RVA 0xDF6B455 goes through the jump at
0x22D2760. The wrapper saves RCX, RDX, R8 and R9 as actor, own component, other actor
and other component. At entry RSP+0x28 is the self-moved byte, +0x30, +0x38 and
+0x40 point at the three vectors (location, normal and impulse), +0x48 points at
the hit. Each vector supplies 12 bytes. The wrapper copies the hit fields into
the parameter block above. Steam's SDK names the normals `Vector_NetQuantizeNormal`
and the trace ends `Vector_NetQuantize`. Each is 12 bytes. Declaring them as plain
`Vector` failed resolution against those names on the fake engine.
The hook forwards all nine arguments once, unchanged.
E verified the resulting event. F below exercised the installed wrapper.

**Implementation.** Only a configured client looks up the wrapper.
The optional hook goes on through the host at first tick, with its own declarations
and timing. A lookup, layout or hook failure leaves the gate and rewards independent.
There is no event dispatcher hook. The observer records on the game thread while
watching the closed brush. It checks the moving player-controlled character's
unattached root capsule and movement component, the other actor and brush, and
the reflected hit flags, sweep time and vectors. Only a blocking sweep without
initial penetration against a wall qualifies. The two unit normals must agree
(dot at least 0.8). Sweep, last movement input and acceleration each need an
inward projection above 10% of their length. That provisional margin rejects
floating-point noise along the face. E saw a lateral input component around
7e-7. No game calls, locks or per-hit jobs in the observer.

The first denial latches the capsule center and outward impact normal. While held
and idle the existing gate tick checks the same pawn and capsule. More than eight
units of outward displacement from that plane rearms the warning. This provisional
margin exceeds E's sampled spread and is well inside its measured retreat.
A pause, release, re-press, tangential movement or reconnect cannot rearm by itself.
The host retains the latch across reload, rechecked against the brush, trigger,
pawn and capsule. Pending UI stays in the current DLL. The gate job checks the
current player, held collision, idle arena, slot, Offline field, safe point and
missing Seal before showing the centered notice. A due policy change cancels the
warning and takes precedence, including the named restore on receipt.

**Tests and limits.** The old close notice failed the silent-close and reconnect
expectations. The contact tests use E's geometry, pressure, jitter, release,
tangential movement, retreat and a copied latch. The fake host checked hook
refusal and argument forwarding. In a separate offline replay through the registered
detour with fake objects, E's seven player hits produced two pending denials at
frames 346 and 1473. A disarm and reclose after the first hit preserved the latch.
Wrong capsule, volume, brush and self-moved controls produced none.
Loopback tests cover deferred close, missing and
unknown policy, unsafe or stale work and a Seal delivered before the warning job
runs. Disabling registration, allowing unknown policy or letting a pending notice
block delivery failed the corresponding tests.

The performance suite calls the installed observer directly 1,000 times with an
unrelated component. Those calls never dispatch to the game. Development builds
time hits matching the watched brush separately as `arena brush hits`. That sample
includes sustained pressure and can include other movers. A failed player or brush
lookup consumes the pending warning and reports the error through the gate job.

### West approach warning on Steam (#121 F)

Verified on the west approach only, Steam 1.53.93354, 2026-12-29, development build
`a9f86f5` (DLL SHA-256 `e9207b0d2ebd5ca0c0eaeadf4f38a7317981d47ea28baefa789e0649425eee24`).
F used fresh copies of E's T and room, no probe or assist. Both title visits were Offline.
Vein had no checks. Slot 1 merged none. Both loads resolved the wrapper at VA 0x150126B00
and 29 declaration groups without errors, with 17 hooks installed.

1.  Continue into the tutorial, then `teleport 1 0` once. After 22 s the player was at the
    Mistle. The gate closed on `BossArea_ActivateVolume_2.BrushComponent0` at 18:30:16.021
    host time. The single `task game-test` there restored the named profile at 18:31:17.224
    on unload. Generation 1 closed the gate at 18:31:17.755 and reconnected at 18:31:17.770.
    No Seal warning in the arrival or suite captures (131 and 58 frames).
2.  One `goto oliver-outside` reached (-17973, -10341, 40800.2), yaw -180. No warning
    standing there. E's approach inputs stopped short at x -17317.5 this time. The brush
    timer was empty. Hold S for 2 s, release and wait. The player stopped at x -17040.1.
    The centered notice read “Oliver's arena is closed until you receive Seal: Oliver
    Collins.” It cleared while stationary. Hold W for 600 ms and settle at x -17367.8,
    327.7 units away. No notice during withdrawal. Hold S for 2 s again. Same stop,
    same warning once more. No y drift, HP change from 845, journal change or save write
    across the pushes.
3.  The contact capture kept the same foreground PID for 186 consecutive frames over
    60.051 s (maximum gap 374 ms). Compare frames 029 before contact, 036 during the
    first push, 103 after retreat and 159 just after the second release. We saw one
    episode per push and no repeat under pressure. Sampling cannot count native calls
    or rule out a shorter flash between frames.
4.  Still at the stop after the second warning cleared, Script checked 611000 once.
    Vein received 610004 at index 0. Receipt logged at 18:35:03.360, named restore at
    18:35:03.376 (16 ms), `Custom` 0/1/2 to `GEZ_BossWall_OverlapPawn` 0/1/1
    (type, enabled, Pawn response). Only AP binding writes on receipt, no native gain,
    new warning in 50 frames, entry, fight, Vein check or goal. The normal Quit menu
    later showed the voiced phrase notice as in E. After exit the ledger still held
    one receipt and no Vein checks. Cloud stayed off. Both channels independently
    matched all 190 original entries after restoration, with zero backup differences.

**Performance limits.** The suite run failed only `performance` (#89), 15/16 passed,
no repeat. Both first ticks exceeded 50 ms. Startup took 65.5 ms (types 22.0, members
5.0, hooks 37.7 ms), reload 59.8 ms (26.8, 3.3, 29.2 ms). These are aggregate phases.
They do not isolate the cost of installing this hook. The suite returns early on that
failure, so we checked its recorded timings separately. All observers with at least
1,000 calls averaged at most 436 ns against 1 µs. The award guard averaged 21 ns.
One field input call took 2.6 µs, too few calls to judge that mean.

| Interval | ReceiveHit calls, mean, peak | Watched brush calls, mean, peak |
|---|---|---|
| Arrival before reload | 8, 175 ns, 600 ns | 0 |
| Suite at the Mistle | 1,000 idle, 18 ns, 100 ns | 0 |
| First push | 476, 108 ns, 1.2 µs | 152, 28 ns, 800 ns |
| Withdrawal | 0 | 0 |
| Second push | 436, 122 ns, 1.8 µs | 138, 35 ns, 1.1 µs |

The push samples include unrelated wrapper calls and repeated contacts. Neither push
reached 1,000 calls. No observed wrapper or brush sample exceeded 10 µs. The longest
Oliver gate steps during the pushes were 433.8 and 454.2 µs. The queue's 2 ms budget
limits starting another step. The longest job steps were 8.0 ms before travel (events)
and 4.2 ms in the suite (character save hooks), below the 10 ms ceiling. Whole queue
ticks peaked at 215.1 ms during the suite, 327 µs in the next quiet interval and
40.5 ms in the interval including `goto`. The suite and travel intervals include development commands.

Private evidence under `local/121f/live/run/` includes `handback.txt`, `shots/`,
`hold-*.log`, `game-test.log`, `perf-*`, host and server logs and restoration manifests.

**Still open.** Check a cold field load and retry after loss with the Seal missing,
other approaches, slides, corners, a nearby wall, knockback, partners, release and
re-press without retreat, reload or receipt during pressure and successful passage
on this build. F tested stationary receipt and a Mistle reload only.

## Seal room on Steam

On 2027-01-01, Steam 1.53.93354 Offline, development `3e2a393`, a
disposable unbound save accepted Vein in data version 3 room 124103.
Both check lists started empty. From `oliver-outside` the approach stopped
at x −17040. The centered warning named Seal: Oliver Collins. Script checked
611033. Vein received 610004 at index 0. The gate restored
`GEZ_BossWall_OverlapPawn` and the next approach activated Oliver.

The isolated combat assist kept the player at full health and reduced enemy
health for a short attack fixture. The reward call for `Boss_St02` logged
`award_withheld=1`. No Sledgehammer entered inventory. The server confirmed
611003 once, returned 610005 at index 1 (three carried and two stored) and
reported Goal for Vein (30), with Script at 5. The completion notice appeared
during the transition. The trial ended at the vestige with no pause menu
on Escape. Combat difficulty, the memory and onward travel remain untested.

## Open

*   After a withheld win (above), are the Berserker Core, travel and a cold Continue unchanged,
    and does the Sledgehammer stay absent after the reload (#114)? The reward call, Haze,
    `Boss_St02` and the `e01803` finish are verified in an assisted fight. The Core memory
    stalled on foot, and the run stopped there.
*   Does an unsuppressed victory give a second Sledgehammer to a player who already owns one
    (#114)? The census row has `GainOnlyOnce = false`, which suggests it does.

*   The mod's own replacement (#115, above) gave no Sledgehammer, no `WAF_Hammer_A_Col2`, a native
    `Boss_St02` and one 611003 check in one assisted win. Still open: Haze and the replacement's
    own notice in that win; whether the Core, travel, a cold Continue and a revisit stay
    unchanged; the armed hook's cost without Frida; what an unsuppressed win gives a player who
    already owns a Sledgehammer; whether `bGetAchievementAtPhase1End` is false on Oliver's arena.

*   What inside `0x69EF40` sets `bIsActiveBossArea`, what sets the pending byte at the intro's
    end, and does a retry after an on-foot death go through the same `AreaActivate` overlap
    (#119)?
*   Does the `AreaActivate` Pawn block hold for a retry after a death, for other approaches and
    for Lost and NPCs, and does it behave the same behind the mod's real Seal gate (#119)? A
    simulated closed gate in one first approach kept the player out and restored cleanly
    (window B2).
*   Does #121's gate (above) keep a retry after a loss out of the fight while the Seal is
    missing, close after a cold Continue without it, and hold on the arena's other approaches? W1
    proved the first entry, the opening on the Seal's arrival and +0xA0; W2 showed the open gate
    surviving a loss and a cold Continue with the Seal, and the retry won.

*   Does Oliver's goal survive a loss before the win, a win in a busy session or outside the
    field, and a reload while it is pending, in the game? One quiet offline win reached the server
    once after a cold Continue (#116).
*   Which ending signal can identify Gaol's symbol-less final defeat after a load (#9)?
*   How does the last-phase predicate behave through a full two-phase battle? The two live
    samples ended in Phase 1. The unit test exercises Phase 1 followed by Phase 2 (#9).
*   Does the Swirling Flood miniboss's flag reset at a Mistle? The live process exited during
    the follow-up probe. The earlier flag-write experiment verified the reset for the
    Den of the Dead's main boss ([progress-flags.md](progress-flags.md)).
*   When do the configured co-op rewards become actual inventory gains? The live test used
    Offline throughout.
