---
rule: All reads and writes of game memory, and every cast between an address and a pointer, go through base/memory.
read-when: Reading or writing anything in the game's memory, or casting an address to a pointer.
---

# Game memory

The game's memory is not ours: it can be unmapped, half-written by another thread, or laid out
differently in another build. One module, `src/base/memory` (`base/memory.hpp`), owns access to
it:

- **Every read** of an address the game owns goes through it: `memory::read<T>(address)` and
  friends, not `*reinterpret_cast<T*>(address)` or a `memcpy` from a raw address. The mod doesn't
  write game memory yet; when it does, the writes go here too.
- **Every cast** between an address and a pointer (`reinterpret_cast`, an integer to a pointer)
  lives there: `memory::pointer(address)` for Win32, the host and `%p`; `memory::address(pointer)`
  back; `memory::function<Fn>(address)` to call a function. Elsewhere code holds typed handles
  (`ue::Object`, `ue::Class`, `ue::Function`, …) and addresses as `memory::Address`.
- **It decides what is trusted.** A read the engine guarantees (a live object's fields, on the
  game thread) is a trusted read, `read`, a plain read. A read that may hit unmapped memory (a
  check of addresses that may be wrong, a stack walk) is a guarded read, `try_read` or
  `checked_view`, which returns nothing on failure, and the caller handles it.
- **Tests replace it.** `memory::set_source` puts a test's fake memory in place of the process,
  so the engine layer and the scanner run against fake object arrays in unit tests (`testing`).
- Layout constants (offsets, sizes) stay with the code that reads them in `ue/` and `build/`,
  each with its source (`comments`).

## Why

A raw read in the wrong place crashes the game with an access violation that names no mod frame.
Scattered casts make it impossible to see which reads are safe, to fake memory for tests, or to
add a guard in one place when a build moves something. One module makes "where can this crash?"
a question about one file.

## Boundary test

*Does the diff dereference, `memcpy` from or cast an address outside `src/base/`?*

- Passes: `read<std::int32_t>(object.address() + kObjectFlags)` in `ue/ue.cpp`.
- Fails: `auto vtable = *reinterpret_cast<const std::uintptr_t*>(engine);` in
  `ue/game_thread.cpp` (`memory::read<Address>(engine.address())`).
- Fails: a `cv/` function that reads `pawn + 0x5A0` itself instead of asking `ue/` for the
  property by name.

Enforced by clang-tidy's `cppcoreguidelines-pro-type-reinterpret-cast` and
`performance-no-int-to-ptr`, which the marker check (`tools/markers.toml`) lets a NOLINT turn off
only in `src/base/` and in the tests' fake game memory. Whether a read is trusted or guarded is review.
