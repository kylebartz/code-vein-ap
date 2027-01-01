# Code standards

The rules for the mod's code (C++ in `src/`, and the CMake files). Every language in the
repository, scripts included, follows its published style guide ([style](style.md)); the tools
in `tools/` also follow [tools/README.md](../../tools/README.md). The index of every rule, with
where it is enforced, is in [AGENTS.md](../../AGENTS.md#rules).

A rule lives in one of two places:

*   **A check**, when a machine can hold it: a compiler warning, a clang-tidy check, a CMake target
    edge, a formatter, a script in `task verify`. A check is not argued in review.
*   **A page** here, when applying it takes judgment. Each page has frontmatter with the `rule` (one
    line) and `read-when` (when a writer should open it), then **Why** (the failure it prevents) and
    a **Boundary test**: one question a reviewer can answer from the diff, with shapes that pass and
    shapes that fail.

The pages, with the checks that hold part of each, are the rules table in
[AGENTS.md](../../AGENTS.md#rules).

## Checks

Every check has an entry in [checks.yaml](../../checks.yaml), changed in the same commit as its
configuration; this table is generated from it (`task generate`).

<!-- begin checks table: task generate writes it -->
| Check | Rule it holds | Where | Run by |
|---|---|---|---|
| Formatting | each language formatted as its guide has it, at 100 columns (C++ clang-format's Google style, includes sorted with windows.h first; Python ruff, its imports grouped as Google's; JavaScript prettier; C# dotnet format; CMake gersemi; Nix alejandra) ([style](style.md)) | `.clang-format`, `.gersemirc`, `ruff.toml`, `.prettierrc.json`, `.editorconfig`, `flake.nix` | `task fmt-check` |
| Compiler warnings | MSVC /W4 /permissive- and the extra level-4 warnings; clang and gcc -Wall -Wextra with -Wshadow, -Wold-style-cast, -Wconversion and the rest; as errors, with CMake's, in the strict, release and native presets; a dropped Result is one ([[nodiscard]]); in the mod's code, clang's -Wexit-time-destructors and -Wglobal-constructors, Google's rule for static storage ([errors](errors.md), [style](style.md)) | `cmake/options.cmake`, `CMakePresets.json`, `src/base/include/base/error.h` | `task verify` |
| clang-tidy | static analysis (bugprone, clang-analyzer, concurrency, cppcoreguidelines, google, misc, modernize, performance, portability, readability), with every disabled check's reason and the debt counted ([style](style.md)) | `.clang-tidy`, `src/dev/.clang-tidy`, `tests/.clang-tidy` | `task lint-cpp` |
| cpplint | Google's linter for its C++ guide (license lines, include guards and order, banned headers and constructs), with its obsolete C++17 header rule and misread patterns filtered ([style](style.md), [comments](comments.md)) | `CPPLINT.cfg` | `task lint-cpp` |
| pylint | the Google Python Style Guide, as Google's pylintrc checks it, at 100 columns ([style](style.md)) | `.pylintrc` | `task lint-python` |
| shellcheck | the shell scripts, as the Google Shell Style Guide asks ([style](style.md)) | `Taskfile.yaml` | `task lint-shell` |
| ESLint | ESLint's recommended rules on the Frida scripts, with what Frida and the bundle define ([style](style.md)) | `eslint.config.cjs` | `task lint-js` |
| markdownlint | the Google Markdown style guide (ATX headings, `*` lists indented 4, fenced code with its language), at 100 columns ([style](style.md)) | `.markdownlint-cli2.jsonc` | `task lint-markdown` |
| clang-tidy's naming | identifiers' case, by kind (readability-identifier-naming); it doesn't report a name used inside a macro's body (it can't rename it there), so review checks those ([naming](naming.md)) | `.clang-tidy` | `task lint-cpp` |
| clang-tidy's cognitive complexity | no function more complex than today's worst; the limit is lowered, never raised ([readability](readability.md)) | `.clang-tidy` | `task lint-cpp` |
| clang-tidy's banned functions | thread creation other than std::jthread, sleeps and file writes outside src/dev/, printf-family output; each message names the replacement (bugprone-unsafe-functions) ([threads](threads.md), [errors](errors.md), [testing](testing.md)) | `.clang-tidy`, `src/dev/.clang-tidy` | `task lint-cpp` |
| Banned types | std::thread everywhere and file streams outside src/dev/, which clang-tidy's function list can't match ([threads](threads.md), [errors](errors.md)) | `tools/source_checks.py` | `task source-checks` |
| clang-tidy's exception escape | nothing escapes a noexcept function (the entry boundary's) or GML_MOD's exports (bugprone-exception-escape) ([entry-points](entry-points.md)) | `.clang-tidy` | `task lint-cpp` |
| Casts only in base | no reinterpret_cast or integer-to-pointer cast outside src/base/ (clang-tidy everywhere; the marker check refuses their NOLINT outside src/base/ and the tests' fake memory) ([game-memory](game-memory.md)) | `.clang-tidy`, `tools/markers.toml` | `task lint-cpp` |
| Exception markers | every NOLINT and std-exception names its check or page and gives a reason (game-mod-libs' shared check, run from the fetched copy) | `tools/markers.toml` | `task source-checks` |
| Game-thread token | what walks the object array or calls into the game takes a GameThread, which only the queue makes; dev builds check the thread it is used on ([threads](threads.md)) | `src/ue/include/ue/game_thread.h` | `task verify` |
| Layer targets | A layer uses only the layers ARCHITECTURE.md allows; each is a CMake target that links only those, with its own include folder | `cmake/options.cmake`, `src/CMakeLists.txt` | `task build` |
| Signatures | Build-specific code and every signature live in src/build/; signatures, not raw offsets; each matches exactly once on the known builds | `src/build/internal/build/signatures.inc`, `tools/sigscan.py` | `task sigscan` |
| Shared data validation | the catalog has unique IDs and keys in each table, IDs in range and valid references before generation of the three consumer tables | `tools/shared_data.py`, `data/catalog.json` | `task shared-data` |
| The tests | the unit tests of every layer against fake game memory and a fake engine, and the tools' tests ([testing](testing.md)) | `tests`, `tools` | `task test` |
| Sanitizers | the unit tests under AddressSanitizer and UndefinedBehaviorSanitizer (native), ThreadSanitizer (native-tsan) and MSVC's AddressSanitizer (msvc-test) ([testing](testing.md), [threads](threads.md)) | `CMakePresets.json`, `cmake/options.cmake` | `task test` |
| The in-game suites | Engine layouts, signatures, the tick hook, the game layer's declarations, its performance budgets and hot reload are checked in the live game, per build and after a reload, not against stock UE 4.18 source ([hot-reload](hot-reload.md), [game-types](game-types.md), [performance](performance.md)) | `src/dev/game_tests.cc`, `tests/game/suites.txt`, `tools/game_test.py` | `task game-test` |
| No commands in a release | a release DLL holds no development command (the registry's help title) | `cmake/package.cmake` | `task package` |
| Reproducible DLL | no name from an anonymous namespace in a release DLL, which would carry a hash of the build folder (use static or a named namespace for anything that reaches RTTI) | `cmake/package.cmake`, `CMakeLists.txt` | `task package` |
| Release preflight | a release is the mod's ZIP, codevein.apworld and the public PopTracker ZIP from one commit, each ZIP's members sorted and dated the commit's time, checked against the checkout (members, the whole world and tracker payloads, versions, SHA256SUMS, provenance) before anything is uploaded, and again as uploaded | `tools/release.py`, `.github/workflows/release.yml` | `task package` |
| Candidate layout | the winmm.dll release candidate's ZIP (#139, not a release) holds exactly its layout and no development install; its winmm.dll forwards every export of winmm.def to the system's, exports nothing else by name or by ordinal alone but the mod's contract, never imports winmm.dll and reports the version; the smoke folder tests the ZIP's winmm.dll. On Linux and Windows, outside task verify (its tests are in it); the Loader candidate workflow, by hand, then runs the Windows smoke test | `tools/loader_check.py`, `src/loader/winmm.def`, `.github/workflows/loader-candidate.yml` | `task release-candidate` |
| Candidate lint | clang-tidy on the Windows-only loader sources (src/loader/loader.cc, tests/loader/winmm_smoke.cc, winmm_smoke_case.cc) with the candidate build's compile database, on Linux and macOS; task lint-cpp leaves them out (its database has no candidate build), and the Windows workflow builds them without it | `Taskfile.yaml`, `.clang-tidy` | `task release-candidate` |
| Game files out of git | No game files or anything made from them in git (local/ is ignored); no one developer's setup in the repository | `.gitignore` | `task source-checks` |
| Pinned downloads | Every CMake download is a GitHub URL with its version and the archive's URL_HASH; Renovate moves the URL and refreshes the hash | `CMakeLists.txt`, `tests/CMakeLists.txt`, `.renovaterc.json5`, `.renovate/customManagers.json5`, `.renovate/refresh-url-hashes.sh` | `task build` |
| Pinned NuGet packages | Every NuGet package (tools/census) is an exact version checked against packages.lock.json's SHA-512, restored in locked mode by task census-build; Renovate moves the version and rewrites the lock | `tools/census/Census.csproj`, `tools/census/packages.lock.json`, `.renovaterc.json5` | `task census-build` |
| Shared copies | the files copied from game-mod-libs (tools/shared.txt) are byte for byte its own at the pinned commit | `tools/shared_check.py`, `tools/shared.txt` | `task source-checks` |
| Structure | the generated tables are current, CLAUDE.md is the shim, every page has its frontmatter and sections, every entry here and every citation in .agents resolves, the review prompt names no agent tool or CI service, and no exception or debt waits on a closed issue | `tools/structure.toml`, `checks.yaml` | `task structure` |
| task verify | everything here but the release candidate's two, the same locally and in CI | `Taskfile.yaml`, `.github/workflows/ci.yml` | `task verify` |
<!-- end checks table -->

## Debt

A check that is right for the code but still has findings is **debt**: it is listed in the
check's configuration (`.clang-tidy`, compiler warnings included) with its count and the change
that will fix the findings, and turned on in that change, never in bulk. That list is the one
place debt is recorded.

## Exceptions

A justified violation of a page carries a marker on the line or block:

```cpp
// std-exception: game-memory -- the stack walk reads the suspended thread's stack directly
```

A `NOLINT` names its check and gives a reason the same way:

```cpp
// NOLINTNEXTLINE(misc-const-correctness) -- strtoul's out-parameter is char**
```

A marker without a page or check, or without a reason after `--`, is itself a violation.

## Adding a rule

*   A correction seen twice in review (or in an agent's work) becomes a rule. Before it stays prose,
    try to make it a check. A page is for what a check can't hold.
*   A new page follows the format above and gets a row here and in the AGENTS.md index.
*   A rule that turns into a check moves: its row here goes to "Checks", and the page shrinks to
    what still needs judgment (or goes away).
