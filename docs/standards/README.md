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
| [readability](readability.md) | a function reads like pseudo-code at one level; every layer, type and file pays for itself |
| [naming](naming.md) | judged at the call site; nouns for types, verbs for operations, one word per concept |
| [comments](comments.md) | none by default; headers give the contract; game facts cite their source |
| [testing](testing.md) | independent expectations, public surface, red once, never weakened |
| [game-memory](game-memory.md) | game memory and `reinterpret_cast` only through `ue/memory` |
| [entry-points](entry-points.md) | the game and host enter through thin `noexcept` functions in one boundary |
| [threads](threads.md) | game objects on the game thread, in the types; threads joined before unload |
| [errors](errors.md) | errors in the result type, `[[nodiscard]]`, logged once at the boundary |
| [hot-reload](hot-reload.md) | undo in `on_shutdown` what `on_init` started; surviving state is plain data |

## Checks

| Check | Rule it holds | Where | Since |
|---|---|---|---|
| clang-format | formatting (Google style, 100 columns) | `.clang-format`, `task fmt`, CI | now |
| Warnings as errors | the compiler's warnings on our code, and CMake's | the `*-strict`, `*-release` and `native` presets | now |
| sigscan | each signature matches exactly once on the known builds | `task sigscan` (needs the game files) | now |
| `local/` ignored | game files and anything made from them stay out of git | `.gitignore` | now |
| Layer targets | a layer includes only the layers it may use (ARCHITECTURE.md) | `cvap_layer` targets, each with its own include folder | now |
| gersemi | CMake formatting | `.gersemirc`, `task fmt` | now |
| `task verify` | everything here, the same locally and in CI | `Taskfile.yaml`, CI runs it as is | now |
| clang-tidy | the static analyzer (`clang-analyzer-*`) | `.clang-tidy`, `task lint` | now |
| clang-tidy, the rest | naming, `reinterpret_cast` outside `ue/memory`, exception escape from entry functions, banned functions, complexity | `.clang-tidy` | #39 |
| Marker check | every `NOLINT` and `std-exception` names its check or page and gives a reason | `task verify` | #39 |

## Exceptions

A justified violation of a page carries a marker on the line or block:

```cpp
// std-exception: game-memory -- the stack walk reads the suspended thread's stack directly
```

A `NOLINT` names its check and gives a reason the same way:

```cpp
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- Win32 API takes the address as LPCWSTR
```

A marker without a page or check, or without a reason after `--`, is itself a violation.

## Adding a rule

- A correction seen twice in review (or in an agent's work) becomes a rule. Before it stays prose,
  try to make it a check. A page is for what a check can't hold.
- A new page follows the format above and gets a row here and in the AGENTS.md index.
- A rule that turns into a check moves: its row here goes to "Checks", and the page shrinks to
  what still needs judgment (or goes away).
