---
rule: A function reads like pseudo-code at one level of detail, and every layer, type and file pays for itself.
read-when: Writing or splitting a function, or adding a type, file or layer.
---

# Readability

A reader should be able to follow a function top to bottom without jumping elsewhere to learn
what a line does. Each line is a step at the same level: either all of them are "find the
engine, check it, start the game thread", or all of them are offsets and reads, not a mix.

- **Extract a step only when its name lets the reader stop there.** `find_engine_object()` is a
  good extraction: the name says all a caller needs. A helper whose name is `do_part_two()` or
  that the reader must open to understand the caller is worse than the inline code.
- **Short functions are not the goal.** A forty-line function that reads straight down is better
  than eight four-line functions that each need a jump. Split by level, not by length.
- **Every layer, type and file must pay for itself.** A wrapper that only forwards, an interface
  with one implementation and no test that replaces it, a file with one ten-line function: each
  costs the reader a hop. Add one when it removes more than it costs (a boundary, a test seam,
  a name for a concept the code keeps repeating).
- **One way to do a thing.** When the codebase already has a helper (`run_on_game_thread`,
  `for_each_object`), use it rather than a second, slightly different one.

## Why

The mod is read far more often than it is written, often by someone (or an agent) arriving cold
to fix a crash in a running game. Code that mixes levels makes that reader hold offsets and
intent in their head at once. Code split into many tiny pieces hides the order of operations,
which is what matters when the engine is half-loaded or a hook is half-installed.

## Boundary test

*Can each line of the changed function be read without opening another function, at the same
level as its neighbours?*

- Passes: `on_init` calls `find_engine`, `check_engine`, `start_game_thread`, each a step whose
  name is enough.
- Passes: `scan()` is one loop over bytes with no helpers: everything is at the byte level.
- Fails: a command handler that checks `ticked()`, then reads `object + 0x10` by hand, then
  formats a reply: three levels in one function.
- Fails: a new `EngineFacade` class whose methods each call one free function in `ue/`.
