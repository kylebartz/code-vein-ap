---
rule: The game's classes, fields and functions are declared once, in the cv/ module that owns them, and reached through typed accessors; no call site names a game class, member or offset.
read-when: Using a class, field or function of the game, or hooking one of its functions.
---

# Game types

The game's types are declared with `ue/declare.h`, in the `cv/` module of the system that uses
them, each member once with its name and the C++ type it is read as:

```cpp
struct GameProgressFlagTable : ue::Bind {
  explicit GameProgressFlagTable(ue::Declarations& g) : Bind(g, "GameProgressFlagTable") {}
  ue::Field<ue::TMap<ue::FString, bool>> bool_map{*this, "BoolMap"};
};
```

*   **Declared once, resolved once.** At the engine's first tick after each load of the DLL,
    `cv::OnFirstTick` resolves every module's declarations by reflection and checks each
    property's type and size and each function's signature. A declaration that doesn't resolve
    is one log line, and its module's group is refused: the module's `Find` returns
    `group.Ready()`'s error, so nothing reads through a wrong offset.
*   **Typed accessors only.** A call site reads `table.bool_map.Read(object)` or calls
    `statics.get_player_character.Call(game_thread, instance, 0)`; it holds no class name, member
    name, offset or `ue::Params`. Those, `ue::FindClass` and `ue::FindFunction` stay in `ue/` and
    the engine suites. Where an object is found from (the game instance, the player character)
    belongs to its module's handle (`cv::Player::Find`), not to each caller.
*   **A handle is for the call that found it.** The game destroys and spawns objects while it
    runs: a death replaces the player character with a new object (research/engine.md, "The
    player character across a death"), and in UE a level's actors go with the level (not yet
    checked in this game). So a module finds its object again on each game-thread call
    (`cv::Player::Find`), in O(1) from a root the mod holds (performance.md), and caches no object.
    `ue::StillAt` is only for an object that can't be found again that way, such as a hook's last
    target: it keeps the object's slot (`ue::ObjectIndex`) and gives the object while the slot
    still holds it (a new object in the same slot at the same address would pass, #61).
    Declarations and hooks are on classes and functions, which stay loaded, so they outlive any one
    object.
*   **Enums are declared too.** A field or parameter of one of the game's enums is a C++
    `enum class` with the values the module uses, and a `ue::GameEnum` beside it with the game's
    enum's name and each value's name there (`cv::CharacterDownType` in `cv/death.h`). `Resolve`
    checks the property is that enum (an `EnumProperty`, or a `ByteProperty` of it) of that size,
    and the enum once per group, one line per value that is missing or differs. Values the
    declaration leaves out (the `_MAX`s) are no error. No call site writes the number.
*   **Bind only classes that exist at the first tick:** the studio's native classes (`App*`,
    `HumanCommonBase`, `GameProgressFlagTable`, `FieldTriggerItemBase`), never a level's `_C`
    Blueprint class. `Resolve` runs once, and a level's Blueprint class isn't there yet: it loads
    seconds after the first tick and after the save, leaves at the return to the title and at any
    garbage collection, and its layout changes when the studio edits the Blueprint
    (research/engine.md, "Blueprint classes: when they load"). The item, chest and boss Blueprints
    add nothing the mod reads (#63 decided to keep them out). Data found only in a Blueprint is a
    new issue: the way in would be a bind resolved from an instance's class in a job, refused
    again once the class's slot no longer holds it, not a walk of the object array.
*   **Only what reflection names.** A field reflection doesn't name (the `Pad_` gaps of a Dumper-7
    dump) is reached through a reflected function that returns it if there is one. Otherwise it is
    an offset found by signature in `build/`, with a research note, never a constant in `cv/`.
*   **Hook the implementation.** A native function is hooked with `ue::NativeHook` on the C++
    function its exec thunk calls, found by a pattern inside the thunk (`CVAP_IMPLEMENTATION` in
    `build/`): the game's own C++ calls the implementation, not the thunk, and a thunk called from
    a Blueprint has its arguments as bytecode (research/engine.md, "Hooking a native function").
    A member function's thunk calls its implementation through the vtable: its line resolves
    `kVtable`, and the entry is read from the vtable of the bound class's default object, so bind
    the class whose implementation runs (a native subclass may override it; a Blueprint subclass
    shares its parent's). A Blueprint-overridden event's native implementation may be empty, and
    an interface function's thunk isn't covered ("Hooking a member function"). Hooks go in at the
    first tick, with the declarations they need.
*   **The inventory** is the declarations themselves: the `types` command lists them and what each
    resolved to, and `tools/sdk_diff.py --declared` compares that with a Dumper-7 SDK or a new
    build's dump. Nothing generated from the game is committed (README, "Repository rules").

## Why

A name or offset written at a call site fails only in the game, as a crash or a wrong value,
and nothing lists what the mod depends on, so a game update can't be checked before it is played.
Declared types fail at load, one line each, before anything reads through them, and the
declarations are the list. An SDK of game structs compiled in would be generated from the game's
files and would tie the mod to one build's offsets (AGENTS.md, "Decisions").

## Boundary test

*Does a changed line outside `ue/` name a game class, member or offset, or does a declaration bind a
level's `_C` class, or a `Pad_` gap without saying why?*

*   Passes: `types.statics.get_player_character.Call(game_thread, *instance, 0)` in
    `cv/player.cc`.
*   Fails: `ue::FindFunction(game_thread, "AIDataManager:OnPlayerDeath")` in a `dev/` suite (declare
    it in the module, and call it through the module, as `cv::CallDeathHookIdle` does).
*   Fails: `memory::Read<int32_t>(player.Address() + 0x5A0)` in `cv/` (a reflected field, or a
    `build/` signature with a research note).
*   Fails: a `static ue::Object player` in `cv/` kept from one command to the next (find it
    again, or keep its slot and check it with `ue::StillAt`).
*   Fails: `ue::Bind(group, "BP_FieldTriggerItem_C")` (bind `FieldTriggerItemBase`, its native
    class).
*   Fails: `ue::Field<uint8_t> down_type{*this, "DownType"}` compared with `0` at the call site
    (declare `cv::CharacterDownType` with a `ue::GameEnum`).

Enforced by review; resolving is checked in the game by the `declarations` suite
(`task game-test`).
