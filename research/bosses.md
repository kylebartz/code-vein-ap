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

## Oliver: the entry path (#119)

**Status: static only**, apart from the live readings under "Where" below: the west wall's position
and a standing point outside it (#134), and one later first on-foot approach (#114). This comes from
`llvm-objdump` of the Steam 1.53.93354 exe, the Dumper-7 declarations and the cooked Blueprints'
Kismet (the story audit's readers). No entry into the arena has been seen live, and no refusal has
been tried. The addresses are RVAs on that build. How to find each one is given with it.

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
    been traced on this path, so whether approach activates the arena is open.
    `BP_BossArea` binds its own `ActivateAreaBeginOverlap`, which grows `AreaActivate` from
    `PreBattleScale` (0.7 for Oliver) to 1.0 once the host enters, then unbinds itself.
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
assuming the block wall holds a player outside until then. #114's first approach (under "Where")
doesn't support that assumption: on foot, the player went past the west wall's position without
being stopped. What starts a first entry is not known yet. Three more things limit any gate at the
wall:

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

First encounter and retry are separate cases. The only on-foot approach so far (#114, under "Where")
was a first encounter: `Boss_St02` and the boss checkpoint unset. For a retry, in the [lost fight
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
*   **Live, a later first approach** (#114: Steam 1.53.93354, 2026-12-28, the mod at 1ea5112,
    Offline, a disposable copy of the #9 all-items save with `Boss_St02` and the boss checkpoint
    unset). One `goto oliver-outside` put the player at (-17973.0, -10341.0, 40800.2), and 10 s
    later the arena read inactive, undefeated, phase 0. Walking east on foot then reached (-17140,
    -10459, 40870), 333 east of the west wall's centre, with no mist seen and no boss UI. That no
    boss event was recorded is inconclusive: #114's ProcessEvent trace logged no event of any kind
    after attaching, its filter doesn't name Blueprint-only functions such as
    `ActivateAreaBeginOverlap`, and it logged 482 tick errors (access violations) with no
    timestamps, so when they happened during the window isn't known. The arena's state wasn't read
    at the end point.
*   **Static only.** #134's dump of the cooked level, in level coordinates: the east wall
    `BossWall_Block02` at (-14340, -9684, 850), the north wall `BossWall_Block03` at (-15593, -8392,
    840), and `AreaActivate` at (-15900, -10050, 800) with a box of half-extents 1550 × 1650 × 600.
    Assuming the box keeps that centre when scaled, the west wall's centre is about 23 units outside
    the box at full scale and about 488 at 0.7. If the west slab's half-extents (50 × 500 × 500, yaw
    0) include its actor's scale, #114's walk crossed the slab's volume. On the same fixed-centre
    assumption at 0.7, its end point is 155 west of the box's west edge (-16985) and inside it in y
    and z. Whether a player overlaps the box depends on the actors' extents (the capsule's) and
    where the contact is, so these numbers don't predict the overlap test or say what starts the
    fight.
*   **Not seen.** Whether approaching activates the arena, what starts a first entry, and any entry
    or retry on foot. #134's own walk from Mistle 2 was stopped by a Lost in the corridor north of
    it, so the corridor-to-ramp route is unwalked.

## Open

*   After a withheld win (above), are the Berserker Core, travel and a cold Continue unchanged,
    and does the Sledgehammer stay absent after the reload (#114)? The reward call, Haze,
    `Boss_St02` and the `e01803` finish are verified in an assisted fight. The Core memory
    stalled on foot, and the run stopped there.
*   Does an unsuppressed victory give a second Sledgehammer to a player who already owns one
    (#114)? The census row has `GainOnlyOnce = false`, which suggests it does.

*   What starts a first entry on foot, in what order do overlap, activation, any wall hit or
    pass-through and the start come, and does a retry after an on-foot death follow the same
    path (#119)?
*   Is there a point where refusal keeps the player outside with no defeat, story or arena
    change and the next entry works normally? The wall hit is no longer shown to be one: it
    needs both wall paths closed and a wall that blocks (#119).

*   Which ending signal can identify Gaol's symbol-less final defeat after a load (#9)?
*   How does the last-phase predicate behave through a full two-phase battle? The two live
    samples ended in Phase 1. The unit test exercises Phase 1 followed by Phase 2 (#9).
*   Does the Swirling Flood miniboss's flag reset at a Mistle? The live process exited during
    the follow-up probe. The earlier flag-write experiment verified the reset for the
    Den of the Dead's main boss ([progress-flags.md](progress-flags.md)).
*   When do the configured co-op rewards become actual inventory gains? The live test used
    Offline throughout.
