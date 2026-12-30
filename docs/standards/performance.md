---
rule: The mod's work on the game thread costs O(1) per call after the first tick, hooks only record and queue the rest, each hook's observer, the first tick and the queue's work per tick stay within their measured budgets, and the cost is measured in the game, not assumed.
read-when: Adding a hook, a module's Find, anything that runs on the game thread every frame or every call, work queued for the game thread, or a Frida script that runs in the game.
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
    commands that list objects (`nearest`, and `goto`'s search for its anchor: one walk each).
    The `performance` suite counts the walks (`ue::ObjectWalks`) while finding the player and the
    flags, and fails on any.
*   **Find again rather than keep.** Since finding is O(1), a module finds its object again on each
    game-thread call: that always gives the current one (a death replaces the player character,
    game-types.md). `ue::StillAt` is for an object that can't be found again from a root, such as a
    hook's argument kept for later, and it only says whether that object still exists, not which
    one is current.
*   **Hooks only record.** An observer copies what it needs (into atomics, or a plain struct it
    queues) and returns. Anything heavier, such as calling into the game, comparing the progress
    flags or granting an item, is a job queued with `ue::QueueOnGameThread`, which never runs it
    at once, even on the game thread. A hook the game calls in bursts may instead record into a
    buffer allocated beforehand and leave the queueing to the every-tick function, one job for
    the whole burst: the flag journal's observers copy each write's symbol into a fixed buffer
    (159 ns a write), and the Mistle's 60 writes are one job.
*   **Every tick is O(1).** `cv::OnEveryTick` (`ue::StartGameThread`'s every-tick function) runs on
    every tick, the first included (after the first-tick function), before the queue, and counts in
    the mod's tick work: it reads a few fields (the flow's state and transition), compares them with
    the last tick's, and queues jobs; anything that grows with the table or the objects is a job.
    With the flow read and the flag journal's tick, the tick work went from a mean of 1.3 us to 6.2
    us standing still at a Mistle (research/engine.md, "The flag journal's cost").
*   **Bulk work goes in steps.** The queue runs work in order each tick until it has used its
    budget, and carries the rest to the next tick. A job that would take longer is given as steps
    (`ue::Step::kMore` until the last), each well under the budget; after each step it goes
    behind the work queued meanwhile, so it holds up nothing. A step can't be stopped: one that
    takes longer still runs to its end, and `perf` counts it.
*   **Budgets.** A hook's observer averages at most **1 us** per call (`IsDying`'s measured 33 ns
    over 318,689 calls in 30 s at a Mistle, until #68 removed that hook); a call over 10 us counts
    as slow. A hook the game seldom calls, such as the death hook, is judged all the same: the
    `performance` suite calls it 1,000 times itself, with arguments nothing acts on
    (`cv::CallDeathHookIdle`; `cv::CallItemHookIdle`, no article, measured 20 ns). The first
    tick, which resolves every declaration and installs the hooks, takes at most **50 ms**, one hitch
    (measured 35.5 ms after a start, with 331,429 objects, and 32.3 to 33.5 ms after a hot reload
    at a Mistle, with about 501,000, seven groups and four hooks; once per load; research/engine.md,
    "The first tick, part by part"). The walk took most of that early build's time.
    With 30 groups, stopping at the last requested type took the walk down to 1.1 ms cold
    and 952.1 µs on reload in one Steam trial. Installing hooks took 38.1 and 28.8 ms
    respectively. The whole first tick took 43.8 and 33.4 ms
    ([measurements](../../research/engine.md#stopping-the-type-walk-early-89)).
    The engine already ticks at the cold title before Continue. The
    queue starts no new step once it has used **2 ms** of a tick (`ue::kTickBudget`, 12% of a
    16.7 ms frame; it always runs one step), and a step of the mod's jobs takes at most **10 ms**,
    5 times that: a longer one must be split. The commands and suites a caller waits for
    (`RunOnGameThread`) keep the budget but are not held to the 10 ms, as dev commands that list
    objects aren't held to the walks rule. The `performance` suite checks every budget on every
    `task game-test`, and queues 50 ms of bulk work in 100 steps of 0.5 ms: no tick may start a
    step of it once it has run the budget's worth, and no frame may reach 50 ms meanwhile
    (measured: about 25 ticks, at most 4 steps in one, frames at most 33.5 ms; run at once it made
    a 55.5 ms frame). The flag journal's pass over the whole table (1,950 flags) takes 512 slots
    a step, measured at 108 us at most, every 5 s. A new budget is written here with its
    measurement.
*   **Character save guards.** An unchanged, valid binding of up to 4,096 bytes has a
    **2 ms** preparation budget at the native snapshot boundary. On Steam the sync and async
    guards took 73 and 80 us for 119 bytes, and 887 and 941 us at capacity
    ([save binding measurements](../../research/save.md#character-snapshot-integration)).
    Both writers need the current library state and an authoritative read of the live carrier.
    The library can advance independently of a game-thread effect, and a game's load replaces
    its progress table. This read and comparison must finish before the native capture starts.
    The `perf` command reports these calls under `guard` with the save-specific threshold.
    The load job and game-thread binding operations use the normal queue budget. Delivery
    operations must choose a batch size that leaves room to commit the carrier within that budget.

*   **Measured in the game.** `base/timing.h` keeps the frame time (over 50 ms is a hitch), the
    mod's tick work and each `NativeHook`'s observer; the queue keeps what it ran
    (`ue::QueueSummary`: steps per tick, ticks that carried work over, the worst tick, the
    longest wait, the jobs' longest step and those over the budget); `ue::FirstTickDuration`
    keeps the load's first tick. The `perf` command replies with them since the last `perf` and
    with the first tick, and `task game-test` prints them after the suites. A change that adds
    work on the game thread says what `perf` showed before and after.
*   **Frida scripts count too.** A script's `onTick` functions run inside the game's
    `ProcessEvent`. `ue.js`'s `instances`, `findAll` and the first lookup of a class or default
    object walk every object (about 486,000 in a level): call them once, from Frida's thread or
    cached, never per tick. `onTick` logs a tick function that took longer than a frame.

## Why

Nothing else catches this. A hitch fails no unit test, the watchdog only reports a game thread
stalled for 15 s, and a walk of the object array that stops early in one save takes the whole
array in another. Kyle saw the game freeze while a Frida script polled `instances` from `onTick`
(#65); the mod's own `cv::GameInstance` walked the array twice on every call until then. Counting
the walks and timing the observers turns "it seemed fine" into a number a suite can hold. The
mod's logic will queue bulk work (items granted on reconnecting to Archipelago, the progress flags
compared after a save loads); run in one tick, it is a hitch the player sees, as the suite's bulk
job showed with the budget taken away (a 55.5 ms frame), so the queue holds a budget per tick and
long work goes in steps.

## Boundary test

*Does a changed line make the game thread do work that grows with the number of objects after
the first tick, add a hook or per-frame work without a measurement, do more than record in an
observer, or queue work that runs as one long step?*

*   Passes: `types.game_engine.game_instance.Read(ue::Engine(game_thread))` in `cv/instance.cc`.
*   Fails: `ue::FindInstance(game_thread, app_game_engine)` in a module's `Find` (keep a root and
    read fields from it).
*   Fails: a hook whose observer formats a string or calls `ue::Path` on every call (keep what is
    needed in atomics, and format when asked).
*   Fails: a job that calls into the game for every item received while offline in one step
    (one item, or a few, per step).
*   Fails: an observer that calls `ue::RunOnGameThread` (it runs at once there: queue a job with
    `ue::QueueOnGameThread`).
*   Passes: the flow read in `cv::OnEveryTick`: two fields and an `FName` compared with the last
    tick's, names read only when they changed.
*   Fails: comparing the whole progress flag table in `cv::OnEveryTick` (a job of steps, a fixed
    number of slots each).
*   Fails: `ue.instances("BP_Player_C")` inside `ue.onTick` in a Frida script (`ue.watch` and
    `ue.seen`).

Enforced by review; the walks and the budgets by the `performance` suite (`task game-test`).
