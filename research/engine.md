# Engine

The engine's entry points (GObjects, the FName pool, `ProcessEvent`), the layouts behind them, and
what Denuvo did to the exe. The signatures are in `src/build/internal/build/signatures.inc`, with
the RVA each resolved to on this build; the mod (`src/build/build.cc`) logs each match and checks it
against the live engine (`CheckEngine`). `task sigscan` checks them against an exe without the game:
each matches once, in `.code`, where expected (Steam 1.53.93354, 2026-12-22).

All of this was checked on **Steam 1.53.93354** (exe SHA-256
`8fa550fe00a8c28c8947a9511128c21924860be0bb4ebf5a09b8a6cf50e0e172`, PE time stamp `5EB8B83C`,
SizeOfImage `161E5000`), 2026-12-22. Addresses are notes for this build only.

## The exe

*   **Sections are renamed.** `.xtls` (RVA `0x1000`, `0x2C34200` bytes) is the original `.text`,
    `.xdata` the read-only data, `.xpdata` the data; `.code` (RVA `0x4958000`, `0x11820C0C` bytes)
    holds the function bodies. The real `.text` is `0x9000` bytes. Status: verified (PE headers).
*   **Bodies are in `.code`, plain on disk.** Most original function addresses in `.xtls` hold a
    5-byte `jmp rel32` to the body. Static analysis of the file works without dumping the process,
    and the running image's `.code` matches it (the mod's scans find the same bytes). Status:
    verified (disassembly, live scan).
*   **Denuvo re-encoded the bodies.** Register moves use the other opcode direction
    (`48 89 CB mov rbx, rcx` where MSVC emits `48 8B D9`; `48 31 E8 xor rax, rbp` for `48 33 C5`),
    so signatures written for an MSVC build of UE 4.18 don't match: the usual UE4 `ProcessEvent`
    pattern ending `48 33 C5 48 89 85 ?? ?? ?? ?? 8B 41 0C` has no match here. **Signatures go on
    the bodies, in this encoding.** A build without Denuvo (e.g. the Microsoft Store one) will need
    its own set; `src/build/` is where they go. Status: verified (disassembly).
*   **`check()` asserts are compiled in** (the shipping build keeps `checkf` calls with file and
    line), which makes many functions easy to tell apart by their line constants. Status: verified.
*   **Build detection**: by the PE header's `TimeDateStamp` and `SizeOfImage` (read from the
    loaded image, no file hashing); the mod logs an unknown build and tries the known signatures.
*   The image loads at `0x140000000` (no ASLR, as the co-op mod found). Status: verified (live).
*   The executable sections (execute flag) are `.xtls`, `.code`, `.text1` and `.link`; `.text` and
    `.xtext` are marked code but not executable. Scanning them for the three signatures takes
    ~170 ms at startup.

## GNames (the FName pool)

