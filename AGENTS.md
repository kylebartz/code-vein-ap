# Agent guide

Archipelago randomizer for Code Vein: a Windows x64 client mod (`src/`) and an apworld
(`apworld/`, planned). Read README.md first; it covers building.

## Layout

- `src/`: the client mod, `code-vein-ap.dll`. It exports the hot-reload contract (game-mod-libs) via
  `GML_MOD(on_init, on_shutdown)` in `mod.cpp`; it contains no loader of its own.
- `research/`: reverse-engineering findings as text (notes, symbol names, signatures). This is
  the source of truth; disassembler databases are rebuilt from it, never the other way round.
- `local/` (gitignored): game binary copies, Ghidra projects, generated SDKs, dumps.

## Archipelago

- The mod's Archipelago client is game-mod-libs' `gml::archipelago` (fetched by CMake; turned
  on, not yet linked or used). Read its `archipelago/SPEC.md` before writing client code:
  Part 1 is what the library enforces (save binding, which items a save has received, checks,
  rollback), Part 2 is what the mod must do. The library decides correctness; the mod decides
  everything the player sees. Don't re-implement or work around its rules here: if one doesn't
  fit Code Vein, change the library (with a reason) instead.
- `research/archipelago-client.md` is the design input that led to the library. Where it and
  the specification disagree, the specification wins.

## Decisions

- Targets: the mod must support more than one build of the game (e.g. Steam and the Microsoft
  Store/Xbox PC version: different binaries, install and save locations). Detect the build at
  run time and find code by signature; keep anything build-specific in one place. Only the
  Steam version is worked on and tested for now.
- Releases never include the hot-reload host (it opens a command port): they are built with the
  `*-release` presets (`CODE_VEIN_AP_DEV=OFF`).
- The mod stays loader-agnostic. Development uses Ultimate ASI Loader as `winmm.dll` (its
  `xinput1_3.dll` build crashes the game); how releases are packaged is not decided.

## Rules

- Never commit game binaries or anything generated from them (Dumper-7 SDK output, databases).
- Prefer byte signatures over raw offsets, so findings survive game updates.
- The game uses a modified UE 4.18: verify engine-layout assumptions against the live game
  rather than trusting stock UE 4.18 source.
- Keep this repository free of any one developer's setup: no machine names, local paths or
  personal tooling. Builds must work with plain CMake on Windows.
- The mod is reloaded while the game runs (game-mod-libs' hot-reload), so it must stay reloadable:
  - start threads in `on_init`, and stop *and wait for* them in `on_shutdown`;
  - hook only through the host (`host.hook`); undo anything patched by hand in `on_shutdown`;
  - keep state that must survive a reload in `host.state<T>()`: plain data, no pointers into the
    mod's own code or globals; reconnect sockets in `on_init` rather than keeping them.
- Log through the host (`host.info`/`host.error`), not to files of the mod's own.
- Don't add a `DllMain` that does work: everything starts from `on_init`.
