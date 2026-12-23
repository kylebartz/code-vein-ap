---
rule: No comments by default; a header comment summarises the body and the contract a caller can't see, and every fact forced by the game keeps a comment with its source.
read-when: Writing a comment, a header, or a constant that comes from the game.
---

# Comments

The code says what it does; a comment says what the code can't.

- **None by default.** A comment that repeats the line below it (`// increment the count`) is
  removed. If a line needs one to be understood, rename or restructure first (readability,
  naming).
- **Header docs** (the comment before a declaration in a `.hpp`) say, in a sentence or two, what
  the function gives the caller and the contract the signature can't express: which thread it
  needs, what it returns when the thing is absent, what it must not be called from, who owns
  what. Example: `run_on_game_thread`'s "fn must not wait for another thread that might be
  waiting for the game thread."
- **Facts forced by the game keep a comment with their source.** Every offset, flag value,
  vtable slot, signature and layout that comes from the game says where it was found
  (`research/engine.md`, a decompile, the co-op mod) and, if it isn't stock UE 4.18, that it
  isn't. Example: `kFunctionNative = 0xB0; // UFunction, not stock: research/engine.md`.
- **Workarounds say what they work around**: "the host waits for calls inside the hook to leave
  before freeing the trampoline, which unhooking from here would not."
- **No history in comments** ("changed from X", "used to be"): that is git's job. No commented-out
  code.
- **A file starts with one comment** saying what the file is for, if the name doesn't.

## Why

Comments that restate code drift from it and then lie. The facts that do need a comment here are
the ones nobody can rederive from the code: why slot `0x4D`, why this flag set is the load guard.
Without their source, the next build of the game breaks them and nobody knows where to look.

## Boundary test

*Does each new comment say something the code can't, and does each new game fact cite where it
came from?*

- Passes: `constexpr int kEngineTickSlot = 0x4D; // UEngine::Tick (UAppGameEngine overrides it): research/engine.md`
- Fails: `constexpr int kEngineTickSlot = 0x4D; // the tick slot`
- Fails: `// loop over objects` above a `for_each_object` call.
