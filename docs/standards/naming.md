---
rule: Names follow Google's Naming rules; a name is judged at the call site, the game's things keep the game's names, and one concept has one word.
read-when: Naming a function, type, variable, target or file, or renaming one.
---

# Naming

Spelling is [Google's](https://google.github.io/styleguide/cppguide.html#Naming), checked by
clang-tidy's `readability-identifier-naming` and cpplint:

| Kind | Google's spelling | Here |
|---|---|---|
| type, enum, concept, type alias | `CamelCase` | `FunctionInfo`, `GameThread` |
| function, method | `CamelCase`, accessors included | `FindClass`, `Params::Function()` |
| variable, parameter, struct member | `snake_case` | `object_count`, `parms_size` |
| class data member | `snake_case_` | `raw_` |
| constant, enumerator | `kCamelCase` | `kStallSeconds`, `Resolve::kRip32` |
| namespace | `snake_case` | `cvap::ue` |
| macro | `PROJECT_UPPER_CASE` | `CVAP_SIGNATURE` |
| file | `snake_case.cc` / `.h`, `.inc` for textual inclusion | `game_thread.cc`, `signatures.inc` |
| include guard | `<PATH>_<FILE>_H_` (cpplint) | `SRC_UE_INCLUDE_UE_UE_H_` |

Google's guide doesn't name CMake targets: a layer is `cvap_<name>`, also `cvap::<layer>`
(`cvap_ue`, `cvap::ue`), and anything else `cvap_<name>` (`cvap_options`).

Google asks for names a reader understands without context. This repository adds three rules for
what Google leaves open:

*   **The call site reads as a sentence**: `ue::FindClass(game_thread, "GameEngine")`,
    `if (Busy(object, flags)) continue;`. Types are nouns (`Image`, `Pattern`), operations verbs
    (`FindEngine`, `Scan`, `StartGameThread`); a function that answers a question may be named for
    the answer (`Ticked()`, `ClassOf(object)`), and a conversion says its direction (`ToUtf8`,
    `AsClass`).
*   **One word per concept, everywhere.** An engine object is an *object*, its class a *class*,
    the function the engine calls per frame a *tick*. `Find` searches and returns nothing (0, null,
    empty) when absent; `Read` copies from game memory; `Call` invokes a `UFunction`. Don't add
    *lookup* or *get* beside *find*, or *entity* beside *object*.
*   **The game's own names** for game things (`ProcessEvent`, `GUObjectArray`, `CharacterHelper`),
    so a reader can search for them in `research/` and the SDK. Abbreviations only where the engine
    uses them (`parms`, `cdo`); Google's rule spells out the rest.
*   **What the language looks up by name** keeps the standard library's spelling, as Google allows
    for a name like an existing C++ entity: a container handle's `begin` and `end` (range-for), its
    iterator's `value_type` and `difference_type`.

## Why

A wrong name is a bug that waits: `ObjectAt(i)` that returns a class, or `GetPlayer()` that
searches every object, misleads every caller. Mixed words for one concept make search fail: a
reader looking for every place the mod finds a class misses the one called `LookupType`.

## Boundary test

*Read the changed call sites aloud: does each one say what happens, without opening the
callee, in Google's spelling?*

*   Passes:
    `const Object pawn = ue::FindInstance(game_thread, ue::FindClass(game_thread, "BP_Player_C"));`
*   Fails: `auto p = ue::Get(ue::cls("BP_Player_C"));` (what does `Get` do? is it cheap?)
*   Fails: a new `LookupFunction` beside the existing `FindFunction`, or a `find_function`.
