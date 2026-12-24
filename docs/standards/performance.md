---
rule: The mod's work on the game thread costs O(1) per call after the first tick, each hook's observer and the first tick stay within their measured budgets, and the cost is measured in the game, not assumed.
read-when: Adding a hook, a module's Find, anything that runs on the game thread every frame or every call, or a Frida script that runs in the game.
---

# Performance

The game waits for everything the mod does on its thread: the tick hook's work, every hook's
observer, every game-thread command. A millisecond there is a millisecond of the player's frame,
and a hook on a function the game calls ten thousand times a second multiplies its cost by ten
thousand.

*   **Discovery is O(1).** After the first tick, a module's `Find` reaches its object from a root
    the mod holds through fields and reflected getters: the engine object (`ue::Engine`, kept by
    the tick hook with its slot and given through `ue::StillAt`), its `GameInstance`,
    `GameplayStatics:GetPlayerCharacter`, a class's default object (`DefaultObject` reads it
    from the class). Nothing on the game thread walks the object array (`ForEachObject`,
    `FindClass`, `FindFunction`, `FindInstance`, `FindEngineObject`) except resolving the
    declarations at the first tick (one walk), the tick-hook waiter, the engine suites and dev
    commands that list objects. The `performance` suite
    counts the walks (`ue::ObjectWalks`) while finding the player and the flags, and fails on any.
*   **Find again rather than keep.** Since finding is O(1), a module finds its object again on each
    game-thread call: that always gives the current one (a death replaces the player character,
    game-types.md). `ue::StillAt` is for an object that can't be found again from a root, such as a
    hook's argument kept for later, and it only says whether that object still exists, not which
    one is current.
*   **Budgets.** A hook's observer averages at most **1 us** per call (`IsDying`'s measured 33 ns
    over 318,689 calls in 30 s at a Mistle); a call over 10 us counts as slow. The first tick,
    which resolves every declaration and installs the hooks, takes at most **50 ms**, one hitch
    (measured 24.5 to 27.5 ms after a start, with 331,429 objects, and 26.5 to 28 ms after a hot
    reload at a Mistle, with about 501,000; once per load). The walk of the object array is most
    of it, 48 to 69 ns per object as measured; the declarations' members took 0.2 ms. At a start
    it runs behind the Continue loading screen, so only a hot reload during play shows it. An
    observer that needs more queues the work and returns. The `performance` suite checks both
    budgets on every `task game-test`; a new budget is written here with its measurement.
*   **Measured in the game.** `base/timing.h` keeps the frame time (over 50 ms is a hitch), the
    mod's tick work and each `NativeHook`'s observer; `ue::FirstTickDuration` keeps the load's
    first tick. The `perf` command replies with the timings since the last `perf` and with the
    first tick, and `task game-test` prints them after the suites. A change
    that adds work on the game thread says what `perf` showed before and after.
*   **Frida scripts count too.** A script's `onTick` functions run inside the game's
    `ProcessEvent`. `ue.js`'s `instances`, `findAll` and the first lookup of a class or default
    object walk every object (about 486,000 in a level): call them once, from Frida's thread or
    cached, never per tick. `onTick` logs a tick function that took longer than a frame.

## Why

Nothing else catches this. A hitch fails no unit test, the watchdog only reports a game thread
stalled for 15 s, and a walk of the object array that stops early in one save takes the whole
array in another. Kyle saw the game freeze while a Frida script polled `instances` from `onTick`
(#65); the mod's own `cv::GameInstance` walked the array twice on every call until then. Counting
the walks and timing the observers turns "it seemed fine" into a number a suite can hold.

## Boundary test

*Does a changed line make the game thread do work that grows with the number of objects after
the first tick, or add a hook or per-frame work without a measurement?*

*   Passes: `types.game_engine.game_instance.Read(ue::Engine(game_thread))` in `cv/instance.cc`.
*   Fails: `ue::FindInstance(game_thread, app_game_engine)` in a module's `Find` (keep a root and
    read fields from it).
*   Fails: a hook whose observer formats a string or calls `ue::Path` on every call (keep what is
    needed in atomics, and format when asked).
*   Fails: `ue.instances("BP_Player_C")` inside `ue.onTick` in a Frida script (`ue.watch` and
    `ue.seen`).

Enforced by review; the walks and the budgets by the `performance` suite (`task game-test`).
