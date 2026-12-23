# Agent guide

Archipelago randomizer for Code Vein: a Windows x64 client mod (`src/`) and an apworld
(`apworld/`, planned). Read README.md first; it covers building.

## Commands

`task build`, `task release`, `task deploy GAME_DIR=<install folder>`, `task fmt` and `task verify`
(README, "Development"); the tools' tasks are in `tools/README.md`. Run `task fmt` before
committing and `task verify` before pushing: it is what CI runs. Nothing in the repo runs the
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
- Review of a change against the standards: [docs/REVIEW.md](docs/REVIEW.md); run it with the
  `run-review` skill (`.agents/skills/run-review/SKILL.md`) before pushing.

## Layout

- `src/`: the client mod, `code-vein-ap.dll`. It exports the hot-reload contract (game-mod-libs) via
  `GML_MOD(on_init, on_shutdown)` in `mod.cpp`; it contains no loader of its own.
- `tools/`: Python scripts on the game's files (read-only, output under `local/`), each with a
  task; `tools/README.md` has the rules a tool follows.
- `docs/ARCHITECTURE.md`: the mod's structure today: layers and what each may use, modules,
  threads, boundaries. Update it with the change that changes them.
- `docs/standards/`: the code standards (index under "Rules" below); `docs/REVIEW.md`: how a change
  is reviewed against them.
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
- Downloads (CMake FetchContent) are pinned by a GitHub URL with their version in it and the
  archive's `URL_HASH`, game-mod-libs included (a commit's archive), as in game-mod-libs: one
  policy for both repositories. The reasons, and how Renovate keeps the hash, are in
  `.renovate/customManagers.json5`. Files copied from game-mod-libs are listed in
  `tools/shared.txt` and checked against it; change them there.

## Rules

Code standards for `src/` and CMake: [docs/standards/](docs/standards/README.md), each page with
its reason and a boundary test; the current structure: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
Open a page when its "read when" applies. A justified exception is marked
`// std-exception: <page> -- <reason>`; a `NOLINT` names its check and a reason (both checked by
`task source-checks`). Lint debt is listed in `.clang-tidy`.

| Rule | Read when | Enforced by |
|---|---|---|
| A function reads at one level, in paragraphs with one blank line between steps; every layer, type and file pays for itself ([readability](docs/standards/readability.md)) | writing or splitting a function, adding a type, file or target | review |
| Names read right at the call site; one word per concept ([naming](docs/standards/naming.md)) | naming anything, CMake targets included | review; spelling: clang-tidy |
| No comments by default; game facts cite their source ([comments](docs/standards/comments.md)) | writing a comment or a constant from the game | review |
| Tests: independent expectations, public surface, red once, never weakened ([testing](docs/standards/testing.md)) | writing or changing a test | review; `task verify` runs the tests |
| Game memory and address casts only through `base/memory` ([game-memory](docs/standards/game-memory.md)) | reading game memory, casting an address | clang-tidy; `tools/source_checks.py` (casts' NOLINT only in `src/base/`) |
| The game and host enter through thin `noexcept` functions of `base/entry`; hooks are `entry::Hook`; no `DllMain` that does work ([entry-points](docs/standards/entry-points.md)) | adding a hook, command, handler or thread entry | clang-tidy `bugprone-exception-escape` |
| Game objects on the game thread, in the types; threads are `std::jthread`, joined before unload ([threads](docs/standards/threads.md)) | touching game objects, starting a thread | `GameThread` token (compiler, dev-build thread check); banned functions (clang-tidy, `tools/source_checks.py`) |
| Errors in `Result<T>` (`std::expected`), `[[nodiscard]]`, logged once through the host ([errors](docs/standards/errors.md)) | writing a fallible function or a log line | warnings as errors; banned printf and file writes |
| Start in `on_init`, undo in `on_shutdown`; hook only through `host.hook`; reload state is plain data in `host.state<T>()` ([hot-reload](docs/standards/hot-reload.md)) | adding a hook, thread, handler, socket or global state | `static_assert` in `host.state`; live check after a reload |
| A layer uses only the layers ARCHITECTURE.md allows | adding an include across folders | CMake targets per layer |
| Formatting | always | clang-format, gersemi, ruff, alejandra (`task fmt`, `task verify`) |
| Build-specific code and every signature live in `build/`; signatures, not raw offsets | finding code or data in the exe | `task sigscan`; [research notes](docs/tracking.md#research-notes) |
| Engine layouts are checked against the live game, not stock UE 4.18 source | adding an offset or layout | in-game tests (#42); [comments](docs/standards/comments.md) (source cited) |
| No game files or anything made from them in git; no one developer's setup (README, "Repository rules") | adding files, paths or tooling | `.gitignore` (`local/`); review |
