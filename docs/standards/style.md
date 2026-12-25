---
rule: Every language follows one published style guide in full (Google's for C++, Python, C#, shell and Markdown; Prettier and ESLint for JavaScript; alejandra for Nix; gersemi for CMake); the only departures are the ones listed here, each with its reason.
read-when: Always; a style question is answered from the language's guide, and a new departure is added here first.
---

# Style guides

Each language follows a published guide, not rules of our own. Where a page in this folder says
more, it adds a rule the guide doesn't cover (the game, threads, hot reload); it never restates
or overrides the guide.

| Language | Guide | Checked by |
|---|---|---|
| C++ | [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html); the [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines) where Google says nothing | clang-format (`BasedOnStyle: Google`), clang-tidy (`google-*`, `cppcoreguidelines-*`, naming), cpplint |
| Python (`tools/`) | [Google Python Style Guide](https://google.github.io/styleguide/pyguide.html) | ruff (format, imports in Google's grouping, docstrings in Google's layout), pylint (Google's pylintrc) |
| C# (`tools/census/`) | [Google C# Style Guide](https://google.github.io/styleguide/csharp-style.html) | `dotnet format whitespace` (`.editorconfig`: Google's 2-space indents and braces), the compiler with warnings as errors (`task census-build`) |
| Shell | [Google Shell Style Guide](https://google.github.io/styleguide/shellguide.html) | shellcheck |
| Markdown | [Google Markdown style guide](https://google.github.io/styleguide/docguide/style.html) | markdownlint |
| JavaScript (`tools/frida/`) | [Prettier](https://prettier.io/docs/rationale) and [ESLint's recommended rules](https://eslint.org/docs/latest/rules/) (Google's JavaScript guide is no longer maintained) | prettier, eslint |
| Lua (`poptracker/`) | [Roblox Lua Style Guide](https://roblox.github.io/lua-style-guide/) for portable Lua | review |
| Nix | alejandra's style | alejandra |
| CMake | gersemi's style (CMake has no published guide), 2-space indents | gersemi |

`task fmt` formats the languages with formatter checks. `task fmt-check` and `task lint`
run those checks and the linters in `task verify`.

## Departures

The maintainer's decisions, and nothing else:

*   **100 columns, not 80**, in every language that has a limit: a declaration with a game type, a
    `Result<T>` and a parameter or two fits on one line.
*   **C++23, not C++20** (Google: "code should target C++20"): `std::expected` is the error type
    (`Result<T>`, [errors](errors.md)), here and in game-mod-libs.
*   **The entry boundary catches exceptions** ([entry-points](entry-points.md)). Google's
    "Windows Code" builds with exceptions on so the STL compiles, but writes no handling of its
    own. The game and the host call in through `entry::Run`, which catches what the STL throws
    (and anything else) so it never crosses into the game. No exception of ours is thrown on
    purpose.

What the platform forces, so not a choice:

*   **`<windows.h>` first among the system headers**, not in alphabetical order: the other Windows
    headers (`<dbghelp.h>`, `<psapi.h>`) use its types without including it (`.clang-format`).

*   **PopTracker rule functions are globals.** The tracker resolves callbacks referenced by
    name in location JSON through Lua's global environment. Keep other tracker functions local.

What Google's guide allows and the code uses, so not a departure:

*   Windows types (`DWORD`, `HANDLE`) in calls to the Windows API.
*   Names copied from the game (`ProcessEvent`, `GUObjectArray`) and from the engine's own
    spelling, since Google keeps a name that follows an existing convention.

Where a tool reads the guide differently from the guide, the tool's configuration says why:
`CPPLINT.cfg` (clang-format's layout) and `.clang-tidy`.

## Why

A published guide answers style questions before they are asked, the same way in every file and
in both repositories, and a reader or agent who knows the guide already knows the code. Rules of
our own had to be argued, learned and kept consistent by hand: the naming table mixed the
standard library's function names with Google's types until it was replaced by Google's.

## Boundary test

*Does the change follow its language's guide, and is every place it doesn't listed under
Departures?*

*   Passes: a new function `FindPlayer`, declared with a comment saying what it returns when there
  is no player.
*   Fails: `find_player` (the guide's functions are `CamelCase`), or a new house rule on this page
  that restates the guide.
*   Fails: a script with 120-column lines and no entry under Departures.
