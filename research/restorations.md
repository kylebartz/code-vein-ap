# Vestige restorations

Issue #71. Steam 1.53.93354, Offline at Home Base, using a disposable save. The census
([locations.md](locations.md)) reads the 53 rows of `DT_VestigeToMemoryResidue` from the paks.

## The restoration path

`WDT_RestorationList_C:RestoreItem` is a Blueprint instance function. Live reflection shows
its `L_Vestige` input and locals for `ConsumeResource`, `GainItem`, `GetMemoryResidueName`,
`GetMemoryResidueAdditionSymbols` and `GetScenarioAfterMemoryResidue`. The widget is loaded
after the first tick. The two native `AcquireBloodCodePiece` functions (on
`BCRestorationUIComponent` and `CharacterHelper`) were traced during the Prometheus II repair
and neither was called.

The native lookup is `/Script/Extensions.BCRestorationUIComponent:GetMemoryResidueName`, a
member taking `UItemArticleBase* Vestige` and returning `FName`. Its exec thunk is a jump
stub (RVA `0xA3DA20`) to the thunk body at `0x7B4ABF0`; the signature in
`src/build/internal/build/signatures.inc` finds the call at body + `0x70`, through a stub to
`0x7290010`. The thunk passes the component in `rcx`, the FName result slot in `rdx`, and
the vestige in `r8`. It copies eight bytes from the pointer returned in `rax` to the
reflected return value. The observer copies that result after the native call. Reflection
resolves the exec thunk stub. The static scan uses the thunk body RVA.

A confirmed repair of Prometheus Vestige II logged one
`ItemGained tick=16503 article=DA_Item_BloodCrystal_CrystalNormal_243 count=1`, and two
native name lookups of that same article returning `Memory_e02430.Museum.PlayerStart`. The
same tick, the flag journal logged `IAF_BloodCrystal_CrystalNormal_243` going from 0 to 1
through `SetGameProgress`. The playable memory opened after the grant.

The observer joins a one-item gain with a restoration UI lookup of that article on the
same game tick. Repeated lookups for the reward contribute to one `VestigeRestored`. A
lookup alone and a grant alone produce no restoration event. The queued event carries the
reward's object name and path, its article flag, the raw memory name, the row and symbol
when the name contains them, and the flag journal's changes on the gain tick. The UI
supplies the reward and memory identities. A progress pass can publish changes at the
start of that tick, before Io's original game work, so the observer keeps those changes
until the next tick can match the repair.

## Live verification

After hot reload on Steam, Io's Darkseeker Vestige I repair produced one reward, two native
name lookups and one restoration event. The row's `FlowDiagram` is null. Its lookup
returned `Memory_e03600.Museum.PlayerStart` and the memory still opened.

```text
journal ItemGained tick=24861 article=DA_Item_BloodCrystal_CrystalNormal_350 count=1 owner=BP_Player_C_3
journal FlagSet tick=24861 name=IAF_BloodCrystal_CrystalNormal_350 map=BoolMap old=0 new=1 setter=SetGameProgress
```

The single `VestigeRestored` line at tick 24861 carried that reward's full object path,
`memory_row=Memory_e03600 symbol=e03600`, and `flags=IAF_BloodCrystal_CrystalNormal_350`.
The direct development grant of Hunter Vestige I, which also has a census row, wrote its
article flag and produced zero restoration events. Browsing the list before repair
produced zero. The fake-engine test also checks a lookup without a gain, a gain without a
same-tick lookup, two lookups with one gain, and a flag published before the gain on the
same tick.

On the final build, Esc dismissed the Prometheus Vestige II confirmation, returned to the
repair list and produced zero gains and restoration events for that vestige. Confirming the
repair opened the memory and produced one `VestigeRestored` at tick 9719 for one reward and
two native lookups. Its row, symbol and article flag joined the census again. The two
lookups averaged 250 ns and mean tick work was 9.1 µs before and through the repair and
memory load.

With the lookup hook deliberately disabled, `task game-test` failed the restorations suite
because it could not reach the hook. It also failed the idle hook measurement. After hot
reload restored the hook, all 15 suites passed with Frida detached. The first tick took
44.9 ms (44.7 ms on the earlier baseline cold load), and the observer averaged 21 ns over
1,001 idle calls. In the earlier Darkseeker I run, its two calls averaged 100 ns. Mean tick
work before that repair was 10.1 µs and 10.4 µs through the repair and memory load.

## Candidate keys against the census

Joined the vestige references against `articles.tsv` by asset path and checked all 53 rows
for collisions and empty candidates.

| Candidate | Census result | Live interpretation |
|---|---|---|
| Row name | 53 distinct, all `Memory_` + the row's symbol | A playable lookup name can contain it as its first component. |
| `Symbol` | 53 distinct | Only six occur among `DT_ProgressSymbol` local flags. A table symbol does not imply a flag write on repair. |
| Reward article path and object name | 53 distinct each | Prometheus II joined to `Memory_e02430`, Darkseeker I to `Memory_e03600`. |
| `ArticleFlagSymbol` | 53 distinct, all enabled on their articles | The flag describes acquisition of the reward article. |
| `FlowDiagram` | 32 distinct references, 21 absent | Darkseeker I has no reference here and still opens a memory. |

The article package in a live path starts with `/Game/` and has the Unreal object suffix.
The census uses `CodeVein/Content/` and the package path as its article key.

## Open

*   #9 selects the location key and checks it through more of the game, including restorations
    at Successor attendants. One-to-one census joins do not establish which rows Io offers in
    each story state.
*   M4 still needs an observation point before the grant for replacing its reward.
