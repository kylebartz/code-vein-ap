---
rule: The mod can be unloaded and reloaded at any moment while the game runs; everything it starts in on_init it undoes in on_shutdown, and state that must survive lives in host.state<T>() as plain data.
read-when: Adding a hook, thread, handler, socket, patch or global state, or anything in on_init and on_shutdown.
---

# Hot reload

During development the host (game-mod-libs' hot-reload) unloads the mod's DLL and loads a new one
while the game keeps running. After `on_shutdown` returns, the mod's code and globals are gone.

- **Start in `on_init`, stop in `on_shutdown`.** Threads are stopped *and joined*
  (`threads`). Exception handlers, callbacks and anything the game or Windows holds a pointer to
  are removed, and in-flight calls into them have left before `on_shutdown` returns.
- **Hook only through the host** (`host.hook`). The host removes its hooks after `on_shutdown`,
  waiting for calls inside them to leave. Anything patched by hand is undone in `on_shutdown`.
- **State that must survive a reload** lives in `host.state<T>(name)`: plain, trivially copyable
  data, with no pointers into the mod's own code or globals (they change on reload). If `T`'s
  layout changes, give it a new name.
- **Everything else starts fresh.** Globals are re-initialised on load, so `on_init` must not
  assume they are zero from a previous run; reset what a previous generation could have left set
  (a hooked flag, a counter).
- **Reconnect, don't keep**: sockets and file handles are opened in `on_init` and closed in
  `on_shutdown`.
- **No `DllMain` that does work** (`entry-points`).

Check a change that touches any of this in the live game, also after a reload (`task deploy`
again with the game running; `task host -- status` shows the generation).

## Why

A thread or handler left running after unload executes freed code: the game crashes seconds or
minutes later, far from the cause. A pointer kept in reload state points into the old DLL. A hook
patched by hand and not undone jumps into unmapped memory. These only show up after a reload, so
they are easy to miss in a test that only starts the game.

## Boundary test

*For everything the diff starts, registers or patches in `on_init` (or later), where is it undone,
and does `on_shutdown` wait for it?*

- Passes: `start_diagnostics` adds a vectored handler; `stop_diagnostics` removes it and waits for
  `in_handler` to reach 0, then joins the watchdog.
- Fails: a `std::thread` member of a global object, joined by its destructor at DLL unload.
- Fails: `host.state<Session>("session")` where `Session` holds a `std::string` or a function
  pointer.
