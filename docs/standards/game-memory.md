---
rule: All reads and writes of game memory, and every reinterpret_cast, go through ue/memory.
read-when: Reading or writing anything in the game's memory, or casting an address to a pointer.
---

# Game memory

The game's memory is not ours: it can be unmapped, half-written by another thread, or laid out
differently in another build. One module, `src/ue/memory`, owns access to it:

- **Every read and write** of an address the game owns goes through it: `memory::read<T>(address)`
  and friends, not `*reinterpret_cast<T*>(address)` or a `memcpy` from a raw address.
- **Every `reinterpret_cast`** between integers, pointers and function pointers lives there or in
  the entry boundary (`entry-points`). Elsewhere code holds typed handles (`Object`, `Class`,
  `Function`) and addresses as `std::uintptr_t`.
- **It decides what is trusted.** A read the engine guarantees (a live object's class, on the game
  thread) is a plain read. A read that may hit unmapped memory (a pointer from a stale object, a
  scan of a vtable) is a guarded read that can fail, and the caller handles the failure.
- **It is an interface tests can replace**, so the engine layer runs against fake memory in unit
  tests (`testing`).
- Layout constants (offsets, sizes) stay with the code that reads them in `ue/`, each with its
  source (`comments`).

Until #40 lands, `build/build.cpp`, `ue/ue.cpp` and `ue/game_thread.cpp` each have their own
`read`; new code doesn't add another.

## Why

A raw read in the wrong place crashes the game with an access violation that names no mod frame.
Scattered casts make it impossible to see which reads are safe, to fake memory for tests, or to
add a guard in one place when a build moves something. One module makes "where can this crash?"
a question about one file.

## Boundary test

*Does the diff dereference, `memcpy` from or `reinterpret_cast` an address outside
`src/ue/memory` and the entry boundary?*

- Passes: `const Class cls = memory::read<Class>(object + kObjectClass);` in `ue/ue.cpp`.
- Fails: `auto vtable = *reinterpret_cast<const std::uintptr_t*>(engine);` in
  `ue/game_thread.cpp`.
- Fails: a `cv/` function that reads `pawn + 0x5A0` itself instead of asking `ue/` for the
  property by name.

Enforced in part by clang-tidy's `cppcoreguidelines-pro-type-reinterpret-cast` outside those
files: debt until #40 (`.clang-tidy`).
