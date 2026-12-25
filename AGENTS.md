# Agent guide

The Code Vein Archipelago randomizer has a Windows x64 client mod (`src/`). An apworld
(`apworld/`) and optional PopTracker pack (`poptracker/`) are planned. Read README.md first
for build instructions.

## Commands

`task build`, `task release`, `task deploy GAME_DIR=<install folder>`, `task fmt` and `task verify`
(README, "Development"); the tools' tasks are in `tools/README.md`. Run `task fmt` before
committing and `task verify` before pushing: it is what CI runs. Nothing in the repo runs the
game: testing a change in the game needs a Windows install of Code Vein (README, "Running a
development build").

## Conventions

*   Work is tracked in GitHub issues; [docs/tracking.md](docs/tracking.md) has the conventions
    (labels, `Depends on:` lines, research note format, research status).
*   Before working on a topic, read its row in the research map (`research/README.md`) and its
    note; before a feature, its part of [docs/scope.md](docs/scope.md).
*   A change records what it learned or moved: the research note and its map row, the coverage
    row, the scope if a decision changed. Commit messages are in the past tense like the history
    ("Added …").
*   Review of a change against the standards: [docs/REVIEW.md](docs/REVIEW.md); run it with the
    `run-review` skill (`.agents/skills/run-review/SKILL.md`) before pushing.

## Layout

*   `src/`: the client mod, `code-vein-ap.dll`. It exports the hot-reload contract (game-mod-libs)
    via `GML_MOD(OnInit, OnShutdown)` in `code_vein_ap.cc`; it contains no loader of its own.
*   `tools/`: Python scripts on the game's files (read-only, output under `local/`), each with a
    task; `tools/README.md` has the rules a tool follows.
*   `docs/ARCHITECTURE.md`: the mod's structure today: layers and what each may use, modules,
    threads, boundaries. Update it with the change that changes them.
*   `docs/standards/`: the code standards (index under "Rules" below); `docs/REVIEW.md`: how a
    change is reviewed against them.
*   `checks.yaml`: every check, with its rule, its command and its configuration. `task generate`
    writes the rules table below and the standards' checks table from it and the pages; change it
    in the same commit as the configuration it describes, then run `task generate`.
*   `docs/tracking.md`: how work and knowledge are recorded (issues, labels, research notes and
    their status).
*   `docs/coverage.md`: what the mod handles so far, per location, item and gate kind, every vanilla
    source not blocked yet, and the missable locations. Update it with the change that moves a row.
*   `docs/scope.md`: what the randomizer is meant to be (checks, items, logic, the mod's systems and
    interfaces, milestones) and the decisions still open. Read it before starting a feature; update
    it when a decision changes.
*   `research/`: reverse-engineering findings as text (notes, symbol names, signatures). This is
    the source of truth; disassembler databases are rebuilt from it, never the other way round.
*   `Taskfile.yaml`: the common commands, thin wrappers over the CMake presets.
*   `local/` (gitignored): game binary copies, Ghidra projects, generated SDKs, dumps.

## Archipelago

*   The mod's Archipelago client is game-mod-libs' `gml::archipelago` (fetched by CMake; turned
    on, not yet linked or used). Read its `archipelago/SPEC.md` before writing client code:
    Part 1 is what the library enforces (save binding, which items a save has received, checks,
    rollback), Part 2 is what the mod must do. The library decides correctness; the mod decides
    everything the player sees. Don't re-implement or work around its rules here: if one doesn't
    fit Code Vein, change the library (with a reason) instead.
*   `research/archipelago-client.md` is the design input that led to the library. Where it and
    the specification disagree, the specification wins.

## Decisions

*   Targets: the mod must support more than one build of the game (e.g. Steam and the Microsoft
    Store/Xbox PC version: different binaries, install and save locations). Detect the build at
    run time and find code by signature; keep anything build-specific in one place. Only the
    Steam version is worked on and tested for now.
*   Releases never include the hot-reload host (it opens a command port): they are built with the
    `*-release` presets (`CODE_VEIN_AP_DEV=OFF`).
*   The mod stays loader-agnostic. Development uses Ultimate ASI Loader as `winmm.dll` (its
    `xinput1_3.dll` build crashes the game); the release loader is undecided.
*   Downloads (CMake FetchContent) are pinned by a GitHub URL with their version in it and the
    archive's `URL_HASH`, game-mod-libs included (a commit's archive), as in game-mod-libs: one
    policy for both repositories. The reasons, and how Renovate keeps the hash, are in
    `.renovate/customManagers.json5`. Files copied from game-mod-libs are listed in
    `tools/shared.txt` and checked against it; change them there.
