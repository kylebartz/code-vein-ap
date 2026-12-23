---
rule: Names are judged at the call site; types are nouns, operations are verbs, conversions say their direction, and one concept has one word.
read-when: Naming a function, type, variable, target or file, or renaming one.
---

# Naming

A name is right when the line that uses it reads as a sentence:
`ue::find_class(game_thread, "GameEngine")`,
`if (busy(object, flags)) continue;`.

- **Types are nouns** (`Image`, `Pattern`, `FunctionInfo`). **Operations are verbs**
  (`find_engine`, `scan`, `start_game_thread`). A function that only answers a question may be
  named for the answer (`ticked()`, `class_of(object)`, `busy(...)`).
- **Conversions say their direction**: `to_utf8`, `from_rva`, `as_object`. Not `convert` or
  `utf8` alone.
- **One word per concept, everywhere.** An engine object is an *object*, its class a *class*,
  the function the engine calls per frame a *tick*. Don't mix *entity*, *actor* and *object* for
  the same thing, or *find*, *lookup* and *get* for the same operation. In this codebase: `find_`
  searches and returns nothing (0, null, empty) when absent; `read` copies from game memory;
  `call` invokes a `UFunction`.
- **Use the game's own names** for game things (`ProcessEvent`, `GUObjectArray`, `CharacterHelper`),
  so a reader can search for them in `research/` and the SDK.
- **Spelling convention** (checked by clang-tidy's `readability-identifier-naming`): the
  Google C++ Style Guide's, except that functions are `lower_case` like the standard library's
  and game-mod-libs', not `CamelCase`:

  | Kind | Style | Example |
  |---|---|---|
  | namespace | `lower_case` | `cvap::ue` |
  | type, enum, concept | `CamelCase` | `FunctionInfo` |
  | function, variable, parameter, public field | `lower_case` | `object_count`, `parms_size` |
  | private and protected data member | `lower_case_` | `raw_` |
  | constant (`constexpr`, `const` at namespace scope) | `kCamelCase` | `kStallSeconds` |
  | enumerator | `kCamelCase` | `Resolve::kRip32` |
  | macro | `CVAP_UPPER_CASE` | `CVAP_SIGNATURE` |
  | CMake target | `cvap_<name>`; a layer also as `cvap::<layer>` | `cvap_options`, `cvap_ue`, `cvap::ue` |
  | file | `lower_case.cpp` / `.hpp` | `game_thread.cpp` |

- **Abbreviations** only where the engine or the domain uses them (`parms`, `rva`, `cdo`); spell
  out the rest.

## Why

A wrong name is a bug that waits: `object_at(i)` that returns a class, or `get_player()` that
searches every object, misleads every caller. Mixed words for one concept make search fail: a
reader looking for every place the mod finds a class misses the one called `lookup_type`.

## Boundary test

*Read the changed call sites aloud: does each one say what happens, without opening the
callee?*

- Passes: `const Object pawn = ue::find_instance(game_thread, ue::find_class(game_thread, "BP_Player_C"));`
- Fails: `auto p = ue::get(ue::cls("BP_Player_C"));` (what does `get` do? is it cheap?)
- Fails: a new `lookup_function` beside the existing `find_function`.