**What:** `FName::GetNames()`'s static pointer, a `TStaticIndirectArrayThreadSafeRead<FNameEntry,
2*1024*1024, 16384>*`, created on first use. Only `GetNames` reads it (every other user calls the
function), so the signature is on `GetNames` itself.

**Signature** (start of `GetNames`; the pointer is the `mov rax, [rip+…]` at +4, disp at +7):

```text
48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 85 C0 0F 85 ?? ?? ?? ?? 38 05 ?? ?? ?? ?? 48 89 5C 24 20
74 ?? FF 15 ?? ?? ?? ?? 3B 05 ?? ?? ?? ?? 0F 94 D0 84 C0 75 ?? 4C 8D 0D ?? ?? ?? ?? 41 B8 ?? ??
?? ?? 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 4C 8D 0D ?? ?? ?? ?? 41 B8 ?? ??
?? ?? 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? B9 08 04 00 00 E8
```

The first 31 bytes are a lazy-singleton shape shared by four other functions; the
`mov ecx, 0x408` (the array's size) makes it unique. Body `0x1496B6920` (stub `0x140CBB6B0`),
pointer `0x1442959A8`.

**Layout** (stock 4.18): chunk pointers at +0, 128 of them; `NumElements` at +0x400,
`NumChunks` at +0x404; 16384 entries per chunk. `FNameEntry`: `Index` at +0 (`index << 1 |
bIsWide`), `HashNext` at +8, the text at +0x10 (ANSI, or UTF-16 when wide). An `FName` is
`ComparisonIndex`, `Number` (8 bytes).

**Status:** verified (decompile of `GetNames` and `FName::GetDisplayNameEntry`; live: 357,035
names at the title screen, name 0 `None`, 1 `ByteProperty`, 2 `IntProperty`, … in stock order).

The co-op mod's `FName::ToString` at `0x140CC92D0` (stub → `0x1496D2920`) is that function
(`GetDisplayNameEntry` + `AppendNameToString`, `Number` handled); we don't need it, since the
pool can be read directly.

## GUObjectArray

**What:** the global `FUObjectArray`.

**Signature** (in `UObjectBase::AddObject`: `lea rcx, GUObjectArray; mov rdx, rbx; call
FUObjectArray::AllocateUObjectIndex`; the `lea` at +3, disp at +6):

```text
45 31 C0 48 8D 0D ?? ?? ?? ?? 48 89 DA E8 ?? ?? ?? ?? 31 F6
```

Without the trailing `31 F6` it matches two other call sites (other globals). Match
`0x149F68838`, GUObjectArray `0x14429EC40`. Found from `AllocateUObjectIndex` (body
`0x149F6CCE0`, stub `0x140EB1260`), which references "Unable to add more objects to disregard
for GC pool".

**Layout** (stock 4.18, no chunking): `ObjFirstGCIndex` +0, `ObjLastNonGCIndex` +4,
`MaxObjectsNotConsideredByGC` +8, `OpenForDisregardForGC` +0xC, `ObjObjects`
(`FFixedUObjectArray`) at +0x10: `Objects` +0x10, `MaxElements` +0x18, `NumElements` +0x1C.
`FUObjectItem` is 0x18 bytes, the object first. `UObject`: vtable +0, `ObjectFlags` +8,
`InternalIndex` +0xC, `ClassPrivate` +0x10, `NamePrivate` +0x18, `OuterPrivate` +0x20.

**Status:** verified (decompile of `AllocateUObjectIndex`; live: 333,184 objects of 2,097,152 at
the title screen; first GC index `0xDB2C`; object 0 `/Script/CoreUObject` (a package, no outer),
1 `Object`, 2 `Interface`, 3 `/Script/Extensions`, each with `InternalIndex` equal to its slot;
`ProcessEvent` checks its object's index against `NumElements` at +0x1C).

## ProcessEvent

**What:** `UObject::ProcessEvent(UFunction* Function, void* Parms)`, vtable slot `0x3F` (as in
the Dumper-7 SDK). The slot holds a stub (`0x140E9DFA0`) that jumps to the body; hook the body.

**Signature** (the body's start):

```text
40 55 56 57 41 54 41 55 41 56 41 57 48 81 EC ?? ?? ?? ?? 48 8D 6C 24 ?? 48 89 9D ?? ?? ?? ??
48 8B 05 ?? ?? ?? ?? 48 31 E8 48 89 85 ?? ?? ?? ?? 48 63 59 0C
```

Without the last 11 bytes (`mov [rbp+…], rax; movsxd rbx, [rcx+0xC]`) it matches 8 functions
with the same prologue. Body `0x149F35790`.

**Status:** verified (live: slot `0x3F` of UPackage's and UClass's vtables (`0x1430E4048`,
`0x1430B6960`) holds the stub that jumps to the match; a Frida hook on the body saw 22,765 calls
in 3 s at the title screen, the second argument always a `UFunction` (class `Function`):
`ReceiveTick` 18,039, `SetColorAndOpacity` 1,954, `SetRenderTransform` 930, `Tick` 360, …).

## Game thread: the engine's Tick

**What:** the per-frame hook for work on the game thread (`src/ue/game_thread.cc`): the engine
object's `Tick(float DeltaSeconds, bool bIdleMode)`, **vtable slot `0x4D`**. The engine object is
`/Engine/Transient.AppGameEngine_0`, class `AppGameEngine` (the game's subclass of `GameEngine`);
the mod finds it in GObjects (the first non-default object that is a `GameEngine`) and hooks the
body its slot leads to. No byte signature: the slot is the build's (`src/build/build.cc`).

On Steam 1.53.93354: `Default__GameEngine`'s slot `0x4D` holds stub `0x141DD8120` to
`UGameEngine::Tick` at `0x14EBE3C20` (the address the co-op mod hooks, `prior-art.md`).
`AppGameEngine` overrides the slot (stub `0x1406909A0`, body `0x146922CF0`), and its body calls
`UGameEngine::Tick` 22 bytes in (return address `0x146922D06`); either is called once a frame on
the game thread.

**At the title screen the engine ticks** (corrected by #102; an earlier version of this note said
it didn't before a save loaded). On the stock game the body above ran 60 times a second at the
cold Offline title menu, on the main thread, before any save loaded, and went on through Continue
(["Game thread at the cold title"](#game-thread-at-the-cold-title)). The mod's own log agrees: its
`first engine tick` line comes seconds after the hook and before `SaveLoaded`.

**Status:** verified (live: the vtable slots above with Frida; Frida's count of calls to
`UGameEngine::Tick`, 120 in 2 s, all from `AppGameEngine::Tick`; the mod's hook ran queued work on
every tick, and survived three hot reloads in a row; the cold-title trace below).

## Game thread at the cold title

**What:** the callback for the mod's work at the first title screen, before a save loads (#100's
label, a connection preflight's results for #97 and #99). It is the engine Tick above, which the
mod already hooks (`src/ue/game_thread.cc`). No new hook is needed.

**Trace** (Steam 1.53.93354, 2026-12-26, stock game: loader moved aside, disposable Offline saves,
Steam Cloud off). The game was started by hand, Offline chosen on screen, and
`tools/frida/title_tick.js` attached at the title menu for 150 s (`task frida-bundle
SCRIPT=title_tick`, then `bt frida code-vein local/frida/title_tick.js --for 150 -- -P '{}'`).
About 46 s in, Continue loaded the most recent save. The probe only records: one walk of the
object array before its hooks go in, none after.

| Callback | Calls | Thread | Time inside |
|---|---|---|---|
| Engine Tick (slot `0x4D`, body `0x146922CF0`) at the title | 59.6 and 60.0 a second (5 s windows) | main (UE's game thread) | mean 1.3 to 1.5 ms, max 1.7 ms after the first window |
| `Title_C:ReceiveTick` (`/Game/Maps/Title`'s level script) | one per engine tick (298 against 298 in the first 5 s) | main | |
| `BP_TitleMenuUIComponent_C:ReceiveTick` | one per engine tick | main | |
| Engine Tick during Continue's load | 43.8 and 49.4 a second, one frame of 552 ms | main | |
| Engine Tick in the world | 60.0 a second | main | mean 8.3 ms |

The times inside include the probe's own `ProcessEvent` hook (about 6,600 calls a second at the
title, 55,000 in the world), so they bound the engine's work from above; the first 5 s window's
max of 51 ms came while the probe resolved names.

*   **Late attachment.** Hooked at the open title menu, the engine Tick's first call came 12 ms
    later, on the main thread, which also ran every title `ReceiveTick` and every
    `ProcessEvent` call at the title.
*   **One-shot and recurring.** The tick is recurring: 60 a second for as long as the title is
    open, so it serves a poll for asynchronous results as well as a one-shot mount (the first
    tick at the title, or the first after `CurrentFlowState` becomes `Title`).
*   **The title's owners** (paths as the trace read them): the menus are widgets of the game
    instance (`AppGameEngine_0.App_GameInstance_C_0.WDT_TitleMenu_C_0`, with
    `WDT_TitleTopMenu_C_0` and `WDT_TitleIdleMenu_C_0`); the menu component is
    `MainGame.PersistentLevel.BP_AppHUD_C_0.NODE_AddBP_TitleMenuUIComponent-1_0`; the level script
    is `Title.PersistentLevel.Title_C_0`. At Continue the component's last `ReceiveTick` came 0.5 s
    before the menus' `OnFinish` and `Destruct`, then the component's `ReceiveEndPlay`, and
    `Title_C:ReceiveEndPlay` 0.9 s after. The engine Tick went on throughout. A title feature
    owned by the menu has to go with it there.
*   **Before the title menu.** The trace attached after Offline was chosen; the logo, auto-save
    notice and "Press Any Key" screens weren't hooked. The game log's frame counter (which
    counts engine frames, modulo 1,000) went from 1 at 11 s after the log opened, before the
    auto-save notice showed, on at 60 a second through the title (352 at the title, 891 at the
    Offline choice 25.7 s later). That suggests the engine ticks on those screens too, but it is
    not measured.
*   **With the mod.** The trace ran on the stock game. Two of the mod's own logs from earlier
    Offline runs on this build show the same at a start: the hook in place, its `first engine
    tick` 6.5 s and 6.8 s later, and `SaveLoaded` 6.6 s and 47 s after that (tick 190 and tick
    2,774). Neither log records title input, so they place the first tick before the load, not
    on a particular screen. The mod's first tick (resolving declarations, installing its hooks,
    47 to 48 ms in those logs) therefore runs before the load. Which screen it lands on, and
    whether players see that frame as a hitch, is unproven (#104).
*   **After Continue** `ProcessEvent` also ran on four other threads (about 13,000 to 28,000 calls
    each per 5 s in the world), unlike at the title. The probe didn't record which functions.

The probe also hooked the body of the first vtable slot it found dispatching `Title_C`'s
`ReceiveTick`: slot `0x3F`, `AActor`'s `ProcessEvent` override (`0x14DF74D20`), about 5,500
calls a second from every actor. It is no narrow candidate. Detaching it for 5 s and attaching
it again (as a hot reload unhooks and hooks again) resumed the counts at once.

**Proposal for #100 and #97.** Use the existing engine Tick hook and its queue: a one-shot on
the game thread once the flow state is `Title` and the title menu exists, and the per-tick
callback to poll a preflight's results. The cost is the queue's existing per-tick budget ("The
queue's budget per tick"). It needs no global `ProcessEvent` detour, object walk or change to
when gameplay starts. Reaching the title menu's owner without walking the object array is the
work of #100 ([connection-ui.md](connection-ui.md#title-screen-label)).

**Status:** verified (live trace above, stock game; the mod's logs for the hook at a start).
Not measured: the screens before the title menu, the mod's hook while a hot reload happens at
the title, and a return to the title (which ticks, "The progress flags: setters and loads").

## Load guard

**What:** objects the engine is still building or tearing down, which the mod skips when it
iterates GObjects (`src/ue/include/ue/ue.h`, `ForEachObject`): object flags (`UObject+0x08`)
`RF_NeedInitialization | RF_NeedLoad | RF_NeedPostLoad | RF_NeedPostLoadSubobjects |
RF_BeginDestroyed | RF_FinishDestroyed` (`0x200 | 0x400 | 0x1000 | 0x2000 | 0x8000 | 0x10000`),
or internal flags (`FUObjectItem+0x08`) `Async | AsyncLoading | Unreachable | PendingKill`
(bits 26 to 29). The co-op mod's set: touching such objects from the game thread caused the
engine's "BitArrayIndex" assert while areas loaded (`prior-art.md`).

**Status:** verified (live: a dump of every class on the game thread once every 0.7 s, from game
start through the title, the Continue loading screen and into the world, 79 dumps, no assert or
error in the game log; the guard left out up to 667 objects during the load, and 5 to 34 in the
world, which grow until the garbage collector runs).

## Reflection layouts

What the Frida helper (`tools/frida/ue.js`) and the mod (`src/ue/include/ue/ue.h`) read. Stock 4.18
except `UFunction`:

*   `UField::Next` +0x28; `UStruct`: `SuperStruct` +0x30, `Children` +0x38, `PropertiesSize`
    +0x40, `MinAlignment` +0x44.
*   `UProperty`: `ArrayDim` +0x30, `ElementSize` +0x34, `PropertyFlags` +0x38 (u64; `CPF_Parm`
    0x80, `CPF_OutParm` 0x100, `CPF_ReturnParm` 0x400 in UE 4.18's
    `UObject/ObjectMacros.h`), `Offset_Internal` +0x44. `UBoolProperty`: `FieldSize` +0x70,
    `ByteOffset` +0x71, `ByteMask` +0x72, `FieldMask` +0x73; a bitfield bool's byte is
    `Offset_Internal + ByteOffset` (e.g. `Actor.bNetLoadOnClient` at `0x8C + 1`, bit `0x02`).
*   `UFunction` (**not stock**): `FunctionFlags` +0x88, `NumParms` +0x8C (u8), `ParmsSize` +0x8E
    (u16), `ReturnValueOffset` +0x90 (u16, 0xFFFF without one), the native `Func` +0xB0.
*   `UEnum`: `Names` (`TArray<TPair<FName, int64>>`, 16-byte elements) at +0x40 ("Enums", below).
*   `UClass` (**not stock**): `ClassDefaultObject` +0xF8. The mod's `ue::DefaultObject` reads it
    instead of walking the object array for the object flagged `RF_ClassDefaultObject`.

**Status:** verified (live: hexdumps of three functions against their known parameters, e.g.
`AppSaveManager:Load(WorldContextObject, SlotId)` with 2 parameters, 12 bytes, no return;
`BaseUIComponent:Close(bAborted, bForced) -> bool` with the return at 2; `EAppNetworkMode` read
as `Online` 0, `Offline` 1; the type dump below, against the Dumper-7 SDK. `ClassDefaultObject`:
on Steam 1.53.93354 (2026-12-24) at the Underground Entrance Mistle, a Frida pass over every
class found each one's default object by its flag and looked for it in the class's first 0x300
bytes: all 4,255 classes with a default object held it at +0xF8 and at no other offset, and the
6 without one held null there; the in-game suites passed with the mod reading it).

## Containers

**What:** how `TArray`, `FString`, `TSet` and `TMap` are laid out, and how reflection describes a
container property's contents (`src/ue/include/ue/containers.h`). UE 4.18's, checked in the live
game on `UGameProgressFlagTable` (`/Engine/Transient.GameProgressFlagTable_0`, also
`App_GameInstance_C_0`'s `GameProgressFlagTable` at `0x160`).

*   **`TArray`**: `Data` +0, `Num` +8, `Max` +0xC (16 bytes). An **`FString`** is a
    `TArray<TCHAR>` of UTF-16 characters whose `Num` counts the NUL; an empty one has no buffer.
*   **`TSet`** (and a **`TMap`**, a `TSet` of pairs), 0x50 bytes: a `TSparseArray` of elements,
    `Data` (a `TArray`) +0, `AllocationFlags` (a `TBitArray`: 4 inline words +0x10, the heap
    words +0x20, null while the bits fit inline, `NumBits` +0x28, `MaxBits` +0x2C),
    `FirstFreeIndex` +0x30, `NumFreeIndices` +0x34; then the hash: one inline bucket +0x38, the
    heap buckets +0x40, `HashSize` +0x48. A slot is occupied when its bit is set; a removed one
    holds free-list links instead of an element. The mod reads elements by slot and doesn't use
    the hash.
*   **An element** (`TSetElement`): the value (for a map, the key then the value), then
    `HashNextId` and `HashIndex`. Where each part sits comes from reflection, below.
*   **Reflection** (stock 4.18 after `UProperty`'s 0x70 bytes): `UArrayProperty::Inner` +0x70;
    `UMapProperty::KeyProp` +0x70, `ValueProp` +0x78, then its `FScriptMapLayout` +0x80:
    `KeyOffset` +0x80, `ValueOffset` +0x84, and the `FScriptSetLayout` +0x88 (`ElementOffset`,
    `HashNextIdOffset` +0x8C, `HashIndexOffset` +0x90, `Size` +0x94, then the sparse array's
    `ElementOffset`, `Alignment`, `Size`). A `TMap<FString, bool>` or `<FString, int32>` element
    is 0x20 bytes with the value at 0x10 (`HashNextId` 0x18, `HashIndex` 0x1C); with an `FName`
    key (`DevSymbolMap`) the value is at 8.

**Status:** verified (live, Frida: `BoolMap` (`0x88`) holds 1,950 entries, its bits on the heap
(`MaxBits` 3072), `NumFreeIndices` 0; `ValMap` (`0x38`) 30 entries, the bits inline (`MaxBits`
128, heap pointer null); `TempBoolMap` (`0xD8`) empty, `Data` null; `DevSymbolMap` 144 entries;
every key read as text (`"Reached_St17"`, `"NormalShopCnt"`, `"e00450"`), every value 0 or 1 in
`BoolMap`, `HashNextId` −1, `HashIndex` below `HashSize`; the map properties' bytes from +0x70 as
above, their key and value properties `StrProperty` `BoolMap_Key` (16 bytes) and `BoolProperty`
`BoolMap` (1 byte, offset 16)). No map had a removed slot, so the free-slot case is checked only
by the unit tests (`tests/ue/containers_test.cc`), from the layout above.

## Enums

**What:** how an enum-typed property names its enum, and how a `UEnum` stores its values
(`ue::GameEnum` in `src/ue/include/ue/declare.h`, checked by `ue::Resolve`).

*   **`UEnumProperty`** (a native `enum class`): `UnderlyingProp` +0x70 (a property of its own,
    `ByteProperty` 1 byte for almost all), `Enum` +0x78. Stock 4.18.
*   **`UByteProperty`** with an enum (`TEnumAsByte`, and a Blueprint's user-defined enums): `Enum`
    +0x70, null for a plain byte.
*   **`UEnum`**: `CppType` (an `FString`) +0x30, `Names` (`TArray<TPair<FName, int64>>`, 16-byte
    elements) +0x40, `CppForm` (u8) +0x50. A native enum class (`CppForm` 2) stores each name with
    its enum's, `ECharacterDownType::Prone`; a user-defined enum (`UserDefinedEnum`, form 1)
    stores `EN_AITargeting::NewEnumerator1`; a regular one (form 0) the bare name. Each ends with
    a `_MAX` value, and some have another `MAX` of their own (`EArmamentDegenerationBuildType`).

Measured on Steam 1.53.93354 (2026-12-24) in the test save at the Underground Entrance Mistle, with
the mod's `dump` and a Frida pass over every property: 3,153 `EnumProperty`s, 3,146 of them over
a 1-byte `ByteProperty`, 6 over an `IntProperty`, one with neither (`UnderlyingProp` and `Enum`
null); 1,265 of 4,907 `ByteProperty`s have an enum. 927 enums are `Enum` and 21 `UserDefinedEnum`.
The first uses, all `EnumProperty` over a 1-byte `ByteProperty`:

| Where | Enum | Values |
|---|---|---|
| `CharacterHelper:TryExecuteDeath`'s `DownType` (offset 8 of 12) | `ECharacterDownType` | None 0, Prone 1, Supine 2, Stun 3, Custom 4 |
| `FieldTriggerItemBase.DegenerationType` (`0x678`) | `EArmamentDegenerationBuildType` | None 0, LightWeight 1, HeavyWeight 2, Sharpen 3, KetsugiSpecialization 4, SuckSpecialization 5, ElementalFire/Ice/ThunderProperty 6 to 8, Venom/Stun/Vanish/SlowStatusAilmentProperty 9 to 12, MAX 13 |
| `ChestBase.ChestState` (`0x648`, #69) | `EFieldTriggerChestState` | Wait 0, Opening 1, Opened 2 |

**Status:** verified (live, as above). The mod's declarations of the first two (`cv/death`,
`cv/pickups`) resolved in the game on Steam 1.53.93354 at a start and after three hot reloads,
with no error; `tools/sdk_diff.py --declared` found both enums' values the same as the SDK's.
Finding the enums in the first tick's walk left it at 21.9 ms at a start, as before, and the
members' part went from 0.26 to 0.46 ms (0.29 ms after a reload).

## Type dump against the Dumper-7 SDK

The mod's `dump` command writes every class, struct and enum the load guard lets through, with
sizes, properties, functions and parameters, as reflection reads them (format in
`tools/sdk_diff.py`); `task sdk-diff` compares it with the Dumpspace JSON of
[RoeanAigis/CodeVein-SDK](https://github.com/RoeanAigis/CodeVein-SDK) (Dumper-7, dumped at the
title screen in 2025-01). It takes about 110 ms on the game thread and 8 MB.

On Steam 1.53.93354, dumped in the prologue (`new-game` save): 3844 classes, 1646 structs, 947
enums, 17406 functions. Of what both have:

*   **The same:** all 5202 supers; all 22165 members' offsets, sizes, array sizes and bits; all
    15289 functions' flags, parameters and `Func` addresses (RVAs, e.g. `CharacterHelper:IsDying`
    `0xA6C800` in both); all 944 enums' values. So the SDK is of this build, and both the mod's
    reflection and Dumper-7 read the layouts above the same way.
*   **Sizes, 62 of 5202, all Dumper-7's choices:** it rounds a Blueprint class's
    `PropertiesSize` up to 8 (`0x31` → `0x38`), and gives a native class whose subclasses start
    inside its tail padding that start as its size (`AnimInstance`: `PropertiesSize` `0x3C0`,
    `MinAlignment` 16; its subclasses' first members are at `0x3B8`, the SDK's size). Use
    `PropertiesSize` for an instance's size, member offsets for layouts.
*   **Names Dumper-7 changes** (the tool pairs them): `_0` on a clash (`PF_MAX` → `PF_MAX_0`,
    `Name` → `Name_0`), `Param_<name>_0` for a parameter named like a type (`Index`),
    `UberGraphFrame_<class>`, characters C++ can't have (`Create Bullet Event`), a leading digit
    spelled out (`98` → `Nine8`), the part after a `/` of a function name, an `E` before an enum
    named without one, and `HasOutParams` for `FUNC_HasOutParms` (`0x400000`). An FName keeps the
    case it was first made with, so `debug` in one session is `Debug` in another.
*   **Only in one:** 276 classes and 4 structs only in the dump, all Blueprint content loaded in
    the prologue (cinematics, AI, UI widgets); 18 classes and a struct only in the SDK, the title
    screen's (`BP_TitleMenuUIComponent_C`, `WDT_EULA…`). Every native (`/Script/`) type is in both.

The SDK also gives `OFFSET_GWORLD` `0x3F2B4B0` (RVA): a lead for `GWorld`, not checked.

**Status:** verified (live dump, compared as above).

## Blueprint classes: when they load

**What:** when the Blueprint (`_C`) classes a level uses exist, for declarations
(docs/standards/game-types.md, #63).

Measured on Steam 1.53.93354 (2026-12-24) with Frida counting the objects whose class is
`BlueprintGeneratedClass` or `WidgetBlueprintGeneratedClass` every 2.5 s, from Frida's thread, and
the mod's journal for the flow's events; in the test save at the Underground Entrance Mistle:

*   **At a start**, the mod's first tick (331,429 objects, 1,039 Blueprint classes) came 6.5 s
    before `SaveLoaded`. `BP_FieldTriggerItem_C`, `BP_FieldTriggerItemWithin_C` and
    `BP_ItemChestBase_C` appeared within 4 s of `SaveLoaded`, the boss areas'
    (`BP_BossArea_C`, `BP_BossArea_St02_C`) within 7 s; 1,717 Blueprint classes in the world.
    `BP_FieldTriggerItemBase_C`, `BP_FieldTriggerMessage_C` and `BP_Player_C` were there before.
*   **At the return to the title** (`SaveUnloaded`), 651 Blueprint classes left within a second,
    the items', chests' and boss areas' among them; `BP_FieldTriggerItemBase_C` stayed.
    Continuing loaded them again within 4 s of `SaveLoaded`.
*   **In the world**, standing still, 10 Blueprint classes (`BP_FieldTrigger_DecreaseDifficulty_C`
    among them, from the hideout) left the object array 68 s after the first tick, with no flow
    event: a garbage collection.
*   **What they add** (the mod's `dump` in the world): `BP_FieldTriggerItem_C` only
    `UberGraphFrame` (and `ReceiveBeginPlay`, `ReceiveDestroyed`, Blueprint events);
    `BP_FieldTriggerItemWithin_C` and `BP_FieldTriggerItemBase_C` nothing but
    `GetActionButtonString`; `BP_ItemChestBase_C` the lid's meshes and hinge and four animation
    floats; `BP_BossArea_C` `PreBattleScale` and a BGM object. Every field and function #7, #8,
    #69 and #70 name is on a native class (`FieldTriggerItemBase`, `ItemChestBase`, `ChestBase`,
    `BossAreaBase`, `ItemComponent`, `CharacterHelper`).

So a declaration bound to a level's Blueprint class could not resolve at the first tick after a
start, would resolve after a hot reload in the world, and could lose its class at any collection.
Walking the object array to watch for them costs 24 to 35 ms a walk at about 500,000 objects ("The
first tick, part by part"), and nothing in the flow marks when they arrive or go.

**Status:** verified (live, as above, one start, one return to the title and one Continue).

## Calling and hooking functions found by reflection

**Calls** go through the object's vtable slot `0x3F`, not the `ProcessEvent` body: `AActor`
overrides it, as in stock UE (slot `0x3F` of `Default__Actor`, `Default__Pawn`,
`Default__BP_Player_C` and `Default__PlayerController` holds `0x141AF9090`; `Default__Object`'s
holds the stub `0x140E9DFA0` to `ProcessEvent`). A static function (`FUNC_Static` `0x2000`, e.g.
every `CharacterHelper` function: flags `0x14022401`) is called on its class's default object. The
parameter block is `ParmsSize` bytes, each parameter at its property's offset, the return value at
`ReturnValueOffset`.

**Native functions:** `Func` (+0xB0) of a `FUNC_Native` (`0x400`) function is its exec thunk,
`void(UObject* Context, FFrame& Stack, void* Result)`, reached through a Denuvo jmp stub. A call
through `ProcessEvent` runs the thunk once, but the game's own calls mostly don't go through it:
hook the C++ implementation the thunk calls instead ("Hooking a native function", below).

On Steam 1.53.93354: `CharacterHelper:IsDying(target: Object) -> bool` has 2 parameters, 9
bytes, the return at 8; its `Func` is the stub `0x140A6C800` to `0x147D7C160`.
`GameplayStatics:GetPlayerCharacter(WorldContextObject: Object, PlayerIndex: int32) -> Object`
(flags `0x14022401`) has 3 parameters, 24 bytes, the return at 16; its `Func` is the stub
`0x142334B60` to `0x1506B2F00` (read with Frida, 2026-12-24). The `functions` suite checks these
since #68 removed the IsDying hook: it is the function `cv::Player::Find` calls. The player pawn
in the prologue is `/Game/Maps/MainGame.MainGame:PersistentLevel.BP_Player_Tutorial_C_0`
(a subclass of `BP_Player_C`).

**Status:** verified (live: the mod calls `CharacterHelper:IsDying` on the player character
through `ProcessEvent` and reads `false`. A hook on its thunk saw only that call, one per command;
a hook on its implementation also sees the game's own calls, hundreds of thousands a minute,
"Hooking a native function").

## Hooking a native function

A native function's exec thunk sees only some of its calls, and those in two shapes; its C++
implementation sees all of them with plain arguments. So the mod hooks the implementation
(`ue::NativeHook`), found from the thunk by a pattern searched only inside the thunk
(`CVAP_IMPLEMENTATION` in `src/build/internal/build/signatures.inc`).

Measured with Frida on Steam 1.53.93354 (2026-12-23), resting at a Mistle in a test save:

*   `AppSaveManager:SetGameProgress(Symbol: FString, WorldContextObject, Flag: bool)`: 60 calls to
    the implementation (`0x6D4FF40`, `void(const FString* Symbol, UObject* WorldContextObject,
    bool Flag)`, for example `"Boss_PDFixed09_Main"` through `"Boss_Tower3_St23_Sub"`, `false`,
    `MainGame_C`), none to the thunk (`0x76C5390`): the game's C++ calls the function directly.
*   `AppSaveManager:CheckGameProgress`: 49 calls to the implementation (`0x6CE4480`), none to the
    thunk.
*   A thunk called from Blueprint gets an `FFrame` (Object `+0x18`, Code `+0x20`, Locals `+0x28`,
    PropertyChainForCompiledIn `+0x80`) whose Code is not null and whose Node is the calling
    Blueprint function: the arguments are still bytecode (`00` a local, `01` an instance
    variable, `1E` a float constant, `16` the end of the parameters), which the thunk evaluates
    with `FFrame::Step` (`0xEA1500`) and `StepExplicitProperty` (`0xEA1530`). Only a call through
    `ProcessEvent` has Code null and Locals the parameter block. Reading arguments in a thunk hook
    would mean evaluating bytecode.

**Finding the implementation:** no rule without a pattern works for every thunk. A static
function's thunk calls the implementation directly, but after helpers that vary with the
parameters (an `FString` copy `0x5B71E60`, the `memcpy` import `0x2ABC6D0`, `FMemory::Free`
`0xBDF9B0`), so "the first call" or "the last call" each pick the wrong one somewhere; a member
function's thunk calls it through the vtable, or jumps to it there (`MulticastGainRewards`'s "makes
no call"), which "Hooking a member function" below covers. A disassembler
(Zydis, 543 KB) would still need a rule per thunk. So each implementation has a pattern, searched
in the first `within` bytes of its thunk, where it must match once: thunks lie back to back, and
IsDying's pattern also matches the next thunks' calls at `+0x255` and `+0x375`.

| Function | Thunk | Pattern's match | Implementation |
|---|---|---|---|
| `CharacterHelper:IsDying` | `0x7D7C160` | `+0x55`, the call after `48 89 7B 20` | `0x6130A10` (`bool(AActor*)`) |
| `AppSaveManager:SetGameProgress` | `0x76C5390` | `+0x11B`, `48 8B 55 38 48 8D 4D E8 44 0F B6 C7 E8` | stub `0x7C88B0` to `0x6D4FF40` |
| `AppSaveManager:CheckGameProgress` | | `48 8B 54 24 68 48 8D 4C 24 38 E8` | `0x6CE4480` |
| `AppSaveManager:SetGameProgressInt` | `0x76C5640` | `+0x10A`, `44 8B 45 28 48 8D 4D E8 48 8B 55 38 E8` | stub `0x7C8E10` to `0x6D50700` |
| `AppSaveManager:SetGameTempProgress` | `0x76C5810` | `+0x11B`, `SetGameProgress`'s bytes | `0x6D50AB0` |
| `ScenarioManager:SetProgressFlag` | `0x8DDFDF0` | | `0x7086090` |
| `ScenarioActor:SetProgressFlag` | `0x8D71060` | | `0x6FE5D90` |
| `AppSaveManager:IsLockProgress` | | | `0x6D1E390` |
| `KismetSystemLibrary:GetGameTimeInSeconds` | `0x10ABB570` | the call at `+0x68`, after `FFrame::Step` and `StepExplicitProperty` | `0xEC36190` |
| `CharacterHelper:RequestPlayerTeleport` | | | `0x617C500` |
| `AIDataManager:OnPlayerDeath` | `0x74E3250` | `+0x87`, `48 8B 54 24 38 48 85 C0 48 8B 4C 24 48 40 0F 95 D7 48 01 C7 48 89 7B 20 E8` (the call at `+0x9F`; the thunk is `0xB0` bytes) | stub `0x7673E0` to `0x6BF2560` (`void(UObject* WorldContextObject, AActor* target)`) |
| `CharacterHelper:RequestTryExecuteDeath` | `0x7DA98F0` | the call at `+0x16E` | `0x617DEE0` |
| `AIDataManager:GetDeathCount` | `0x74E0650` | the call at `+0xA5` | `0x6BC83B0` |
| `CharacterHelper:SetBuddy` | `0x7DAD610` | `+0x87`, `0F B6 54 24 38 48 85 C0 48 8B 4C 24 48 40 0F 95 D7 48 01 C7 48 89 7B 20 E8` (the call at `+0x9F`; the thunk is `0xB0` bytes) | stub `0x50AB90` to `0x6189BA0` (`void(AActor* target, ECharacterActionNPCType Type)`) |

`signatures.inc` has OnPlayerDeath's pattern (since #68; IsDying's was until then, the first
example of a native hook) and SetGameProgress's and SetGameProgressInt's (since #6, "The progress
flags: setters and loads"); the others are for the issues that hook them (#7), which add their own
lines and `task sigscan` checks.

SetBuddy's thunk is the exec of CharacterHelper's native registration entry for `SetBuddy`: a table
of 703 sorted `{name, exec}` pairs in `.rdata`, the one whose `GetItemOrWeaponOrJinkaku` leads to
that function's checked thunk `0x7D56610` (another table there has the same names with different
code). Its exec `0xA77D40` jumps to `0x7DAD610`. The body at `0x6189BA0` first stores the byte
argument (`mov [rsp+0x10], dl`). Found statically, Steam 1.53.93354 (#118). The build before this
entry (73918ba) logged at the first tick, in the one window it ran (2026-12-28, stopped at the
title): "CharacterHelper:SetBuddy: no pattern in signatures.inc leads to its implementation", so its
partner hook never went in. Hooked live with this entry (bf49608, window W2, 2026-12-28): at
`0000000146189BA0` at the first tick and again after the suite's reload. No call was observed,
since no partner was chosen ([story-order.md](story-order.md#partner)).

**Status:** verified (live, Steam 1.53.93354, 2026-12-23): the measurement (Frida), IsDying's
pattern (`task sigscan` finds `0x6130A10` from the thunk), and the mod's hook on it
(`ue::NativeHook`, installed at the first tick on each of 12 loads of the DLL, 11 of them hot
reloads). A call through `ProcessEvent` reaches the implementation through the thunk: the
`player` command's own call was counted once each time. The game's own C++ calls it constantly
(711,221 calls between the first tick and the first `player` command, a minute or two at the
Mistle, the last on an enemy, `BP_TmpEnmy_SlaveVamp_Sw_St02_2440`), which the thunk hook had
never seen.

## Hooking a member function

A member native function's thunk ends in a virtual call to its C++ implementation: `mov rax,
[rcx]`, then `call` or `jmp qword ptr [rax+disp]`, where the displacement is the slot's byte
offset in the object's vtable. UHT gives an RPC (`Server`, `Client`, `NetMulticast`) and a
`BlueprintNativeEvent` a virtual `_Implementation`, and an RPC with validation a virtual
`_Validate`, called first; that is what the thunk calls. The mod reads the displacement from the
thunk (`CVAP_IMPLEMENTATION` with resolve `kVtable`, decoded by `build::VirtualCallOffset`) and the
entry from the vtable of the bound class's default object (`Implementation` in `ue/declare.h`),
then follows the jmp stubs. `task sigscan` does the same from the exe with the vtable's RVA
recorded (`CVAP_VTABLE`): vtables are in `.rdata`, and the static read matched the live one.

Measured on Steam 1.53.93354 (2026-12-24), in the exe (`llvm-objdump`, Func from the Dumper-7
dump's `FunctionsInfo`) and live with Frida in the test save at the Underground Entrance Mistle
(each default object's first qword, the entry, its stubs followed):

| Function | Kind | Thunk | Virtual call | Vtable (RVA) | Entry → implementation |
|---|---|---|---|---|---|
| `ItemComponent:RPCServer_GainItem` | server RPC | stub `0xAE10C0` → `0x85B2030` (`0xF8` bytes) | `call [rax+0x478]` (`_Validate`), then `call [rax+0x480]` at `+0xE2` | `0x2CCE598` | `0x478`: `0x1406670` (`mov al, 1; ret`); `0x480`: stub `0x5AF5B0` → `0x84F6810` |
| `ItemComponent:RPCClient_GainItem` | client RPC | stub `0xAE0FC0` → `0x85B1E20` | `call [rax+0x468]`, then `+0x470` | `0x2CCE598` | `0x470`: stub `0x5AF5A0` → `0x63069E0` |
| `ItemComponent:Multicast_AddArticleToInventory` | multicast RPC | stub `0xAE0790` → `0x85AF1A0` | `call [rax+0x448]`, then `+0x450` | `0x2CCE598` | `0x450`: stub `0x5A3DA0` → `0x62FFF10` |
| `BossAreaBase:MulticastGainRewards` (#70) | multicast RPC | `0x23A7C90` (no stub) | `jmp [rax+0x5F0]` at `+0x18`, a tail jump | `0x2D06FD0` | stub `0x6B1CB0` → `0x6A0B170` |
| `ScenarioProgressLoader:ReloadProgress` (#8) | BlueprintNativeEvent | `0xB53920` | `jmp [rax+0x5E0]` | `0x2D8FE38` | `0x1C2DBB0`: a bare `ret` |
| `ChestBase:SpawnContents` (#69) | BlueprintNativeEvent | stub `0xA8E0F0` → `0x7E7CA40` | `call [rax+0x730]` | `ChestBase` `0x2D0A1F0`, `ItemChestBase` `0x2D1E6C0` | `ChestBase`: `0x48F360` (`xor al, al; ret`); `ItemChestBase`: stub `0x6FEF40` → `0x6B0D960` |
| `ChestBase:Server_SetChestState` (#69) | server RPC | stub `0xA8CB00` → `0x7E77F10` | `call [rax+0x700]`, after validation at `0x6F8` | `ChestBase` `0x2D0A1F0`, `ItemChestBase` `0x2D1E6C0` | stub `0x6C01A0` → `0x6A243E0`; [live trace](chests.md) |
| `FieldTriggerBase:HoldStateEvent_OnNotifySave_Implementation` (#7) | interface implementation | `0xAD3DF0` | `add rcx, 0x380`, then `jmp [rax+8]` | the interface's sub-object, at `+0x380` | `0x1C2DBB0`: a bare `ret` |

*   **The bound class's implementation.** All five `ItemComponent`s seen (the player's, Oliver's,
    and the Blueprint templates of `BP_Player_C`, `BP_Player_Tutorial_C` and `BP_ActionNPCCommon_C`)
    have `ItemComponent`'s vtable: a Blueprint subclass shares its native parent's. A native
    subclass may override: `ItemChestBase`'s `SpawnContents` is not `ChestBase`'s, so #69 binds
    `ItemChestBase`.
*   **An empty native implementation.** `ReloadProgress`'s and the hold-state event's are the same
    bare `ret` (the linker folded them). #8 calls `ReloadProgress` through `ProcessEvent`, which
    runs the Blueprint override. Ground-item hold state is written through a direct native
    component setter ([pickups.md](pickups.md#native-entry-points)).
*   **Interface functions** aren't covered: the thunk adds the interface's offset in the object
    (`+0x380`) before it reads the vtable. The offset is in the class's reflected `Interfaces`
    (`PointerOffset`), not read here.
*   **`MulticastGainRewards`** is reached the same way as a `call` (the decoder takes `jmp` too);
    its entry is a real function (`0x6A0B170`). #70 added its `CVAP_IMPLEMENTATION` line
    (virtual tail jump within `0x1F`) and observed the call at two in-game defeats
    ([bosses.md](bosses.md)).

**A pickup** (the mod's hook, `cv/items.cc`, and Frida's trace of `ProcessEvent` before it): the
ground item `FieldTrigger_Item_C11_12` near the Underground Entrance Mistle, the player moved next
to it (`K2_SetActorLocation`) and E pressed. `FieldTriggerBase:OnElected`, then
`ProcessInputButtonEvent` twice (press and release), then `RPCServer_GainItem` through
`ProcessEvent` on `BP_Player_C_0.Item`, whose implementation ran with the component, the article
`DA_Item_Expendables_NonEssential_9` and the count 1 (returning into the thunk, `0x85B2118`), then
`RPCClient_GainItem` and `Multicast_AddArticleToInventory` (the server implementation is only
`this->ProcessEvent(FindFunctionChecked(RPCClient_GainItem), …)`), then `CheckContinueBinding` a
few dozen times, `ProcessFinish` and `OnDefeated`. With the mod alone, the same pickup in the
restored save logged `journal ItemGained tick=6538 article=DA_Item_Expendables_NonEssential_9
count=1 owner=BP_Player_C_0` and, in the same tick, `journal FlagSet tick=6538
name=IAF_Expendables_NonEssential_9 map=BoolMap old=0 new=1 setter=SetGameProgress`: the first
flag seen changed by play, written through `SetGameProgress` (#6). Before it, `bGetItem` (`+0x6A0`,
Dumper-7) read 0 on all 23 ground items of the area.

**`CharacterHelper:GainItem`**, called through `ProcessEvent` on the player with an article,
didn't reach `RPCServer_GainItem`'s implementation as Frida counted it. Frida doesn't run its hooks
for calls made from inside its own callbacks, which is where the probe made its calls, so that
count proves nothing; it wasn't checked with the mod.

**Idle calls** (the `performance` suite's, `cv::CallItemHookIdle`): `RPCServer_GainItem` with
no article and a count of 0 on the player's component, through `ProcessEvent`, 1,000 times. The
mod finds that component with `Actor:GetComponentByClass`: the Dumper-7 SDK's only
`UItemComponent*` field is the Blueprint field `BP_Player_C.Item` (`+0xDC0`), and no native class
holds one. Each
ran the implementation, then `RPCClient_GainItem` and `Multicast_AddArticleToInventory` with the
null article (1,000 of each, traced with Frida); the multicast's implementation returns at once on
a null article (`test rax, rax; je`, at its start). The game carried on, nothing showed on screen,
the log had no error, and the hook counted no item. The observer averaged 20 ns (worst 300 ns).

**Status:** verified (live, Steam 1.53.93354, 2026-12-24: the hook at `0x84F6810` on two loads of
the DLL, one a hot reload; one real pickup; the suites passed 11 of 11 after a reload, and again
on the build with #63's changes, the observer then 22 ns). Not
measured: an item given another way (a chest's contents, a shop, a boss's reward), which #69
and #70 study. See [pickups.md](pickups.md) for #7's ground-item results.

## The mod's cost in the game

Measured with the mod's `perf` command (`base/timing.h`, docs/standards/performance.md) on Steam
1.53.93354 (2026-12-24), in the test save at the Underground Entrance Mistle, standing still:

*   **Frames:** over 30 s, 1,817 frames, mean 16.7 ms, worst 17.3 ms, none over 50 ms (60 fps,
    vsync). Loading the save from the title gave 17 frames over 50 ms and one of 2.24 s.
*   **The mod's tick work** (the queue, nothing queued): mean 1.3 us, worst 14.2 us.
*   **The first tick** (resolving the three declaration groups and installing the `IsDying` hook):
    99.7 ms after a start, 134 to 136 ms after hot reloads, before #66; 24.5 to 27.5 ms and 26.5
    to 28 ms after it ("The first tick, part by part", below).
*   **The `IsDying` hook's observer:** 318,689 calls in the 30 s (about 10,600 a second), mean
    33 ns, worst 97.7 us, 3 calls over 10 us (why those few took longer, preemption or a page
    fault, wasn't looked at): about 0.35 ms a second of the game thread. The two clock reads that
    measure it are not included.
*   **Walks of the object array:** 42 after a start (the tick-hook waiter's searches, the first
    tick's), none since; the `player` command and the `performance` suite's `cv::Player::Find`
    and `cv::ProgressFlags::Find` make none. Before #65, `cv::GameInstance` found the engine with
    `ue::FindEngineObject`, which walks the array twice (`FindClass`, then the instances): 4 walks
    for the two `Find`s, which the `performance` suite showed by failing when that was put back.

**Status:** verified (live, as above; the in-game `performance` suite passed after each of three
hot reloads, and failed once with each of its checks broken).

### The queue's budget per tick

The game thread's queue (#67) runs work each tick until it has used 2 ms, then carries the rest;
a job of steps goes behind the rest after each step. Measured on Steam 1.53.93354 (2026-12-24) at
the Mistle with the `performance` suite's bulk job, 100 steps of 0.5 ms (50 ms of work), queued
with `ue::QueueOnGameThread`. The suites run one at a time, so the job ran alone; four runs:

*   It took about 25 ticks, at most 4 steps in one. `perf` over each run gave 109 or 110 steps
    in 34 or 35 ticks: the bulk job's 100, and the other suites' own steps, each in a tick before
    or after the job. 24 ticks carried work over. The worst tick was 3.5 to 3.8 ms; a bulk tick
    can't take that long (its steps before its last took under 2 ms, which the suite checks, and
    the last about 0.5 ms), so it was a tick with one of the other suites' steps. The longest wait
    was 16.7 ms (a frame) and the longest step of a job 503 to 563 us. Frames over the window:
    mean 17.0 ms, worst 31.6 to 33.5 ms, none over 50 ms.
*   With the game's queue given a 100 ms budget instead, all 100 steps ran in one tick: that
    tick took 50.0 ms, a frame took 55.5 ms, and the suite failed on the tick (49.5 ms of the job
    before its last step there) and, with that check taken out, on the frame. With the 10 ms
    limit on a job's step set to 100 us, it failed on the bulk job's 0.5 ms step.

**Status:** verified (live, as above; the unit tests in `tests/ue/task_queue_test.cc` check the
budget, the order, carried work, steps and closing on a fake clock).

### The first tick, part by part

The mod logs each part of the first tick (`first tick: <objects>; types …, members …, hooks …`,
`cv::OnFirstTick`). Measured on Steam 1.53.93354 (2026-12-24), in the same save, after a start
(331,429 objects; recorded then as the Continue loading screen, though the first tick at a
start comes before the load, "Game thread at the cold title") and after hot reloads at the Mistle (about
501,000 objects), each change on its own, in order:

| Change | Start | Hot reload | Types walk | Default-object walk |
|---|---|---|---|---|
| Before (#65) | 98 ms | 132 ms | 74 / 95 ms | 21 / 34 ms |
| Classes and structs told apart by their class, once per class | | 77 ms | 41 ms | 34 ms |
| Default objects read from the class (`UClass+0xF8`), no second walk | | 44 ms | 41 ms | none |
| The walk prefetches the object 16 slots ahead (`memory::Prefetch`) | 24.5 to 27.5 ms | 26.5 to 28 ms | 21 to 23 / 24 to 25 ms | none |

(Walk times are after a start / after a reload.) The members took 0.21 ms (0.35 ms after a
start) and installing the `IsDying` hook 2.2 to 3.4 ms throughout.

With #62's items group and its hook (four hooks and six groups), the first tick took 32.3 ms after
a hot reload, against 31.2 ms with #6's three hooks; after a start (331,429 objects) the types took
21.9 ms, the members 0.36 ms and installing the four hooks 11.3 ms (the `performance` suite and the
first tick's log line, Steam 1.53.93354, 2026-12-24). With #63's pickups group as well (seven
groups), 33.5 ms after a hot reload: types 24.8 ms, members 0.33 ms, hooks 8.1 ms (501,131
objects); after a start, types 23.9 ms, members 0.46 ms, hooks 11.1 ms.

**Over the budget (#89).** By the end of 2026-12 (25 groups, about 13 hooks), the first
tick's log line on Steam 1.53.93354 showed these ranges over the live windows of issues 111,
113, 114, 117, 118 and 134:

| | Objects | Types | Members | Hooks | Whole |
|---|---|---|---|---|---|
| Start (cold title) | 331,426 | 20.0 to 23.6 ms | 3.7 to 5.8 ms | 26.2 to 37.4 ms | about 50 to 64 ms |
| Hot reload at a Mistle | 497,000 to 501,000 | 22.6 to 25.8 ms | 2.2 to 2.6 ms | 20.3 to 27.0 ms | about 45 to 54 ms |

The walk is no slower than after #66. Installing the hooks grew with their number: 2.2 to 3.4 ms
with one hook, 8 to 11 ms with four, and now 20 to 37 ms, about 2 to 3 ms per hook. The log's
timestamps give the same 2 to 4 ms between one module's `hooked` line and the next. A hook costs
more after a start than after a reload.

That much is observed. What follows is a hypothesis from reading the code, not yet timed or
counted in the game.

*   **Hypothesis: where a hook's time goes.** The hooks are written by the hot-reload host
    (`hot-reload-host.asi`), not the mod. Each `host.Hook` writes its jump with every other
    thread of the process suspended (game-mod-libs 5aa6765, `hot-reload/host/hooks.cc`,
    `WriteSuspended`). It walks the threads with `NtGetNextThread` at least twice, suspends
    each one and reads its context, then resumes it and closes its handle. That is a few system
    calls per thread, per hook. The list of threads starts with room for 64 on every call. A
    process with more threads fills it (`kFull`), lets every thread go, and suspends them all
    again with room for 128. So the cost would be the number of hooks times the number of threads.
    The retries could double it past 64 threads, and more threads during a start's load would
    explain the larger cost there. Each walk counts every thread of the process. So the retries
    follow from the thread count: none up to 64, one up to 128, two up to 256.
*   **The test of it.** The game's thread count (`Get-Process`'s `Threads.Count` for the
    game's PID) was read at the title and at a Mistle. Then the pinned host was compared with
    one whose list starts with room for 256. That host was built from the same source with
    that one constant changed, and its growth and safety were unchanged. The counts are context
    only: one read at the title or a Mistle can't prove the count during the install. A count
    over 80 at either was the reason to try the larger list; a lower one wouldn't have ruled out
    retries during the install.
*   **Measured (2026-12-28, one window).** One start, one manual reload and one `task
    game-test` reload with each host, on a fresh copy of the #9 all-items save at Mistle 2,
    Offline. The mod DLL was the same byte for byte, and 16 hooks went on. Thread counts (by
    the game's PID, context only): 93 and 92 just after the first tick, 89 and 88 at the
    title, 84 and 84 at the Mistle. Hooks, then the whole first tick (`perf`):

    | | Pinned (room for 64) | Room for 256 |
    |---|---|---|
    | Start (331,426 objects) | 38.1 ms, 65.6 ms | 29.2 ms, 54.8 ms |
    | Manual reload (about 497,190) | 26.4 ms, 53.8 ms | 23.6 ms, 51.7 ms |
    | `game-test` reload | 26.9 ms, 54.6 ms | 23.9 ms, 51.3 ms |

    Types (20.6 to 24.7 ms) and members (2.8 to 4.4 ms) stayed within their earlier ranges.
    The larger list took 3 ms off each reload's hooks and 9 ms off the start's. Each of its
    hook samples still lies inside the pinned host's earlier spread of hook times (start 26 to
    37 ms, reloads 20 to 27 ms), so one window suggests the effect but doesn't settle it. All
    six first ticks took more than the 50 ms budget. Only the two `game-test` reloads were
    judged by the `performance` suite, which failed both (54.6 and 51.3 ms); the other four are
    `perf` readings. So the larger list alone doesn't bring the first tick under the budget.
*   **Deferred (#89, 2026-12-28).** Kyle deferred further work on the first tick's cost. Writing
    every jump of the first tick under one suspension would cut more, but it changes the host's
    interface to the mod, and it hasn't been made or measured. The mod keeps the pinned host
    (game-mod-libs 5aa6765, its list starting with room for 64), and the 50 ms budget
    (docs/standards/performance.md) stays as it is, so the `performance` suite still failed on
    the first tick in that trial.
*   **What wouldn't help.** Spreading the hooks over ticks would leave events unseen for those
    ticks after a reload. It would also split hooks that must go on together, such as the
    chests' award guard and input. Installing them from another thread would still suspend the
    game thread once per hook.

*   **What the walk cost.** Before, the types walk built every object's class name as a
    `std::string` to tell script structs apart, and checked every object against the class
    `Class` through its whole chain of supers. Whether an object is a class, a struct or neither
    depends only on its class, so that is now worked out once per class (`TypeKinds` in
    `declare.cc`). The default-object walk did almost nothing per object, and still took 34 ms:
    about 67 ns per object, a cache miss on each object's header. Prefetching the object 16
    slots ahead overlaps those misses (16, 32 and 64 slots measured the same, 23.1 to 23.5 ms).
*   **Matching on FName indices wasn't done.** Once only classes and structs reach the name
    lookup, 5,909 objects do, and reading and looking up their names took 0.74 to 0.81 ms of the
    walk's 41 ms (timed separately in an experiment): not worth a second way of comparing names.
*   **When a player's first tick happens** (historical, 2026-12-24; superseded by "Game thread at
    the cold title", #102). As recorded then: at a start, the engine's first tick comes with
    Continue: in the game's log the frame counter went from 0 to 1 about 0.4 s after the mod's
    first tick, the frame after the first tick took 2.30 s (the game's own load, `perf`), and the
    world appeared about 6 s after Continue. Screenshots taken during Continue's stall, before
    the first tick, and in the seconds after it showed the loading screen (an item's lore page)
    each time. So players never see the first tick; only a hot reload during play does, as one
    or two long frames. #102 contradicts this: the stock game's engine ticked at the cold Offline
    title menu, and the mod's logs put its first tick (47 to 48 ms) before `SaveLoaded`. Which
    screen that tick lands on, and whether players see it as a hitch, is unproven (#104).
*   **Spreading the resolving over ticks wasn't needed** (2026-12-24; no longer under the
    budget since then, "Over the budget" above): at 28 ms at most, the first tick was well under
    its budget of 50 ms (docs/standards/performance.md). The walk cost 63 to 69 ns per object
    after a start (331,429 objects) and 48 to 50 ns after a reload (about 501,000): at the
    costlier rate, the budget holds up to about 680,000 objects, and #6's and #7's declarations
    add members, which cost little (0.2 ms for the three groups).

**Status:** verified (live, as above: each row after at least two hot reloads, the start rows
after two starts; the in-game suites passed 10 of 10 after the changes).

#### Stopping the type walk early (#89)

On Steam 1.53.93354 at `b5fff64` the Wave 18 trial took 66.2 ms cold and
57.2 ms on reload. The types pass alone took 21.7 and 25.0 ms for 331,427
and 499,563 objects respectively. The mod already keeps the first class or
struct of the requested kind and name, and the first enum of each requested
name. Later objects cannot replace those matches.

**Offline estimate.** List the short names and kinds of every bind and used
enum in `cv::Declarations()` with `CVAP_DEV` enabled. Deduplicate by kind and
name. In the archived Steam Dumper-7 object dump (338,742 slots), look up
the first matching Class, ScriptStruct or Enum by its last path component.
All 73 classes, 12 script structs and 17 enums appeared by hexadecimal index
`29C7` inclusive (10,696 slots). The last was `WeaponStorageInfo`. This
comparison ignores the live load guard. It predicts neither the live order
nor the time saved.

`FindTypes` now counts each binding and each distinct enum name still missing.
End the walk when the last is set. A missing declaration still needs the
whole walk. Default objects come directly from the class and members from
the owner's fields even when they sit later in the array. The first-tick
log's object count means objects visited after the load guard, so it no
longer estimates the array size. Hook installation and the 50 ms limit are
unchanged. Compare the visited count and timings at cold start and reload with
the same configuration before judging #89.

**Live check, Steam 1.53.93354, 2026-12-30.** On `c158dcb`, repeat the
[automatic Stats trial](connection-ui.md#automatic-stats-on-steam) with T
and room95. Compare the mod's first-tick line with `perf` at cold start and
the automatic report from the one closed-menu `task game-test` reload at the
Underground Entrance Mistle. Automatic mode starts disabled on both loads.

| Load | Visited | Types | Members | Hooks | First tick |
|---|---:|---:|---:|---:|---:|
| Cold | 10,696 | 1.1 ms | 4.1 ms | 38.1 ms | 43.8 ms |
| Reload | 10,696 | 952.1 µs | 3.3 ms | 28.8 ms | 33.4 ms |

Both loads resolved 30 groups without errors. The visited counts matched the
offline prediction. Both first ticks were below 50 ms. The suite passed 16/16,
including performance (Task exit 0). The parts are separately timed and do
not include all first-tick work. Other timings also varied between trials.
Later Steam trials repeated both measurements with 31 declaration groups. The
[single label preview](native-ui.md#single-label-preview) took 42.9 ms cold
and 30.6 ms on reload. The [mixed previews](native-ui.md#recipient-first-previews)
took 42.4 and 31.2 ms. The [confirmed chest send](pickup-ui.md#native-chest-send-on-steam)
took 43.0 and 33.5 ms. All three runs passed 16/16 including performance.
These separate builds stayed within the same 50 ms first-tick budget. The
startup event job and input observers have separate budgets.

During the Stats suite the worst frame was 221.6 ms, the worst tick and queue tick
both 216.5 ms. The queue carried work over on 28 ticks. The longest job step
was character save hooks at 4.4 ms. These whole-suite measurements include
synchronous work and are separate from the performance suite's bulk test.

## The player character across a death

Dying replaces the player character: the game destroys the `BP_Player_C` object and spawns
another. Measured on Steam 1.53.93354 (2026-12-23) in the test save at the Underground Entrance
Mistle, killing the player with `CharacterHelper:TryExecuteDeath(target, DownType 0,
IsSkipDeathAnimation false, IsForce true)` through `ProcessEvent` (Frida), twice:

*   `BP_Player_C_0` (slot 486619) stayed the only `BP_Player_C` through the death animation,
    about 10 s; then `BP_Player_C_1` took its place, at another address and in another slot
    (485021, a free one reused), and the old one was gone from the object array within 4 s. The
    second death gave `BP_Player_C_2` the same way.
*   `GameplayStatics:GetPlayerCharacter` gave the old object until the new one existed, then the
    new one: the mod's `player` command, asking it every 3 s, moved from `_0` to `_1` and from `_1`
    to `_2` without a reload. The `IsDying` hook kept counting (it is on a function, not on an
    object), and the in-game suites passed 9 of 9 after the respawn and after a reload.
*   During the death, `CharacterHelper:IsDeath` on the dying character was `true` within 2.5 s;
    `CharacterHelper:IsDying` stayed `false` throughout (polled every 100 ms, and every 3 s by the
    `player` command). `IsDying` isn't the death flag; a death is detected on the death path
    instead, at `AIDataManager:OnPlayerDeath` ("Detecting the player's death", below).

So a handle to the player character is good only for the game-thread call that found it: find it
again each time (`cv::Player::Find`), or keep its slot and check it with `ue::StillAt`. A new
object can reuse a freed slot, and in principle the same address too, which a slot and an address
together don't tell apart ("Open", below).

**Status:** verified (live, twice, as above).

## Detecting the player's death

`AIDataManager:OnPlayerDeath(WorldContextObject, target)`, a static native function, is called
once per death of the player character, by the game's own death sequence, and not for an enemy's
death; the mod hooks its implementation (`cv/death.cc`) and emits `PlayerDied`. Measured with Frida
on Steam 1.53.93354 (2026-12-24) in the test save at the Underground Entrance Mistle, with hooks on
the implementations of `OnPlayerDeath`, `CharacterHelper:TryExecuteDeath`,
`CharacterHelper:RequestTryExecuteDeath` and `AIDataManager:GetDeathCount`, and every
`ProcessEvent` call to a function whose name holds Death, Dead, Dying, Respawn or Revive:

*   **The player, twice in a row**, killed with `CharacterHelper:TryExecuteDeath(player, DownType
    0, IsSkipDeathAnimation false, IsForce true)` through `ProcessEvent`: `OnPlayerDeath`'s
    implementation ran once each time, 2.85 s after the call, from the game's C++ (return address
    RVA `0x6334993`, not the call's own path), with `WorldContextObject` and `target` both the
    dying character (`BP_Player_C_0`, then `BP_Player_C_1`). In the same tick: the Blood Code's
    `KetsugiFunctionBase:OnDying` and `OnDeath`, `FadeUIComponentIF:RequestDeathFade`,
    `BP_FadeUIComponent_C:ExecuteDeathFade` and the player's
    `FadeCallbackEventIF:OnNotifyBeginDeathFade`; 3 s later `OnNotifyEndDeathFade`, and the player
    respawned at the Mistle. So it marks the start of the death fade, when the death is decided.
*   **An enemy** (`BP_SlaveVampire_Bayonet_St02Underpass_1741`) killed the same way:
    `EnemyCommonBase:OnDeath` through `ProcessEvent`, and no `OnPlayerDeath`.
*   In these forced-death trials, neither `RequestTryExecuteDeath` nor `GetDeathCount` was
    observed, and `DeathComponent:Multicast_MigrationToDeath` did not go through `ProcessEvent`.
    The hook on `0x61B1BF0`, taken from `TryExecuteDeath`'s thunk by
    disassembly, didn't see the call either: that thunk's implementation wasn't found.
*   **No cause:** the arguments are the world context and the dying character. What killed the
    player would have to come from elsewhere (`CharacterHelper:GetTakeDamageHistory` is a
    candidate, not looked at).
*   **Called with no world and no target** (`OnPlayerDeath(nullptr, nullptr)` through
    `ProcessEvent`, as the `performance` suite does a thousand times): the implementation ran each
    time and did nothing seen. No other function above was called, the flow state stayed
    `FieldAsHost` and the game carried on (1,000 calls, with the hooks above attached).
*   **The flow state** (`AppGameInstance.FlowManager`'s `CurrentFlowState`, sampled every 50 ms)
    stayed `FieldAsHost` through each death and respawn: a death is not a flow transition.

**The mod's hook** (`cv/death.cc`, 2026-12-24, the same save): installed at the first tick of
each load at `0x6BF2560` (the pattern found it; `task sigscan` finds it in the exe). Three deaths
forced as above, two in a row and one after a hot reload, gave one journal line each (`journal
PlayerDied tick=5862 character=BP_Player_C_0 level=MainGame`, then `BP_Player_C_1`, then
`BP_Player_C_2` after the reload), and the `player` command counted one death since the reload.
The observer averaged 18 to 27 ns over the `performance` suite's 1,000 idle calls (worst 300 to
400 ns). The suites passed 10 of 10; the suite failed once with a 10 ns hook budget and once with
a wrong RVA expected. A death while the DLL reloads is missed (the hook is out), and a job queued
before a reload is dropped with the queue.

### Natural combat and NPC revive

Steam 1.53.93354, 2026-12-25, Offline disposable save. Frida observed the native
`/Script/Extensions.AIDataManager:OnPlayerDeath` implementation and relevant
`ProcessEvent` calls, and sampled the player via the reflected
`/Script/Extensions.CharacterHelper` getters about every 33 ms. The mod's hook records the tick
of the native call and queues `PlayerDied` for a later tick. The event carries the observation
tick. We entered Oliver Collins's arena in Ruined City Underground using a checkpoint teleport
and position setup, and let Oliver land the hits.

| Case | Observed sequence | Native `OnPlayerDeath` | Queued `PlayerDied` |
|---|---|---|---|
| Lethal hit with Louis | From 20 to 0 HP with `IsDying=true` and `IsDeath=false`. `KetsugiFunctionBase:OnNarrowEscape` followed `OnDying` by 1.47 s. The same pawn recovered to about 260 HP and `IsDying=false`. | 0 | 0 |
| Lethal hit after `CharacterHelper:ResetBuddy` | From 20 to 0 HP and a 3.25 s dying interval. The setting read 255 while Louis's actor remained present until respawn. | 1 at fade onset | 1 |
| Solo lethal hit after respawn | `GetBuddy=255` and `GetBuddyInstance(target, NPC)=nullptr`. Ordinary hits reduced full HP to zero. `IsDying=true` at zero HP for about 3.2 s, then `IsDeath=true` at the fade. | 1 at fade onset | 1 |

For the solo death, `OnDying` ran at 34,190 ms and the sampled HP reached zero at 34,220 ms.
The death fade and the native `OnPlayerDeath` call both began at 37,423 ms. Both arguments
pointed to `BP_Player_C_5` and the caller's return address was RVA `0x6334993`, the same as in
the forced-death trials. The mod logged `journal PlayerDied tick=33750 character=BP_Player_C_5
level=MainGame`. A new pawn spawned about 4.4 s after the fade began. The flow stayed
`FieldAsHost`. `IsDowned` was briefly true at about 174 HP on a preceding hit, and false in the
zero-HP samples. `KetsugiFunctionBase:OnDying` and `OnDeath` each appeared twice on the final
death path, so neither is a once-per-death signal.

### Solo fall

In the same game, we activated `St07_Duomo_GameBP.BP_CheckPoint1` in the Cathedral of Sacred
Blood and placed the living pawn just beyond the platform using `Actor:K2_SetActorLocation`.
Gravity took the pawn from about 587 HP to a fall death with no NPC present. The game called
the native implementation of `/Script/Extensions.CharacterHelper:RequestTryExecuteDeath`
(RVA `0x617DEE0`), then `DeathComponent:Multicast_MigrationToDeath` through `ProcessEvent`.
Within 2 ms of the request, the fade began and the native `OnPlayerDeath` ran once, again from
RVA `0x6334993` with the same dying pawn in both arguments. The next sample had zero HP,
`IsDeath=true` and `IsDying=false`. There was no sampled dying interval. The mod logged one
`PlayerDied` for `BP_Player_C_7`, followed by a new pawn at the Mistle.

**Status:** verified for forced death, natural combat and fall deaths, and a successful NPC
revive on Steam Offline. The native death call marks final death across the observed paths.

## The progress flags: setters and loads

The game instance's `UGameProgressFlagTable` (`AppGameInstance+0x160`) holds the progress flags:
`ValMap` (`TMap<FString, int32>`, `+0x38`), `BoolMap` (`TMap<FString, bool>`, `+0x88`) and
`TempBoolMap` (`+0xD8`); each element is `0x20` bytes, the value at `+0x10`. The mod keeps a copy
of the two maps and reports each flag that changes (`cv/flag_copy.h`, `cv/progress.cc`, #6).
Measured on Steam 1.53.93354 (2026-12-24) in the test saves at the Underground Entrance Mistle,
first in the exe, then with Frida (hooks on the eight setters below, and the whole table compared
with a copy every second), then with the mod's journal.

**The setters.** Every `AppSaveManager` setter ends in one of the table's own:

| Setter | Implementation | Calls |
|---|---|---|
| the table's bool setter `(table, const FString&, bool)` | `0x6E31B60` | from `SetGameProgress` (`0x6D501B6`), a load (`0x6D28328`, `0x6D2858D`), the entitlement flags (`0x6C23C3D`) |
| the table's int setter | `0x6E31F20` | from `SetGameProgressInt`, a load (`0x6D2847C`) |
| the table's temp setter | `0x6E32D20` | from `SetGameTempProgress`, and the bool setter while the byte at `table+0x129` is set (the write goes to `TempBoolMap`) |
| `AppSaveManager:SetGameProgress` | `0x6D4FF40` | the game's logic |
| `AppSaveManager:SetGameProgressInt` | `0x6D50700` | the game's logic |
| `ScenarioActor:SetProgressFlag` | `0x6FE5D90` | calls `ScenarioManager:SetProgressFlag` (`0x7086090`), which calls `SetGameProgress`'s implementation |

So the mod hooks `SetGameProgress` and `SetGameProgressInt` only (their thunk patterns are in
"Hooking a native function"; `SetGameTempProgress`'s thunk has `SetGameProgress`'s bytes at the
same offset, `0x480` bytes on, so its pattern is searched only inside its own thunk).

*   **Every write ran on the game thread**, the engine tick's.
*   **Resting at a Mistle:** 60 `Boss_…` writes through `SetGameProgress` from one caller
    (`0x6D3B8D0`), each with the value the flag held. The temp byte was never set.
*   **A save loaded** (Continue, or Load of another slot), in one burst of about 30 ms: the same
    60 `Boss_` writes (before the save's flags are in the table), then the save copied in
    **through the table's own setters, not the UFunctions** (30 int and 1,951 bool writes), then
    59 entitlement flags (`DLC_Pack…`, `BNF_…`), also through the table's setter. About 4 s later
    the game writes item flags (`WAF_`, `JAF_`, `IAF_`) through `SetGameProgress`, all unchanged,
    among them two with an empty symbol.
*   **A symbol the table lacks adds nothing:** `SetGameProgress("CVAP_Test_NewKey", true)` through
    `ProcessEvent` left `BoolMap` at 1,950 entries and `TempBoolMap` empty. The empty symbols at a
    load are writes of this kind (the mod counts them "unknown", and a pass finds nothing).
*   **The return to the title:** nothing writes the table, which keeps the last save's flags. The
    engine ticks at the title after a return (about 60 a second), as at a start ("Game thread at
    the cold title").
*   **A new game:** the table is cleared with no setter when character creation opens: 13 bools
    from 1 to 0, `CountedVoiceNum` from 15 to 0, and `ValMap`'s key `None` removed (29 entries
    left).
*   Comparing the whole table every second through loads and rests, the only changes no hook saw
    were a load's (the save copied in, the entitlement flags) and the new game's clearing.

**Loads: the flow.** The game instance's `FlowManager` (`AppFlowManager`) keeps where the game is
as a reflected `FName`, `CurrentFlowState`, and the move in progress as `ActiveTransition` (an
`AppFlowTransition` object named for it, null when there is none); the mod reads both once a tick
(`cv/flow.cc`):

| What | Flow states | Transition |
|---|---|---|
| In the world | `FieldAsHost` | none |
| The return to the title (pause menu, Quit Game) | `FieldAsHost` → `None` → `Title` | `ToTitle_FromFieldAsHost_ViaQuitGameNormaly` |
| Continue or Load | `Title` → `None` → `FieldAsHost` | `ToFieldAsHost_FromTitle_ViaDecidedSavedataToLoad` |
| A new game | `Title` → `AvatarCreation` | none seen |
| A death and respawn | `FieldAsHost` throughout ("Detecting the player's death") | none |

The load's transition began in the tick the save was copied in (seen within 11 ms, polled every
50 ms), and `FieldAsHost` came about 1.5 s later, after the entitlement flags. So the journal
takes its copy of the table without reporting when the game enters `FieldAsHost` from `Title`
(which covers a start's Continue: the mod's first tick comes before the load, #102), or from a
load already under way when the mod first saw the flow (a hot reload during a load), or after a hot
reload;
it drops the copy at the title and at character creation, and compares and reports when the game
settles in the world after any other transition.

**The mod's journal** (`cv/progress.cc`, 2026-12-24, the same save; the log's `journal` lines and
the `flags` command):

*   Continue gave `SaveLoaded via=ToFieldAsHost_FromTitle_ViaDecidedSavedataToLoad`; the load's
    60 `Boss_` writes were counted as outside the world (the copy not yet taken), and the item
    flags 3 s later as `FlagWritesUnchanged count=6` and `count=3`. The copy held 1,950 flags and
    30 values, as the table. In a later load of the same save the `flags` command counted 14
    writes after the copy was taken: 9 unchanged and 5 of symbols the table lacks (added nothing;
    the passes they started found no change).
*   Resting at the Mistle gave one line, `FlagWritesUnchanged count=60 setter=SetGameProgress`, and
    no `FlagSet`.
*   `SetGameProgress("Boss_St17", true)` through `ProcessEvent` (the flag held 0) gave `FlagSet
    name=Boss_St17 map=BoolMap old=0 new=1 setter=SetGameProgress`; 7 s later the table's own bool
    setter called with `false` (no hook sees it) gave `old=1 new=0 setter=none` 3.4 s after the
    write, from the pass every 5 s.
*   Quit Game gave `SaveUnloaded via=ToTitle_FromFieldAsHost_ViaQuitGameNormaly`; Continue again
    `SaveLoaded` and no `FlagSet`; New from the title `NewGame` and no `FlagSet` (the copy had been
    dropped at the title, and the clearing wasn't reported).
*   The `progress` suite rewrites a bool flag and a value with what they hold, 1,000 times each
    through `SetGameProgress` and `SetGameProgressInt`, in batches of 500 a tick: each batch was
    one `FlagWritesUnchanged count=500` with its setter, and no `FlagSet`.
*   The longest key (a Frida read of the table, the same save): `BoolMap`'s is 44 characters
    (`IAF_BloodCrystal_CrystalNormal_DLC1_Support1`, and its DLC2 and DLC3 twins), `ValMap`'s 24
    (`WeaponShop_CheckProgress`); `TempBoolMap` was empty. The journal keeps 96 characters of a
    symbol (`cv::FlagJournal::kSymbolChars`) and leaves a longer one to a pass.

In the #7 playthrough the coin, dagger and first Awake MJ018 each changed an article flag
through `SetGameProgress` in the gain tick ([pickups.md](pickups.md#journal-run)). A second
placement of Awake MJ018 wrote the same flag through the setter and left it unchanged. The
periodic pass was not the source of the three changes.

### The flag journal's cost

Measured with `perf` in the same session, after a hot reload, standing still for 30 s:

*   **The hooks' observer** (the symbol copied into a fixed buffer under a lock): over the suite's
    500 writes, mean 159 ns, worst 4.5 us; in a later run over its 1,000 writes per setter,
    `SetGameProgress` a mean of 95 ns (worst 6.2 us) and `SetGameProgressInt` 109 ns (worst 700 ns),
    both judged by the `performance` suite.
*   **A pass over the whole table** (1,950 flags and 30 values, each key compared in place): one
    pass every 5 s, 4 steps of 512 slots in one tick, the longest step 108 us, the tick 368 us.
*   **A step of the writes job** (500 writes compared through the copy's index, the `progress`
    suite's batches; a step may compare 512): at most 503 to 563 us in four runs of the suites, at
    most 1.1 ms in the fifth. `perf` keeps one longest step for all the mod's jobs, and in each run
    it was the `performance` suite's own bulk step, so no step of `progress: writes` or `progress:
    pass` took longer; the writes job's own time wasn't measured apart.
*   **The mod's tick work** (the flow read, the journal's tick and the queue): mean 6.2 us, worst
    378 us (a pass's tick), against 1.3 us before #6; frames a mean of 16.7 ms, worst 17.9 ms.
*   **The first tick:** 31.2 ms after a hot reload (three hooks now; installing them took 8.9 ms
    after a start).

**Status:** verified (live, as above; the in-game suites passed 11 of 11 after a reload, twice).
Not measured: an item picked up (a walk from the Underground Entrance Mistle found none before a
dead end; #7 measures a real pickup), a boss beaten or any other change the game makes in play (the
changes above were made through `ProcessEvent` and the table's setter; #7 measures those), the
world entered from character creation, travel between areas, and whether `TempBoolMap` is ever
used (the temp byte stayed 0).

## Positions and approach points

The development commands `position`, `nearest` and `goto` (#134) read and set the player's
location through `Actor:K2_GetActorLocation`, `K2_GetActorRotation` and `K2_SetActorLocation`
(`bSweep` false, `bTeleport` true). This section collects the evidence they rest on, including the
first in-game window (Steam 1.53.93354, 2026-12-28): a disposable copy of the #9 fresh save, Offline,
with no AP configuration.

*   **The live world isn't the census's.** Earlier Frida snapshots (#75, 2026-12-25) read the 38
    Ruined City Underground placements at their census x and y, but 40,000 units higher. The census
    has the Coin `FieldTrigger_Item_C11_12` at `(-15898.6, -3923.0, -1695.6)` and the live game had
    it at `(-15898.6, -3923.0, 38304.4)`. The first chest `BP_ItemBox2_1139` was at z −1,713 in the
    census and 38,287 live, and Oliver's `BP_BossArea_St02` at 780.2 and 40,780.2. The mod's own
    `nearest` and `goto` read the same anchors in the window: the Coin at
    `(-15898.6, -3923.0, 38304.4)`, the chest at `(-18204.0, -8727.0, 38287.0)` and Oliver's area
    at `(-15260.0, -10180.0, 40780.2)`. So an approach point is an offset from its anchor actor's
    location as the loaded world has it, never an absolute coordinate. The temporary #103 fixture
    took absolute coordinates and `K2_TeleportTo`, and it did not reach the Coin.
*   **Where the points come from.** #9, #69, #75 and the boss study moved the player with
    `K2_SetActorLocation` and no sweep. The #75 route stood the player 87 units above each ground
    item it took, and #69's chest probe stood the player at `(+99, 0, +103)` from the first chest.
    These are the offsets of `coin` and `heavy-axe-chest`. Oliver's arena trigger was 640 units
    west of the arena's location, and the player fought him further west still, so no offset
    outside the mist wall is known. #119 is studying the arena's entry: that an overlap with
    `BossArea_ActivateVolume_2` activates it before the wall is reached is a hypothesis (no write
    to `bIsActiveBossArea` has been traced), and its coordinates are in the level's frame, with no
    verified world point. `oliver-outside`'s offset came from a floor sweep instead (below).
*   **`coin` and `heavy-axe-chest` are verified.** The fresh save loads in the prologue's dream
    area (`BP_Player_Tutorial_C_0`), where `nearest` finds nothing and `goto` refuses ("wait for the
    prologue to end"). At the title, every command refuses ("load an offline save first"). One
    checkpoint spawn, the development `teleport 1 0` (Underground Entrance Mistle, as #113 used it),
    reached the field as `BP_Player_C_0`. With the build at 112ea27, the three points were refused
    as unverified or without an offset, and each refusal found and located its anchor. With the two
    points marked verified (a local change, the same as this commit's):
    *   `goto coin` moved the player once to `(-15898.6, -3923.0, 38391.4)`, the destination it
        asked for, with the Coin untouched before and after. It was still there 3 seconds later,
        with the game's generic Pick Up prompt and no walk needed. One press of the interact key
        then took the Coin the vanilla way (no AP configuration): Antique Coin ×1, and the mod's
        journal logged the pickup, the item, its flag and `LocationTaken` with a persistent hold.
        That is the game's own pickup after the move, not something `goto` did.
    *   `goto heavy-axe-chest` moved the player once to `(-18105.0, -8727.0, 38390.0)`, again the
        destination asked for, with the chest untouched before and after. The game showed its
        generic Open prompt. The chest was not opened, and it still read untouched after
        `task game-test`.
*   **The guards.** `goto` uses `cv::GrantReady`'s guards: a live player in a settled, unfaded
    Offline field, with no cutscene, menu or dialog. It finds the anchor by its placement key in one
    walk of the object array, moves once and reads the location back within 50 units. Before the
    move, the Coin's and the chest's state must be readable as that kind (taken or opened is fine,
    for a revisit). After it, the state must read the same. Otherwise `goto` fails with both
    locations and both readings, and it neither retries nor moves the player back. It never
    interacts with the target, spawns at a checkpoint or writes a flag. Any other point is
    calibrated with a local, uncommitted change to the table, in a disposable Offline window, and
    committed only once it has been reached with its target unchanged.
*   **Oliver's west approach (static, #134).** Read with CUE4Parse from the census's levels, in
    `St02_Underpass_Enemy`'s frame (only `BP_BossArea_St02` has a verified world point: census
    plus 40,000 z). The approach trigger `BossArea_ActivateVolume_2` spans x −17450…−14350 at full
    scale (#119: it starts at 0.7 and grows). The boss Mistle `BP_CheckPoint_Boss` is inside it,
    which is why a checkpoint spawn lands in the intro (#114). The west wall `BossWall_Block01_2`
    (a `BlockingVolume` slab with its `BP_BossWall` and `BP_MistWall`) stands at
    `(-17473, -10381, 860)`. The map's radar mesh (a picture, not collision) continues the floor
    west of that wall as a narrow ramp down, and #114's unverified route comes up from the west.
    So `oliver-outside` is anchored on that wall (the arena actor is about 2,700 game units away,
    over the 1,000-unit offset cap), at `(-500, +40)` from it. The wall's centre isn't the floor
    and the radar isn't collision, so its z was measured (below).
*   **The arena guard.** `oliver-outside` also names its arena, which `goto` must leave as found;
    the Coin and the chest name none. The anchor and the arena are found by placement key in the
    same single walk, which runs to its end so that a key naming none or two actors is refused.
    Before the move the arena must read, through `BossAreaBase`'s reflected `bIsActiveBossArea`,
    `bIsBossDefeated` and `CurrentPhase` (cv/bosses.cc), as inactive, undefeated and PrePhase1.
    After it, the arena is found again in its object-array slot (`ue::StillAt`) and must read the
    same. The start `MulticastTryStartBossBattle` leaves pending, a byte at +0x3E7 (#119), is only
    padding in the SDK, with no getter: the guard can't see it.
*   **The first walk (2026-12-28, at 98c7321) stopped short of the ramp.** A disposable copy of
    the #9 all-items save, Offline, no AP configuration. At Mistle 2 the player stood at
    `(-27876.3, -8335.2, 37341.8)`, and the refusal read the west wall at
    `(-17473.0, -10381.0, 40860.0)` (census plus 40,000 z, so the walls share the arena's frame),
    the player at offset `(-10403.3, 2045.8, -3518.2)`, the arena inactive, undefeated, phase 0.
    The walked route: east and north-east to `(-24806, -10368, 38082)`, north along x ≈ −24,900
    past the opened chest `BP_ItemBox7_4718` (it blocks the way straight north; step north-east
    round it), through a pull door near `(-24640, -8220, 37965)` and up the corridor north. At
    `(-24449, -5076, 37963)` a Lost attacked from the left, out of sight, before the push door
    ahead, and killed the character (845 HP to 0 within a few seconds). The arena read the
    same there and after the respawn, which was at Mistle 2 as a new `BP_Player_C_1`. So walking
    alone didn't get past that corridor on this save; the point was then measured without walking
    (below).
*   **Walking by readings, not by keys.** A replayed key sequence didn't repeat the walk: the
    camera, which the movement keys follow, differs from load to load. `position`'s yaw is the
    character's own (`K2_GetActorRotation` on the pawn), and the character faces where it walks.
    So the route is walked by tapping a key for about 300 ms, reading `position` to get that key's
    world heading from the XY change, then holding it for at most 1.5 s per reading toward the
    next point. A 1.5 s hold covered about 720 units, including the drift after release. That way
    the second walk (2026-12-28) reached the corridor and the same pull door, and the Lost engaged
    at `(-24554, -5450)`.
*   **`oliver-outside` is verified (the floor window, 2026-12-28).** Same fixture, Offline, no AP
    configuration, with a temporary, uncommitted probe in the build. It called the pawn's
    `CharacterMovementComponent:K2_ComputeFloorDist` (reflected; capsule radius 55, half height 80,
    sweep 1,000). The standing centre a sweep predicts is its start z minus `FloorDist`; the impact
    z is the floor, not the centre.
    *   The control, from 300 above the character standing at Mistle 2, predicted a centre 2.15
        below the actual z: UE's floor gap (1.9 to 2.4), so the prediction holds.
    *   From 400 above the wall's z, at `(-400, -500, -600; +40)` from the wall, each sweep hit
        walkable floor (normal z 0.99), none started inside geometry, and the centres stood 40, 62
        and 79 below the wall's z: a gentle slope down to the west at the wall's level, with no
        lower floor in reach.
    *   So the offset is `(-500, 40, -59.8)`: the centre plus the 2.15 gap. With it in the table,
        one `goto oliver-outside` moved the character from Mistle 2 to
        `(-17973.0, -10341.0, 40800.2)`, the destination asked for. The arena read inactive,
        undefeated, phase 0 before, right after and 10 seconds after, the character in the same
        place, standing beside the wall at full HP with no enemy or boss UI on screen.
    *   Limits: one window on one save, standing still. Not tested: walking from there to the
        wall, entering the fog, whether the pending start (+0x3E7) is set by the move, other
        saves or story states, and a Lost or other enemy reaching that spot later.
*   **State in `nearest`.** A ground item is taken when its hold record (`HoldStateFlagName`) or
    `bGetItem` is true. A chest is opened when its hold record is true or `ChestState` is Opened.
    The state is "unavailable" when the actor has no hold component or the declarations aren't
    resolved, which says nothing about the check. `HoldStateComponent:GetBooldata` gives false
    for a record never written, so such a record reads as untouched.
*   **A taken ground item's actor is gone.** After the Coin was taken, `nearest` no longer listed
    `FieldTrigger_Item_C11_12`: the game removes the actor on pickup. A later `goto coin` in that
    field would therefore fail with "is not loaded here". A missing anchor is unavailable, like a
    missing hold component: it is not proof that the item was collected, since an unloaded level
    or a wrong key reads the same. The revisit case only holds for a target whose actor stays,
    such as an opened chest.
*   **Cost.** The title's first tick, cold, took 53.3 ms: over the 50 ms first-tick target. The
    reloads' first ticks stayed under it: 41.2 ms (prologue), and 45.7 and 47.0 ms in the
    Underground. No tick carried queue work over. The one step over the 2 ms per-tick scheduling
    threshold was the character-save hook installation at each load (4.6 ms at the title, 3.7 and
    3.9 ms on the reloads), inside the 10 ms step cap. Between loads, the worst ticks (35.7 to
    49.5 ms) were the dev commands' own object walks (`nearest` and `goto`'s anchor search), and
    during `task game-test` (212.7 ms) the engine suites' walks: both allowed by the performance
    standard.
*   **The in-game suites.** In the prologue, `task game-test` passed 15 of 16: the bosses suite
    skipped, with no arena loaded. Standing at the chest in the Underground, it passed 16 of 16.
*   **Player protection is held.** `CharacterHelper:IsInvincible` and
    `OnAnimNotifyStateInvincible(Begin/End)` exist (Dumper-7 SDK), but it is not known whether
    Begin and End count, nest or clear a dodge's or a cutscene's own invincibility. `IsInvincible`
    can't tell whose state it is. Until that is known, `godmode` isn't built. An HP refill
    (`CharacterHelper:SetHealth`) would only be a refill, and it would be named as one; a refill
    after a hit can't undo a lethal one. Statically, `IsInvincible` is a virtual call on the
    character with no flag or owner to read, and Begin/End go through a dispatcher whose target
    static reading doesn't resolve. `AppApplyDamage`'s native body asks `ShouldTakeDamage` for the
    damaged actor and skips the damage when it says no; a forced death, direct `SetHealth` writes
    and falls don't pass there.
*   **The Lost's hits pass that gate (#134 P1, read-only).** A Frida trace hooked `AppApplyDamage`'s
    body (0x14040CA10) and `ShouldTakeDamage` (0x140435C50), reading only each call's own target,
    caller and result. During the second walk's encounter (HP from 845 to 0, then the death the
    mod's journal recorded), it saw 14 `AppApplyDamage` calls in 18.7 s, all on `BP_Player_C_0`,
    the same object each time. They came from the native caller at 0x145DC99B0, and each was
    paired with a `ShouldTakeDamage` call from inside `AppApplyDamage` that returned true. No
    `CharacterHelper` HP writer was called. The trace removed its hooks and the bytes read as
    before. The calls aren't matched one to one with the HUD's HP drops (screenshots were sparse,
    and a combo may make several calls). This shows neither that refusing there prevents the hit
    nor that no other path lowers HP.

**Status:** partial (`coin`, `heavy-axe-chest` and `oliver-outside` verified in the game on Steam,
the last by a floor sweep and one guarded move; the fog entry from there and protection open).

## Network mode and sessions

What the mod reads to keep Archipelago's effects to a solo Offline game (#117, docs/scope.md,
"Multiplayer"). From the Dumper-7 SDK of Steam 1.53.93354 (`Extensions`); **status: partial**:
the four readings checked in the live game in Offline only (below, "Live, 2026-12-28"); Online,
rescue and co-op values not observed.

*   **Network mode**: `AppOnlineWrapper:BPIsOnlineMode(WorldContextObject)`, static, `bool`. The
    mod's `online` group (`cv/flow.cc`, `cv::IsOffline`), which the grants, the character binding
    and the check recovery already used. Grants, which require it false, ran on Steam in Offline
    saves (research/granting.md), so it read false there; it wasn't read in Online mode. The
    title sets the mode with `TitleMenuUIComponent:SetSelectedAppNetworkMode(EAppNetworkMode)`
    (`Online = 0`, `Offline = 1`), then `RequestAppNetworkModeDecision` ("Boot path").
*   **Rescue and co-op**: `AppSessionManager:GetRescueSignalState(WorldContextObject)`, static,
    returns `ERescueSignalState` (`uint8`): `Idle = 0`, `SendingRescueSignal = 1`,
    `ReceivingRescueSignal = 2`, `CooperativeMode = 3`, `EndOfCooperativeMode = 4`, `_MAX = 5`.
    `AppSessionManager` derives from `AppOnlineWrapper`; the instance's `SessionManager` is a
    weak pointer.
*   **Other players**: `AppOnlineWrapper:IsOnlineMultiplay(WorldContextObject)` (`bool`) and
    `GetOnlineOtherPlayerNum(WorldContextObject)` (`int32`), both static.
*   Not used, listed for the refusals still to do: `AppSessionManager:IsSendRescueSignal`,
    `IsReceiveRescueSignal`, `IsSearchingSessions`, `IsCreateSession`,
    `IsSessionOperationProhibition` and `SetIsSessionOperationProhibition`; `AppOnlineWrapper`'s
    latent `FindAndJoinOnlineSessionsLatent`, `JoinOnlineSessionLatent`,
    `CreateOnlineSessionLatent` and `OpenOnlineSessionLatent`. The mod calls none of the setters
    or latent actions: it must never start matchmaking or a rescue.

**Blueprint callers** (static, Steam 1.53.93354, 2026-12-29: `tools/story_audit.py`'s pak and
Kismet readers run with the callees below instead of its progress list, on the effective paks;
82074 packages, 22 candidates, 578 functions decoded, 53 calls, no gaps or unconfirmed offsets).
Callees: `AppOnlineWrapper`'s `BPIsOnlineMode`, `BPSetOnlineMode`, `IsOnlineMultiplay`,
`GetOnlineOtherPlayerNum`, `ShowInviteUI`, `IsOnlineModeAndSessionNotBusy`, `IsOnlineSessionBusy`
and its find, join, create and open latents; `AppSessionManager`'s `GetRescueSignalState`,
`IsSendRescueSignal`, `IsReceiveRescueSignal`, `IsSessionOperationProhibition`,
`SetIsSessionOperationProhibition`, `OpenOnlineSession`, `IsSearchingSessions` and
`SetIsSearchingSessions`; `TitleMenuUIComponent`'s `SetSelectedAppNetworkMode`,
`RequestAppNetworkModeDecision` and `ResetAppNetworkMode`; and
`BlockWhileOnlineSessionClientChangesToOnlineMode`.

*   `BPSetOnlineMode` has no Blueprint caller. `SetSelectedAppNetworkMode` and
    `RequestAppNetworkModeDecision` are called only by `WDT_TitleTopMenu_C:DecideMenu`;
    `ResetAppNetworkMode` by `WDT_TitleTopMenu` and `WDT_TitleIdleMenu`.
*   The field menu's co-op page, `WDT_MatchingMenuPage_C`, reads `BPIsOnlineMode`,
    `IsSessionOperationProhibition`, `IsOnlineMultiplay`, the rescue state and
    `IsSearchingSessions` in `UpdateMenu`, and calls `ShowInviteUI`;
    `WDT_FieldMenu_C:UpdateOnlineMenuDisplay` reads `BPIsOnlineMode`. The find, join and create
    latents are called only by `App_GameInstance_C`. The hideout's level Blueprint sets
    `SetIsSessionOperationProhibition` true and false. `WDT_TitleBG_C` runs
    `BlockWhileOnlineSessionClientChangesToOnlineMode`.

**Offline branches** (static, Steam 1.53.93354, 2026-12-30). Follow-up using the same readers on
the effective FieldMenu, MatchingMenuPage, FieldMenuUIComponent, App_GameInstance and TitleTopMenu
assets. Offsets here are in the loaded Kismet script, allowing eight bytes for object references
and twelve for names. The target scripts matched their declared sizes and top-level jump targets.

*   `WDT_FieldMenu_C:SwitchToMainMenuByEditionMain` tests the selected tag `MultiPlayMode` at
    147. It opens `MatchingMultiMenu` at 382 only when `BPIsOnlineMode` and
    `IsNotUIRestrictedMode` are both true. The false jump at 280 reaches
    `SetMenuState('Idle')` at 3635. `UpdateOnlineMenuDisplay` at 497 branches to 656 when
    Offline. On a successful `MultipleFlagInterface` cast it clears `Available` on
    `FieldMenu02_00` at 735.
*   `WDT_MatchingMenuPage_C:UpdateMenu` tests `BPIsOnlineMode` at 312. The false branch at
    327 resets the menu, disables `CooperationGuest`, `BattleGuest`, `CooperationHost` and
    `Border_InviteTrgCtrl` and exits via 491 to 2728. It bypasses the separate
    `IsSessionOperationProhibition` query at 558. These are two stock UI checks. Native
    invitations, other entry points and actual click behavior remain unverified.
*   The idle branches of `SelectCooperationHost` and `SelectCooperationGuest` each update
    session settings at 303 and call their component at 336. In `BP_FieldMenuUIComponent_C`,
    `ConnectionCooperationHost` starts `Event_CreateLobby` and `ConnectionCooperationGuest`
    calls `EventRequestSearchSession`, which leads to `Event_FindAndJoinSession`.
    `App_GameInstance_C` sets `IsSearchingSessions` true at 3084 **before** requesting the
    latent join at 3270. The continuation at 2456 clears it. Suppressing just the latent call
    risks stranding that state. Any new refusal must act before these side effects and preserve
    cancellation and disconnection.
*   `WDT_TitleTopMenu_C:DecideMenu` selects Online (0) or Offline (1) from the selected piece
    and calls `SetSelectedAppNetworkMode` at 217. Its native Steam thunk at RVA `0x90665A0`
    calls the setter through `0x9CEB90` to `0x7423550`, which stores the byte at component
    offset `0x128`. The decision body at `0x73678F0` tests that byte. Independently, the
    script compares the selected piece to `Online` again at 302. Offline jumps to opening
    `TitleMenu` at 511. Online checks availability at 358 before requesting the decision at
    473. Rewriting only the setter argument would leave the second choice unchanged.

No new hooks or session operations. Matchmaking and invitations were never attempted.

**An Archipelago character in Online mode** (portable tests only; Online is never selected in the
game for this work). With a room configured, a load whose mode reads Online attaches nothing: no
item is given and no check reported, and the ground placements and the first chest are refused
with `Archipelago: no checks in Online mode, bosses included. Quit to the title and choose
Offline.`, 93 characters like the longest reason the popup showed whole (pickups.md, "Notice
runs"; a `static_assert` keeps it no longer). The load logs once that the character isn't
connected, that a boss fight gives the vanilla reward and no check, and to quit and choose Offline.
A boss's reward can't be refused (bosses.md), and the Oliver gate (#121) closes only in a quiet
Offline field, so an Online win over Oliver gives the Sledgehammer and loses 611003: nothing
recorded in Online stays for Offline. A new game read as Online logs once that the character won't
be Archipelago's (its creation already writes no binding). A mode that can't be read refuses with
the general reason. Without a config nothing is said and the placements stay vanilla.

**Before play:** with a room configured, the title label (connection-ui.md, "Title screen
label") reads `Archipelago <version> · Choose Offline` instead of `· Mod loaded`; `ap::Configured()`
gives the configuration `ap::Start` already read, and without a config the label is as before
(portable; the no-config label wasn't run again). Seen in the game on 2026-12-29 (below).

**Configured Online warning** (#117, portable only, 2026-12-30). A load that reads Online
queues the same reason for the native field popup before any pickup is needed.
A new character without a prepared binding instead gets
`Archipelago: Online mode. Quit to the title, choose Offline and start a new game.`
The warning waits for a live player in a settled host field with a HUD indicator and no fade,
sequence, menu or dialog. It can appear in the prologue. This presentation check never authorizes
a grant. The game thread rechecks the mode on each attempt, waiting 30 ticks between retries
while the HUD is blocked. An Offline or unreadable mode retires the warning. A missing game
instance now fails the mode query. A load has at most one popup submission, even when the
first save triggers another attachment attempt. A new load or DLL reload starts fresh.

The fake in `tests/ap/delivery_test.cc` checks immediate, deferred, departed, changed-mode,
unreadable and no-config cases. `tests/ap/runtime_test.cc` checks the new-game warning and
empty carrier. A prepared Offline character keeps the regular advice even if the field first
reads Online (the test caught the wrong restart advice).
`tests/cv/session_test.cc` checks that a missing instance makes no mode query.
The warning tests failed without publication, and the instance test failed when absence was
classified as Online. No live Online trial. A popup can be replaced or missed and cannot
prevent an Online boss win. Keep all Steam trials Offline.

**Live, 2026-12-29** (#127's window on Babylon, Steam 1.53.93354, Offline, a configured room, the
dev cross stage of 6d22d65; read afterwards from that window's screenshots, `host-full.log`,
`host.log` and `game-test.log` only; the deployed hashes weren't compared here). Kept apart:

*   **The label, seen** in all seven title screenshots of the eight (3840 by 2160, each opened):
    `Archipelago 0.1.0 · Choose Offline` at Press Any Key, at the Online and Offline choice with
    Online preselected, with Offline highlighted, on the title menu, and again after the return to
    the title at Press Any Key, with Offline highlighted and on the menu (Quit Game selected). The
    eighth, the field menu after Continue, shows no label. It spans about x 66 to 423 of 1920 (the estimate
    was 436), on its own row above the footer, clear of the copyright, the client version, the
    choice, the menu and the DLC list at the lower right. The log shows the cold mount once
    (13:53:11, `replaced 0`); the logs read end before the return, so its remount there is seen
    only in the screenshots.
*   **Offline, as chosen by hand:** three `session` readings, each `online false`, `Idle (0)`,
    multiplay false, 0 other players, quiet: at the title before Continue (13:53:52), in the field
    after it (13:54:14) and before the reload (14:03:05). No line containing `Online mode` and no
    Online reason appear in the logs read.
*   **Continue, reconnect, reload:** Continue restored slot 1 and connected at 13:54:03; the
    connection dropped at 13:59:13 and reconnected at 13:59:49; the hot reload at 14:03:06
    (generation 1) restored slot 1 and connected again 0.38 s after its load line. `game-test`
    passed 15 of 16 suites, `reload` and `declarations` included; `performance` failed only on the
    first tick after the reload, 53.4 ms against its 50 ms budget, an overrun seen before in other
    windows (#89); this window has no controlled comparison, so the cause isn't attributed. 5
    session reads since the reload, mean 6.2 us, worst 9.7 us.
*   **The return and exit:** the return to the Offline title and Quit Game are seen in the
    screenshots only (no log line read covers them); the normal exit was reported by the window's
    coordinator, not read here.
*   **Not #117 evidence:** the chest, receipts, live item and Coin in the same logs are #127's.

The development command `session` prints the four real readings and their verdict;
`session-refuse 1` makes the guards refuse a session that reads quiet, with a refusal named
synthetic, after the real reading and never instead of it, so it can't let an unsafe or unknown
session through; it is off at each load of the DLL. `perf` lists one reading as `session read`.

The mod's `session` group declares the three session queries and the enum, apart from the `online`
group so that the mode query works if they fail to resolve. `cv::RequireQuietSession` reads all four
on the game thread and passes them to `cv::CheckSession`, which accepts only Offline, `Idle`, no
multiplay and no other player; any other value, one past the declared enum included, or an
unresolved group, refuses. `cv::RequireOfflineField` (the settled host field) now requires it, so
every grant and binding mutation does (`ap/`'s `RequireAttachedField`); pickup reports wait for it
on each tick; the evidence of a pickup the game already gave is kept whatever the session
(`RequireAttachedSlotForEvidence`, the provisional slot, which authorizes no effect), and reported
once quiet. A character that leaves for the title in an unsafe session detaches without the report,
its evidence kept in the host by save ID. At a stop (hot reload, exit), `ap::FinishChecks` reports a
pending check on the game thread, before it stops, only if the session reads quiet then; `ap::Stop`,
off the game thread, reports nothing, and without a game thread the evidence stays. The Archipelago
socket is the library's own and stays connected.

**Evidence** (portable only, `task test`, 2026-12-28): `tests/cv/flow_test.cc` classifies each state
from the SDK's enum, an unknown value, Online, multiplay and another player;
`tests/cv/session_test.cc` lays the flow, `AppOnlineWrapper` and `AppSessionManager` out on the fake
engine and answers their queries through a fake `ProcessEvent`: the real `RequireQuietSession` and
`RequireOfflineField` accept only the quiet host field, refuse every other state, and refuse while
the session group is unresolved, which leaves `IsOffline` working; `RequireOfflineFieldForEvidence`
holds through a busy session but not Online or at the title; each guard calls `BPIsOnlineMode` once;
the synthetic refusal refuses a quiet session, labelled, and leaves every unsafe or unresolved one
refused by its real reading, and `cv::Stop` turns it off; `tests/ap/delivery_test.cc` holds a
delivery and a rig pickup report while the session is busy, with no hold and no reconnect, and
resumes both once quiet; `tests/ap/runtime_test.cc` keeps a new character's early pickup and an
attached one's through a busy session and logs both once quiet; with a busy or unreadable session, a
return to the title and a stop and start each report nothing, another save reports nothing once
connected, and the character's return reports once; a stop in a quiet session still logs its pending
check once; a session that turns unsafe after a quiet pickup and before the stop, with no pickup job
between, reports nothing and its character's return once; a departure finished at shutdown is logged
once even if the game ticks before the stop. Each was shown red by removing the guard it covers. The
in-game `declarations` suite fails if the `session` group doesn't resolve.

**Live, 2026-12-28** (Babylon, Steam 1.53.93354, Offline, dev build of a80f4cd; one window on #109's
room B, seed 79003, with #111's bound clone; evidence in the window's local notes). Kept apart:

*   **Real quiet readings.** Twelve `session` readings, each `online false`, `Idle (0)`, multiplay
    false, 0 other players, verdict quiet: at Press Any Key before the Online/Offline choice, at
    the cold title after choosing Offline, in the field after Continue, at the title after Quit to
    Title (before and after choosing Offline again), in the field after a second Continue, after a
    hot reload, and around each step below. So `IsOnlineMultiplay` and `GetOnlineOtherPlayerNum`
    read false and 0 in Offline, as assumed. The `session` group resolved at every load (22 groups,
    0 errors) and `game-test` passed 16 of 16 suites. Idle and quiet, the mod makes no session
    reads: two 60 s windows of 3618 frames each listed none, tick work 16.0 and 15.7 us mean, no
    queue overrun.
*   **Synthetic refusal** (`session-refuse 1`, the real reading still quiet). One press on the
    Antique Coin (`goto coin`, untouched at 87 cm, the plain Pick Up prompt): the game gave its
    Coin and the mod kept the pickup evidence (`PickupEvidence`) and reported nothing (no
    `LocationChecks` for 611004 reached the server). Script then checked 611001: the server
    delivered 610000 to Vein and the mod granted nothing and recorded no hold. Over that refused
    interval (5815 frames, the work pending for only part of it): 9712 session reads, 1.67 a frame
    on average, mean 6.8 us, worst 57.5 us; 33 of them over 20 us, which is `flow.cc`'s threshold
    for a slow read, not a budget; tick work 31.9 us mean; no queue step over its budget. Immediate
    retries are kept for now.
*   **Silent refusal.** A refused report or delivery writes no log line and shows the player
    nothing; it is only visible as the absence of a report.
*   **Mixed startup after the reload.** A hot reload with the override still on sent nothing before
    the new DLL's load line. The new DLL (override off) reattached and, within its first ticks,
    sent and confirmed 611004 once, granted the AP Coin (2 Coins: the game's and the AP one) and
    the held 610000 once; the server sent one item for 611004. The first `perf` after the load
    (193 frames, 15 session reads, 2 grants, 3 steps over budget, the longest 4.1 ms in the
    character save hooks, as in `game-test`'s own reload) mixes the load, the reattachment and both
    releases, so no isolated cost of a quiet release was measured.
*   **Setup, not #117 evidence.** The room was fresh, so the clone's first connection resent its
    611000 as Archipelago's clients do and the server sent 610002 to Script once; later resends
    paid nothing.

Open (#117): Online, rescue and co-op values (never entered); the cost of a real busy session;
forcing Offline at the title, which the window chose by hand with the cursor parked aside (a lock
waits on the opening probe and the `SetSelectable` dispatch, above);
refusing rescue signals and joining with a notice before the action (with #99's menus), and a
notice for a held check; actual popup visibility and timing before combat; a native change of
the mode inside the field; with #111, a session that changes during a grant or a pickup's
interaction.

### The title's network choice: opening probe

(#117, static and portable, 2026-12-31.) Sources: Steam 1.53.93354's cooked Kismet (the story
audit's decoded `UserInterface/Title` and `Common/CommonWidget` scripts), its `calls.json`, and
`llvm-objdump` on the exe, with native functions found from UHT's `{name, exec}` registration
tables. Nothing was run in the game.

**The choice and its stock Offline path.** `WDT_TitleIdleMenu_C` (Press Any Key) and its
`OnEulaConfirm` open the choice as `TitleTopMenu` (`WDT_TitleTopMenu_C`). Its events run in this
order:

*   `OnStartOpening` resets the network mode on every visit (1247).
*   `OnOpen` starts listening at 648 and enables `Border_TopMenuCtrl` at 665. With no earlier
    choice it selects Online at 850.
*   Under the launch option `go-title-offline`, `OnOpen` selects Offline (1084) and calls
    `DecideMenu` (965). That option is global and is not used.
*   `DecideMenu` reads the selected piece (47) and compares its `Type` to `'Online'` (156, 302).
    Anything else sets mode 1 and opens `TitleMenu` (511).
*   A click (`OnMouseLeftClickMenuPiece`, 1637 to 1835) and Decide (2082) both run `DecideMenu`
    on the *selected* piece.

A mod that decides once the menu is open loses to input in the first frame. That is why the
decision prototype (82a2f95) was set aside.

**The native lock a later slice could use.** Native `UMenuBase::SetSelectedMenuPiece` (exec
`0x140b03ac0` → `0x1487c6d60`, implementation `0x14096aea0`) checks the piece as follows:

*   It returns for a null or pending-kill piece.
*   It requires an interface predicate (`0x140b71200`) and the `SelectableInterface` lookup.
*   It requires `Execute_IsSelectable` (`0x140b71400`). That is the Blueprint override through
    `ProcessEvent` (vtable `0x1f8`), else the native interface's slot `0x30`. One `IsSelectable`
    exec (`0x14869ff60`) calls the same slot.
*   Only then does it store `+0x298` (`SelectedMenuPiece`) and fire a `{MenuPiece, bIsByMouse}`
    event (`0x1487801c0`). That signature matches `OnMenuPieceSelect`, whose override sets
    `SelectedPieceType` (2028).

Keyboard navigation (`SelectNextPieceByDirection`, implementation `0x14718fa50`) tests each
candidate with the same `0x140b71400`. So an unselectable Online can't be selected by key,
hover, the menu's own `OnOpen`, or even `go-title-online`.

The shipped `WDT_TitleMenu_C:UpdateAvailableMenu` (0 to 480) disables Load and Continue this way:
`SetSelectable(false)`, `SetVisibility(3)` (hit-test invisible), alpha 0.4. `TrialRomDisplay`
(TopMenu 0 to 329) is the same lock plus `Text_Trial`'s trial text. It has no caller: none in
`calls.json`, and its name isn't in the exe. Neither the menu nor the piece's scripts reset
`Selectable`. The piece's `OnNotifyEnable` and `OnNotifyDisable` set its own visibility to 4 or
3 (926, 952).

**Why no lock yet: dispatch.** It isn't established what a `ProcessEvent` call of
`SelectableInterface:SetSelectable` on the piece reaches. Two exec tables carry the interface's
names: `0x142fcaac0` (10 entries) and `0x142fcabd8` (9). The code that registers them is
protected, so neither is attributed to a class. The 10-entry table's `SetSelectable` exec
(`0x140b7c500` → `0x1491236c0`) calls slot `0x28` of its `Context`'s own vtable. That is wrong
for a UObject `Context` if this is the interface's thunk. The 9-entry table's execs (for
example `0x140b772d0`) call `0x140eb34a0` first.

**The probe** (`cv/title_probe.cc`, development builds only, read only). The `title-probe`
command arms it at the title for at most 3600 engine ticks or 8 visits. That is ticks, not wall
time: about 60 s at the title's 60 ticks a second, longer when frames are slow. It ends earlier
when the flow leaves the title or the mod stops. While armed, each tick queues one look. A look queued
before an end finds its window gone and does nothing. Each look calls `GetUIManager`,
`GetMenu('TitleTopMenu')` and the menu's `IsMenuClosing`, `IsMenuOpen` and `IsMenuOpening`. It
shares the menu state and selected piece declarations with the inventory panel and
requires that group to resolve before arming. It classifies the first sighting of each visit:

*   **early:** opening, not open, not closing, and later open. It records the ticks between.
*   **late:** first seen open. Not a pass.
*   **unknown:** contradictory, another class, unreadable, or gone or replaced before reading
    open. Not a pass.

A closing menu starts no visit. Menus are told apart by address only: the same address on a
later visit is logged as "same address again", which is not proof of the same object.

A new address while a visit is in progress ends that visit, logged as unknown if it hadn't read
open. The same reading then begins the replacement's visit, so its first reading is its own: open
gives late, unknown gives unknown, and a later opening reading can't make it early. A
replacement is marked as one and is never a pass, whatever its first reading, because how it
appeared wasn't seen. A replacement read closing ends the visit the same way and begins none.

A visit that ends before it reads open, and a visit first read unknown, log only their number and
the reason (gone or closing, replaced at another address, another class, open and opening, or
unreadable): the menu then read may be another object, so nothing of it is queried. Only an early
or late visit's report queries the pieces, the selection and the dispatch. When the last visit
ends replaced, the window ends with it and the new menu is not sampled.

When a visit begins with the menu opening, a separate opening sample line gives both pieces as they
are then (`MenuBase:GetPieceByName`, kept only if their `Type` matches, with their `Visibility`, or
`none`). That shows whether they existed before `OnOpen`. The visit's report at open is a second
line: whether the address is the same as the previous visit's, the selected piece
(`GetSelectedMenuPiece`), and both pieces again. For dispatch, it gives
`SelectableInterface:SetSelectable`'s resolved UFunction: flags, `Func` and followed native thunk,
or unknown when its own group `title probe dispatch` doesn't resolve, which leaves every other group
working. It also lists any `SetSelectable` on the Online piece's class chain. The thunk addresses
name the exec table above.

The probe calls no selection, decision or interface function and writes nothing, so there is
nothing to restore. Release builds don't contain it; the session guards, the title label and the
Online warnings are unchanged.

**What an early result shows, and what it doesn't.** Early means the instance existed, and read
opening, for at least one engine tick before it read open. That is what a lock needs in order to
land before `OnOpen`. It is not proof that no input is handled before `OnOpen` listens: the
order of Slate's input, the Blueprint input actions and the mod's tick within a frame is
separate evidence, not given by the probe.

**Evidence:** `tests/cv/title_probe_test.cc` covers early, late, unknown, never-opened, the same
address after close, closing, the limit on an idle title with no visit, departure with a stale
queued look, re-arming, the visit cap and stop. The first 11 cases failed against a stub. Three more
cover replacements: one opening, and one first read open or unknown, whose later opening never reads
early. They also check that the opening sample comes only when a visit begins opening, never for one
first seen open, unknown or closing. Restoring the old replacement handling (its first reading
discarded) failed the two replacement cases. Turning the sample off failed the sample case and the
opening replacement. Three more cover an opening visit replaced by a closing menu, the eighth visit
replaced while opening, and a visit of another class, each ending or reading unknown with nothing
queried. Ending visits through the current visit failed three of those and the first replacement
case; querying unknown visits failed the class case; going on into the replacement after the last
visit failed the eighth-visit case. `task build` (cross-strict), the release build and clang-tidy
are clean. No live run.

**Next, on Steam with review** (no Online, no matchmaking):

*   `title-probe` at Press Any Key, then the choice: the cold title, Cancel and re-entry, and a
    return to the title.
*   The thunk addresses it prints.
*   Only with early results on each, and a dispatch target shown to adjust its `Context`, a lock
    candidate.

## Boot path

From the logo screen to the world with no input, by `ProcessEvent` calls on the game thread
(`tools/frida/boot.js`; the co-op mod's `auto_continue` found the path, `prior-art.md`):

1.  `BaseUIComponent:Close {bAborted: false, bForced: true}` on the `TitleCreditUIComponent`.
2.  On the `TitleMenuUIComponent`: `SetSelectedAppNetworkMode {InMode: Offline}`, then
    `RequestAppNetworkModeDecision`. "Press Any Key" resets the mode; deciding again after 10 s
    covers it.
3.  Once `IsEnableContinue` returns true, `BP_TitleMenuUIComponent_C:RequestContinue`, which
    loads the slot `AppSaveManager:GetContinueSlotIndex` names (the most recent save).

Calling `AppSaveManager:Load(menu, SlotId)` directly is not enough: `Load(1)` started the
new-game intro (opening movie, auto-save notice) instead of slot 1's world, without writing the
save. The Blueprint's `ContinueGame` does more around it; which save loads is chosen by
restoring a save set before starting the game.

**Status:** verified (live, Steam 1.53.93354, 2026-12-22: 32 s from launching the game to the
player character in the world, attached 5 s after the process started; the logo screen closed as
soon as it appeared).

## Evidence

The mod's log at the title screen (dev build, after a hot reload):

```text
mod  game build: Steam 1.53.93354
mod  signature GNames (FName::GetNames): match at 00000001496B6920, address 00000001442959A8
mod  signature GUObjectArray (UObjectBase::AddObject): match at 0000000149F68838, address 000000014429EC40
mod  signature UObject::ProcessEvent: match at 0000000149F35790, address 0000000149F35790
mod  check: names at 0000000003700080, 357035 of them, name 0 is "None"
mod  check: 333184 objects (room for 2097152), object 0 is /Script/CoreUObject
mod  check: vtable slot 0x3F holds 0000000140E9DFA0, which jumps to ProcessEvent
```

On the first load (when the loader starts the mod, before the engine has run) the signatures
match but the name pool is still null: `check: no names yet (the engine has not started)`.
Anything that reads names or objects must wait for the engine (#2, #4).

## Open

*   The game-thread callback at the cold title (#102) wasn't measured on the logo, auto-save
    notice and "Press Any Key" screens, nor with the mod hot-reloaded at the title.
*   The mod's own messages and standards still say the engine doesn't tick at the title, and that
    the first tick at a start is hidden behind the Continue loading screen (#104).

*   Not compared with UE4SS's own scans (patternsleuth): they find these globals on this exe, but
    by which patterns hasn't been looked at. Not needed while ours hold.
*   `AActor::ProcessEvent` overrides slot `0x3F` for actors (`0x141AF9090`, "Calling and hooking
    functions found by reflection"); it is expected to call `UObject::ProcessEvent`, so a hook on
    the body still sees every call, but that hasn't been checked.
*   A slot and an address don't identify an object across a reuse of both ("The player character
    across a death"); `FUObjectItem`'s serial number, which `FWeakObjectPtr` uses, would. Its
    offset and how the engine assigns it haven't been looked at (#61).
*   Whether leaving a level removes its actors from the object array at once, and what happens to
    the player character on a level change, hasn't been measured. Its Blueprint classes leave
    within a second of the return to the title ("Blueprint classes: when they load"); travel
    between areas wasn't tried.
*   The [#14 grant path](granting.md) used `CharacterHelper:GetItemOrWeaponOrJinkaku`.
    Item grants reached `RPCServer_GainItem` and the mod observed `ItemGained`. The
    equipment branches used separate callbacks.
