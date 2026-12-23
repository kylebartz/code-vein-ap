---
rule: Every call from the game or the host into the mod enters through one boundary of thin noexcept entry functions that call the real logic and handle its failure in one place.
read-when: Adding a hook, a detour, a command, an exception handler, a thread entry or anything else the game or the host calls.
---

# Entry points

The game and the host call into the mod in a few ways: `gml_mod_init` and `gml_mod_shutdown`
(through `GML_MOD`), the command handler, hook detours (the engine tick, hooked game functions),
thread entry functions and exception handlers. Each of these is an **entry function**, and they
all go through one entry boundary (where it lives: [ARCHITECTURE.md](../ARCHITECTURE.md),
"Boundaries"):

- **Thin and `noexcept`.** An entry function calls the real logic and nothing else. The logic is
  an ordinary function that returns an error (`errors`); the entry function turns a failure into
  one log line and a fallback.
- **The fallback is safe for the game.** A hook calls the original function; a command replies
  with the error; `on_init` returns without starting what depends on the failure. No exception,
  no error value and no half-done state crosses back into the game or the host.
- **Hooks are declared, not loose globals.** A hook is one typed object that owns its target and
  original pointer, is installed through `host.hook`, and is undone on shutdown (`hot-reload`).
- **No `DllMain` that does work.** Everything starts from `on_init`.

## Why

An exception or a crash inside a detour runs on the game's thread, under the game's stack: it
takes the game down with a callstack that points into the engine. Error handling spread through
every detour gets forgotten in the one that fails. A detour that skips the original on failure
leaves the game in a state it never expected. One boundary makes "what happens when this fails
while the game calls us?" answerable for every entry at once.

## Boundary test

*Is every function the game or host can call in the diff `noexcept`, in the boundary, a call to
logic plus one failure branch, and does that branch fall back safely (call the original, reply,
return)?*

- Passes: `void tick_detour(...) noexcept { if (auto r = game_thread::on_tick(); !r) log_once(r.error()); original(...); }`
- Fails: a detour that finds a class, reads three properties and formats a log line itself.
- Fails: a detour that returns early without calling the original when a lookup fails.
- Fails: a `static` hook pointer declared beside the detour in a `cv/` file.

Enforced in part by clang-tidy's `bugprone-exception-escape` on the entry functions named in
`.clang-tidy`.
