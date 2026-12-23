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

- **Game-object access is on the game thread, and the type says so.** The functions that walk
  the object array or call into the game (`for_each_object`, `find_class`, `find_function`,
  `find_instance`, `default_object`, `call`, `dump_types`) take a `ue::GameThread` token, which
  only the task queue makes: code that has none can't call them. The handles they return are
  read on the game thread too. Dev builds also check the thread a token is used on, and stop the
  game with a log line if it is another.
- **Threads are `std::jthread`**, owned by the module that starts them, which waits on its stop
  token; the owner calls `request_stop()` and `join()` in `on_shutdown`, never leaving it to
  static destruction (that joins under the loader lock: research/libraries.md). No detached
  threads, no raw `CreateThread`.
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

- Passes: a command that calls `run_on_game_thread([&](ue::GameThread game_thread) { ... }, 30s)`
  and only calls `ue::` lookups inside it, passing `game_thread` on.
- Fails: a command handler that keeps a token from an earlier call and uses it on its own
  thread (the dev check stops the game).
- Fails: `std::thread(...).detach()`, or a thread joined only in a destructor of a global.
