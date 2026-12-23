# Architecture

How the client mod (`src/`) is built **today**. The plan (the layers still to come and the
contracts between them) is in [scope.md](scope.md#internal-structure-interfaces-to-build); this
file changes with the code that changes the structure. Rules for writing the code:
[standards/](standards/README.md).

## Layers

The mod is one DLL, `code-vein-ap.dll`, made of layers. Each layer is a folder of `src/` and a
static library (`cvap::<layer>`, made by `cvap_layer` in `cmake/options.cmake`) that links only
the layers listed for it. A layer's public headers are in `src/<layer>/include/<layer>/`, included
as `"<layer>/file.hpp"`, so including a layer it may not use fails to compile. Every layer may use
the C++ standard library and Win32. On Linux and macOS, the `native` preset builds only the
layers' portable sources (for tests).

| Layer | Is | May use | Built into |
|---|---|---|---|
| `build/` | build detection, byte signatures, the engine's entry points: the one place for anything that depends on the game's build | game-mod-libs' `gml::mod` (logging) | every build |
| `ue/` | the engine layer, game-agnostic: names, objects, classes, reflection, calling a `UFunction`, the game thread, the type dump | `gml::mod` (logging, hooks) | every build |
| `dev/` | development diagnostics: the freeze watchdog and the exception log | `ue/`, `gml::mod`, dbghelp | development builds only |
| `mod.cpp` | the DLL: `on_init` and `on_shutdown`, which wire the layers together, and the development commands | everything above | every build (commands that need `dev/` are left out of releases) |

`ue/` gets the engine's addresses from `mod.cpp` (`ue::set_globals`), not from `build/` itself, so
it doesn't depend on the build layer. The layers planned next (`cv/`, `ap/`, `ui/`, `data/`) are
added here, with their edges, in the change that creates them.

Release builds (the `*-release` presets, `CODE_VEIN_AP_DEV=OFF`) leave out `dev/`, the hot-reload
host and the deliberate-failure commands (`hang`, `crash`).

## Modules

Paths under `src/`; a header `x/y.hpp` is in `src/x/include/x/`.

| File | Does |
|---|---|
| `src/mod.cpp` (target `code-vein-ap`) | `GML_MOD(on_init, on_shutdown)`; finds and checks the engine, starts the game thread and (dev) the diagnostics, registers the command handler; the commands `engine`, `classes`, `dump`, `player`, and in dev builds `hang` and `crash`; the `player` command's hook on `CharacterHelper:IsDying` |
| `build/build.hpp`, `build.cpp` | the known builds (by PE header), the main module's sections, `find_engine` (GNames, GUObjectArray, ProcessEvent by signature; the ProcessEvent and engine tick vtable slots) and `check_engine` against the live engine |
| `build/signatures.inc` | the signatures, one macro per line, read by the mod, `tools/sigscan.py` and the Frida helper |
| `build/scan.hpp`, `scan.cpp` (portable) | an image's executable sections, pattern parsing and scanning, rip-relative targets, Denuvo `jmp` stubs |
| `ue/ue.hpp`, `ue.cpp` (portable) | names (`FName` pool), the object array with the load guard, classes, paths, reflection (properties, functions, enums), `call` through `ProcessEvent` |
| `ue/game_thread.hpp`, `game_thread.cpp` | the hook on the engine object's `Tick` and the queue of work run there (`run_on_game_thread`) |
| `ue/dump.hpp`, `dump.cpp` | the type dump for `tools/sdk_diff.py` |
| `dev/diagnostics.hpp`, `diagnostics.cpp` | the watchdog (stack and minidump when the game thread stalls) and the vectored exception handler |

## Threads

| Thread | Runs | Started and stopped by |
|---|---|---|
| The host's start thread | `on_init`, `on_shutdown` | the hot-reload host (a release loader the same way) |
| The host's command thread | the command handler (`on_command`), one command at a time | the host; the handler is forgotten on unload |
| The game thread | the engine's tick; through the tick hook, the work queued by `run_on_game_thread`; detours of game functions (`IsDying`) | the game |
| The tick-hook waiter | polls the object array (read only) until the engine object exists, then hooks its `Tick` | `ue::start_game_thread` / `stop_game_thread` (joined) |
| The watchdog (dev) | checks the tick count every 500 ms; on a stall, suspends the game thread to read its stack | `dev::start_diagnostics` / `stop_diagnostics` (joined) |
| Any thread (dev) | the vectored exception handler | added and removed by the diagnostics, which wait for calls in progress |

Game objects are only read or called on the game thread, after the first tick. The one exception
is the waiter's read-only pass over the object array before the engine has ticked, to find the
engine object (no object is called). Commands that need game objects queue the work and wait.

## Boundaries

Three places where the mod meets something it doesn't control, each meant to be one place in
the code:

- **The game's build** (`build/`): build detection and every byte signature. Nothing else in
  `src/` knows which build is running. Engine layouts (offsets) are UE 4.18's, the same for every
  build, and live in `ue/` (and, for the checks, in `build.cpp`).
- **Game memory** ([standards/game-memory.md](standards/game-memory.md)): meant to go through
  `ue/memory`. Today each of `build/build.cpp`, `ue/ue.cpp`, `ue/game_thread.cpp` and
  `dev/diagnostics.cpp` reads game memory itself; #40 moves this into `ue/memory`.
- **Entry points** ([standards/entry-points.md](standards/entry-points.md)): where the game or the
  host calls the mod. Today: `on_init`, `on_shutdown` and `on_command` in `mod.cpp`; the tick
  detour in `ue/game_thread.cpp`; the `IsDying` detour in `mod.cpp`; the exception handler and
  the watchdog's thread in `dev/diagnostics.cpp`; the waiter thread in `ue/game_thread.cpp`. #40
  gathers them into one boundary.

## Dependencies

Fetched by CMake (`CMakeLists.txt`), pinned to a commit:

- [game-mod-libs](https://github.com/kylebartz/game-mod-libs): `gml::mod` (the hot-reload
  contract, the host's logging, hooks, reload state and command port) and the hot-reload host for
  development installs. Its Archipelago client (`gml::archipelago`) is built but not linked yet.
- MinHook, through game-mod-libs' host (the mod hooks only through `host.hook`).
