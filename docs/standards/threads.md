---
rule: Code that touches game objects runs on the game thread, the types say so, and every thread the mod starts is stopped and joined before the mod unloads.
read-when: Touching game objects, starting a thread, waiting on another thread, or adding shared state.
---

# Threads

Threads in the mod (ARCHITECTURE.md, "Threads"):

- **The game thread** runs the engine's tick. The mod's tick hook runs queued work there. It is
  the only thread where reading or calling game objects is safe: the engine doesn't move or free
  them under it.
- **The host's threads** call `on_init`, `on_shutdown` and the command handler. They must not touch
  game objects directly: they queue work with `run_on_game_thread` and wait for it.
- **The mod's own threads** (the tick-hook waiter, dev diagnostics) are started in `on_init` and
  stopped and joined in `on_shutdown`.

The rules:

- **Game-object access is on the game thread, and the type says so.** A function that must run
  there takes a game-thread token that only the task queue can create (#40), so calling it from
  another thread doesn't compile. Dev builds also assert the thread.
- **Threads are `std::jthread`**, owned by the module that starts them, with a stop condition the
  owner signals and then joins. No detached threads, no raw `CreateThread`.
- **Never wait on the game thread for something that waits on it.** Work sent to the game thread
  must not block on a thread that may be waiting for the game thread (the deadlock
  `run_on_game_thread` warns about). On the game thread, run directly instead of queuing.
- **No sleeps to wait for something.** Wait on a condition variable or the stop token with a
  timeout. `Sleep` is for dev code that means to stall (the `hang` command).
- **Shared state is guarded or atomic**, and the comment on it says which mutex guards it.

## Why

Reading an object from the wrong thread while the engine loads a level caused the co-op mod's
`BitArrayIndex` assert (research/prior-art.md). A thread still running when the host frees the
mod's code crashes the game at a random later point. A deadlock with the game thread freezes the
game with nothing in the log. Each of these is cheap to prevent in the types and expensive to
find in the live game.

## Boundary test

*For each changed function that touches game objects: can it be called from a thread other than
the game thread? For each new thread: where is it joined?*

- Passes: a command that calls `run_on_game_thread([&](GameThread token) { ... })` and only
  calls `ue::` lookups inside it.
- Fails: a command handler that calls `ue::find_class` directly.
- Fails: `std::thread(...).detach()`, or a thread joined only in a destructor of a global.
