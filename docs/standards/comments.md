---
rule: Comments follow Google's Comments rules; every fact forced by the game keeps a comment with its source.
read-when: Writing a comment, a header, or a constant that comes from the game.
---

# Comments

Comments follow [Google's rules](https://google.github.io/styleguide/cppguide.html#Comments):

*   **A file** starts with its license lines (`// Copyright …` and `// SPDX-License-Identifier:
    MIT`, which cpplint checks), then, when the file holds more than one abstraction, a comment
    saying what it collects.
*   **A declaration** has a comment saying what it does and what a caller can't see in its
    signature, unless it is simple and obvious (an accessor, a trivial constructor): which thread it
    needs, what it returns when the thing is absent, what it must not be called from, who owns
    what. Example: `RunOnGameThread`'s "fn must not wait for another thread that might be waiting
    for the game thread." A class says what it is for and its threading assumptions.
*   **An implementation comment** explains the tricky, the non-obvious and the why, before the code
    it is about. Not the obvious: a comment that repeats the line below it (`// increment the
    count`) is removed.
*   **`TODO(…)`** names an issue: `// TODO(#53): …`.

This repository adds what Google leaves to each project:

*   **Facts forced by the game keep a comment with their source.** Every offset, flag value,
    vtable slot, signature and layout that comes from the game says where it was found
    (`research/engine.md`, a decompile, the co-op mod) and, if it isn't stock UE 4.18, that it
    isn't. Example: `kFunctionNative = 0xB0; // UFunction, not stock: research/engine.md`.
*   **Workarounds say what they work around**: "static rather than an anonymous namespace: the
    commands' lambdas go into std::function, whose type names end up in the DLL, and anonymous
    namespaces put a hash of the build folder in them."
*   **No history in comments** ("changed from X", "used to be"): that is git's job. No commented-out
    code.

## Why

The facts that most need a comment here are the ones nobody can rederive from the code: why slot
`0x4D`, why this flag set is the load guard. Without their source, the next build of the game
breaks them and nobody knows where to look. A comment that restates the code drifts from it and
then lies.

## Boundary test

*Does each new declaration say what it does unless that is obvious, and does each new game fact
cite where it came from?*

*   Passes:
    `constexpr int kEngineTickSlot = 0x4D; // UEngine::Tick (UAppGameEngine overrides it): research/engine.md`
*   Fails: `constexpr int kEngineTickSlot = 0x4D; // the tick slot`
*   Fails: a new `Result<Object> FindPlayer(GameThread)` with no comment saying what it returns
    when no save is loaded; `// loop over objects` above a `ForEachObject` call.
