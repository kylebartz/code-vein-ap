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
    ([engine.md](engine.md#hooking-a-member-function)). The common implementation at RVA
    `0x6A0B170` compares `CurrentPhase` with the last phase before calling the main reward
    helper at RVA `0x6AB1A0` (a jump stub).
*   `/Script/Extensions.BossAreaBase:IsLastPhase` returns the comparison directly. Its
    implementation at RVA `0x6979770` reads `CurrentPhase` (enum at `+0x388`) and compares it
    with the result of the same helper the multicast uses. The names in `EBossAreaPhase` are
    `PrePhase1` (0), `Phase1` (1), `PrePhase2` (2) and `Phase2` (3).
*   `BossAreaRewards` and `BossAreaRewardsToGuest` use the reflected struct `BossAreaReward`
    (`0x40` bytes); `CooperativePlayRewardToHost` and `CooperativePlayRewardToGuest` use
    `BossAreaCooperativePlayReward` (`0x10` bytes). The configured lists include entries the
    original call can skip, such as a one-time reward that has already been given.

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

## Open

*   Which ending signal can identify Gaol's symbol-less final defeat after a load (#9)?
*   How does the last-phase predicate behave through a full two-phase battle? The two live
    samples ended in Phase 1. The unit test exercises Phase 1 followed by Phase 2 (#9).
*   Does the Swirling Flood miniboss's flag reset at a Mistle? The live process exited during
    the follow-up probe. The earlier flag-write experiment verified the reset for the
    Den of the Dead's main boss ([progress-flags.md](progress-flags.md)).
*   When do the configured co-op rewards become actual inventory gains? The live test used
    Offline throughout.
