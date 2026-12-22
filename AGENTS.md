# Agent guide

Archipelago randomizer for Code Vein: a Windows x64 client mod (`src/`) and an apworld
(`apworld/`, planned). Read README.md first; it covers building.

## Commands

`task build`, `task release`, `task deploy GAME_DIR=<install folder>` and `task fmt` (README,
"Development"); the tools' tasks are in `tools/README.md`. Run `task fmt` before committing C++,
Nix or Python changes. Nothing in the repo runs the
game: testing a change in the game needs a Windows install of Code Vein (README, "Running a
development build").

## Conventions

- Work is tracked in GitHub issues; [docs/tracking.md](docs/tracking.md) has the conventions
  (labels, `Depends on:` lines, research note format, research status).
- Before working on a topic, read its row in the research map (`research/README.md`) and its
  note; before a feature, its part of [docs/scope.md](docs/scope.md).
- A change records what it learned or moved: the research note and its map row, the coverage
  row, the scope if a decision changed. Commit messages are in the past tense like the history
  ("Added …").

## Layout

- `src/`: the client mod, `code-vein-ap.dll`. It exports the hot-reload contract (game-mod-libs) via
  `GML_MOD(on_init, on_shutdown)` in `mod.cpp`; it contains no loader of its own.
- `tools/`: Python scripts on the game's files (read-only, output under `local/`), each with a
  task; `tools/README.md` has the rules a tool follows.
- `docs/dev-setup.md`: testing in the game: the host's command port and the named test save
  sets (the standard ones are listed there).
- `docs/tracking.md`: how work and knowledge are recorded (issues, labels, research notes and
  their status).
- `docs/coverage.md`: what the mod handles so far, per location, item and gate kind, every vanilla
  source not blocked yet, and the missable locations. Update it with the change that moves a row.
- `docs/scope.md`: what the randomizer is meant to be (checks, items, logic, the mod's systems and
  interfaces, milestones) and the decisions still open. Read it before starting a feature; update
  it when a decision changes.
- `research/`: reverse-engineering findings as text (notes, symbol names, signatures). This is
  the source of truth; disassembler databases are rebuilt from it, never the other way round.
- `Taskfile.yaml`: the common commands, thin wrappers over the CMake presets.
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
