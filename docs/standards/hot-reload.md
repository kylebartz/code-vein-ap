---
rule: The mod can be unloaded and reloaded at any moment while the game runs; everything it starts in OnInit it undoes in OnShutdown, and state that must survive lives in `host.State<T>()` as plain data.
read-when: Adding a hook, thread, handler, socket, patch or global state, or anything in OnInit and OnShutdown.
---

# Hot reload

During development the host (game-mod-libs' hot-reload) unloads the mod's DLL and loads a new one
while the game keeps running. After `OnShutdown` returns, the mod's code and globals are gone.

*   **Start in `OnInit`, stop in `OnShutdown`.** Threads are stopped *and joined*
    (`threads`). Exception handlers, callbacks and anything the game or Windows holds a pointer to
    are removed, and in-flight calls into them have left before `OnShutdown` returns.
*   **Hook only through the host** (`host.Hook`). The host removes its hooks after `OnShutdown`
    and never frees a trampoline or unmaps an old copy of the mod, so a call still inside a detour
    across a reload finishes; an unhook that fails is logged ("it stays hooked"). Anything patched
    by hand is undone in `OnShutdown`.
*   **State that must survive a reload** lives in `host.State<T>(name)`: plain, trivially copyable
    data, with no pointers into the mod's own code or globals (they change on reload). If `T`'s
    layout changes, give it a new name.
*   **Everything else starts fresh.** Globals are re-initialised on load, so `OnInit` must not
    assume they are zero from a previous run; reset what a previous generation could have left set
    (a hooked flag, a counter).
*   **Reconnect, don't keep**: sockets and file handles are opened in `OnInit` and closed in
    `OnShutdown`.
*   **No `DllMain` that does work** (`entry-points`).

Check a change that touches any of this in the live game, also after a reload (`task deploy`
again with the game running; `task host -- status` shows the generation).

## Why

A thread or handler left running after unload executes freed code: the game crashes seconds or
minutes later, far from the cause. A pointer kept in reload state points into the old DLL. A hook
patched by hand and not undone jumps into unmapped memory. These only show up after a reload, so
they are easy to miss in a test that only starts the game.

## Boundary test

*For everything the diff starts, registers or patches in `OnInit` (or later), where is it undone,
and does `OnShutdown` wait for it?*

*   Passes: `StartDiagnostics` adds a vectored handler; `StopDiagnostics` removes it and waits for
    `in_handler` to reach 0, then joins the watchdog.
*   Fails: a `std::thread` member of a global object, joined by its destructor at DLL unload.
*   Fails: `host.State<Session>("session")` where `Session` holds a `std::string` or a function
    pointer.
