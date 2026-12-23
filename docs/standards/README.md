# Code standards

The rules for the mod's code (C++ in `src/`, and the CMake files). Scripts in `tools/` follow
[tools/README.md](../../tools/README.md) instead. The index of every rule, with where it is
enforced, is in [AGENTS.md](../../AGENTS.md#rules).

A rule lives in one of two places:

- **A check**, when a machine can hold it: a compiler warning, a clang-tidy check, a CMake target
  edge, a formatter, a script in `task verify`. A check is not argued in review.
- **A page** here, when applying it takes judgment. Each page has frontmatter with the `rule` (one
  line) and `read-when` (when a writer should open it), then **Why** (the failure it prevents) and
  a **Boundary test**: one question a reviewer can answer from the diff, with shapes that pass and
  shapes that fail.

| Page | Rule |
|---|---|
| [readability](readability.md) | a function reads like pseudo-code at one level, in paragraphs (one blank line between steps); every layer, type and file pays for itself |
| [naming](naming.md) | judged at the call site; nouns for types, verbs for operations, one word per concept |
| [comments](comments.md) | none by default; headers give the contract; game facts cite their source |
| [testing](testing.md) | independent expectations, public surface, red once, never weakened |
| [game-memory](game-memory.md) | game memory and `reinterpret_cast` only through `base/memory` |
| [entry-points](entry-points.md) | the game and host enter through thin `noexcept` functions in one boundary |
| [threads](threads.md) | game objects on the game thread, in the types; threads joined before unload |
| [errors](errors.md) | errors in the result type, `[[nodiscard]]`, logged once at the boundary |
| [hot-reload](hot-reload.md) | undo in `on_shutdown` what `on_init` started; surviving state is plain data |

## Checks

| Check | Rule it holds | Where | Since |
|---|---|---|---|
| clang-format | formatting (Google style: 2-space indents, 100 columns), includes sorted with `windows.h` first | `.clang-format`, `task fmt` | now |
| Compiler warnings | `/W4 /permissive-` and the extra level-4 warnings (MSVC); `-Wshadow`, `-Wold-style-cast`, `-Wconversion` and the rest (clang, gcc); as errors, with CMake's, in the `*-strict`, `*-release` and `native` presets | `cmake/options.cmake` | now |
| sigscan | each signature matches exactly once on the known builds | `task sigscan` (needs the game files) | now |
| No commands in a release | a release DLL holds no development command (the registry's `help` title) | `cmake/package.cmake`, `task package` | now |
| Reproducible DLL | no name from an anonymous namespace in a release DLL (it carries a hash of the build folder: use `static` or a named namespace for anything that reaches RTTI) | `cmake/package.cmake`, `task package` (in `task verify`) | now |
| `local/` ignored | game files and anything made from them stay out of git | `.gitignore` | now |
| Layer targets | a layer includes only the layers it may use (ARCHITECTURE.md) | `cvap_layer` targets, each with its own include folder | now |
| gersemi | CMake formatting (2-space indents, 100 columns, like the C++) | `.gersemirc`, `task fmt` | now |
| `task verify` | everything here, the same locally and in CI | `Taskfile.yaml`, CI runs it as is | now |
| clang-tidy | `bugprone`, `clang-analyzer`, `concurrency`, `cppcoreguidelines`, `misc`, `modernize`, `performance`, `portability`, `readability`, each disabled check with its reason; naming ([naming](naming.md)); cognitive complexity at most today's worst, lowered over time; exception escape from every `noexcept` function (the entry boundary's) and `GML_MOD`'s exports | `.clang-tidy`, `task lint` | now |
| Banned functions | thread creation other than `std::jthread`, `Sleep` and other sleeps outside `src/dev/`, file writes outside `src/dev/`, printf-family output; each message names the replacement | `.clang-tidy` (`bugprone-unsafe-functions`; `src/dev/.clang-tidy`), and `tools/source_checks.py` for `std::thread` and file streams | now |
| Marker check | every `NOLINT` and `std-exception` names its check or page and gives a reason | game-mod-libs' shared `tools/check_markers.py` (run from the fetched copy) with `tools/markers.toml`, `task source-checks` | now |
| Casts only in `base/` | [game-memory](game-memory.md): no `reinterpret_cast` or integer-to-pointer cast outside `src/base/` | clang-tidy `cppcoreguidelines-pro-type-reinterpret-cast` and `performance-no-int-to-ptr` everywhere; the marker check refuses their NOLINT outside `src/base/` (and the tests' fake memory: `tools/markers.toml`) | now |
| Game-thread token | [threads](threads.md): what walks the object array or calls into the game takes a `GameThread`, which only the queue makes | the compiler (`ue/game_thread.hpp`); dev builds check the thread it is used on | now |
| `[[nodiscard]]` results | [errors](errors.md): a dropped `Result` is a warning, an error in CI | the compiler | now |
| Pinned downloads | every download is a URL with its version and the archive's `URL_HASH` (AGENTS.md, "Decisions"); Renovate moves the URL and refreshes the hash | `CMakeLists.txt`, `tests/CMakeLists.txt`; `.renovate/` | now |
| Shared copies | the files copied from game-mod-libs (`tools/shared.txt`) are byte for byte its own at the pinned commit | `tools/shared_check.py`, `task source-checks` | now |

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

- A correction seen twice in review (or in an agent's work) becomes a rule. Before it stays prose,
  try to make it a check. A page is for what a check can't hold.
- A new page follows the format above and gets a row here and in the AGENTS.md index.
- A rule that turns into a check moves: its row here goes to "Checks", and the page shrinks to
  what still needs judgment (or goes away).