*   The census extractor (`tools/census/`) is C# because CUE4Parse, the decided reader of levels
    and data tables, is a .NET library published only on NuGet: there it is pinned by an exact
    version and `packages.lock.json` (each package's SHA-512, checked in locked mode by `task
    census-build`), which Renovate's NuGet manager rewrites when it moves the version, in place
    of a GitHub archive. Only that tool needs .NET; the mod and the other tools don't.

## Rules

Code standards for `src/` and CMake: [docs/standards/](docs/standards/README.md), each page with
its reason and a boundary test; the current structure: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
Open a page when its "read when" applies. A justified exception is marked
`// std-exception: <page> -- <reason>`; a `NOLINT` names its check and a reason (both checked by
`task source-checks`). An exception that ends with an issue says `until #N`
(`// std-exception: <page> until #N -- <reason>`), and `task structure` fails once issue N is
closed; so does a debt entry in `.clang-tidy` that names a closed issue. Lint debt is listed in
`.clang-tidy`.

The table is generated (`task generate`): a row for each page, from its frontmatter, and one for
each `checks.yaml` entry with a `read-when`.

<!-- begin rules table: task generate writes it -->
| Rule | Read when | Enforced by |
|---|---|---|
| Comments follow Google's Comments rules; every fact forced by the game keeps a comment with its source ([comments](docs/standards/comments.md)) | Writing a comment, a header, or a constant that comes from the game. | review; cpplint (`task lint-cpp`) |
| Every call from the game or the host into the mod enters through one boundary of thin noexcept entry functions that call the real logic and handle its failure in one place ([entry-points](docs/standards/entry-points.md)) | Adding a hook, a detour, a command, an exception handler, a thread entry or anything else the game or the host calls. | review; clang-tidy's exception escape (`task lint-cpp`) |
| A function that can fail returns its error in its result type, marked [[nodiscard]]; errors are logged once, at the entry boundary ([errors](docs/standards/errors.md)) | Writing a function that can fail, handling a failure, or logging an error. | review; compiler warnings (`task verify`); clang-tidy's banned functions (`task lint-cpp`); banned types (`task source-checks`) |
| All reads and writes of game memory, and every cast between an address and a pointer, go through base/memory ([game-memory](docs/standards/game-memory.md)) | Reading or writing anything in the game's memory, or casting an address to a pointer. | review; casts only in base (`task lint-cpp`) |
| The game's classes, fields and functions are declared once, in the cv/ module that owns them, and reached through typed accessors; no call site names a game class, member or offset ([game-types](docs/standards/game-types.md)) | Using a class, field or function of the game, or hooking one of its functions. | review; the in-game suites (`task game-test`) |
| The mod can be unloaded and reloaded at any moment while the game runs; everything it starts in OnInit it undoes in OnShutdown, and state that must survive lives in `host.State<T>()` as plain data ([hot-reload](docs/standards/hot-reload.md)) | Adding a hook, thread, handler, socket, patch or global state, or anything in OnInit and OnShutdown. | review; the in-game suites (`task game-test`) |
| Names follow Google's Naming rules; a name is judged at the call site, the game's things keep the game's names, and one concept has one word ([naming](docs/standards/naming.md)) | Naming a function, type, variable, target or file, or renaming one. | review; clang-tidy's naming (`task lint-cpp`) |
| The mod's work on the game thread costs O(1) per call after the first tick, hooks only record and queue the rest, each hook's observer, the first tick and the queue's work per tick stay within their measured budgets, and the cost is measured in the game, not assumed ([performance](docs/standards/performance.md)) | Adding a hook, a module's Find, anything that runs on the game thread every frame or every call, work queued for the game thread, or a Frida script that runs in the game. | review; the in-game suites (`task game-test`) |
| Functions are short and focused as Google asks, read at one level of detail, in paragraphs with one blank line between steps, and every layer, type and file pays for itself ([readability](docs/standards/readability.md)) | Writing or splitting a function, or adding a type, file, target or layer. | review; clang-tidy's cognitive complexity (`task lint-cpp`) |
| Every language follows one published style guide in full (Google's for C++, Python, C#, shell and Markdown; Prettier and ESLint for JavaScript; alejandra for Nix; gersemi for CMake); the only departures are the ones listed here, each with its reason ([style](docs/standards/style.md)) | Always; a style question is answered from the language's guide, and a new departure is added here first. | review; formatting (`task fmt-check`); compiler warnings (`task verify`); clang-tidy (`task lint-cpp`); cpplint (`task lint-cpp`); pylint (`task lint-python`); shellcheck (`task lint-shell`); ESLint (`task lint-js`); markdownlint (`task lint-markdown`) |
| A test takes its expectations from an independent source, drives the public surface, is proven red once, and is never weakened to get green ([testing](docs/standards/testing.md)) | Writing or changing a test, or changing code a test covers. | review; clang-tidy's banned functions (`task lint-cpp`); the tests (`task test`); sanitizers (`task test`) |
| Code that touches game objects runs on the game thread, the types say so, and every thread the mod starts is stopped and joined before the mod unloads ([threads](docs/standards/threads.md)) | Touching game objects, starting a thread, waiting on another thread, or adding shared state. | review; clang-tidy's banned functions (`task lint-cpp`); banned types (`task source-checks`); game-thread token (`task verify`); sanitizers (`task test`) |
| each language formatted as its guide has it, at 100 columns (C++ clang-format's Google style, includes sorted with windows.h first; Python ruff, its imports grouped as Google's; JavaScript prettier; C# dotnet format; CMake gersemi; Nix alejandra) | Always; run `task fmt` before committing. | formatting (`task fmt-check`) |
| A layer uses only the layers ARCHITECTURE.md allows; each is a CMake target that links only those, with its own include folder | Adding an include across folders, or a layer. | layer targets (`task build`); review ([docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)) |
| Build-specific code and every signature live in src/build/; signatures, not raw offsets; each matches exactly once on the known builds | Finding code or data in the exe. | signatures (`task sigscan`); review ([docs/tracking.md#research-notes](docs/tracking.md#research-notes)) |
| Engine layouts, signatures, the tick hook, the game layer's declarations, its performance budgets and hot reload are checked in the live game, per build and after a reload, not against stock UE 4.18 source | Adding an offset or layout, or changing what runs in the game. | the in-game suites (`task game-test`); review ([docs/standards/comments.md](docs/standards/comments.md)) |
| No game files or anything made from them in git (local/ is ignored); no one developer's setup in the repository | Adding files, paths or tooling. | game files out of git (`task source-checks`); review ([README.md#repository-rules](README.md#repository-rules)) |
| Every CMake download is a GitHub URL with its version and the archive's URL_HASH; Renovate moves the URL and refreshes the hash | Adding or moving a download. | pinned downloads (`task build`); review ([AGENTS.md#decisions](AGENTS.md#decisions)) |
| Every NuGet package (tools/census) is an exact version checked against packages.lock.json's SHA-512, restored in locked mode by task census-build; Renovate moves the version and rewrites the lock | Adding or moving a NuGet package. | pinned NuGet packages (`task census-build`); review ([AGENTS.md#decisions](AGENTS.md#decisions)) |
<!-- end rules table -->
