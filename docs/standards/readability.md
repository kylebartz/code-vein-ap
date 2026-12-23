---
rule: Functions are short and focused as Google asks, read at one level of detail, in paragraphs with one blank line between steps, and every layer, type and file pays for itself.
read-when: Writing or splitting a function, or adding a type, file, target or layer.
---

# Readability

Google's guide asks for
[short, focused functions](https://google.github.io/styleguide/cppguide.html#Write_Short_Functions)
(past about 40 lines, see whether it splits without harming the structure) and
[blank lines](https://google.github.io/styleguide/cppguide.html#Vertical_Whitespace) that "separate
code into closely related chunks, analogous to paragraph breaks in prose". This page says how this
repository applies both; the
[Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#f2-a-function-should-perform-a-single-logical-operation)
give the same reasons (F.2, F.3).

A reader should be able to follow a function top to bottom without jumping elsewhere to learn
what a line does. Each line is a step at the same level: either all of them are "find the
engine, check it, start the game thread", or all of them are offsets and reads, not a mix.

*   **Extract a step only when its name lets the reader stop there.** `FindEngineObject()` is a
    good extraction: the name says all a caller needs. A helper whose name is `do_part_two()` or
    that the reader must open to understand the caller is worse than the inline code.
*   **Split by level, then by length.** Past Google's forty lines, split where a step has a name
    of its own; eight four-line functions that each need a jump are worse than one that reads
    straight down.
*   **Every layer, type and file must pay for itself.** A wrapper that only forwards, an interface
    with one implementation and no test that replaces it, a file with one ten-line function: each
    costs the reader a hop. Add one when it removes more than it costs (a boundary, a test seam,
    a name for a concept the code keeps repeating).
*   **A function body reads in paragraphs** (Google's "paragraph breaks in prose"). The statements
    of one step sit together, a call with its error check included, and one blank line separates one
    step from the next (find, check, start; arrange, act, assert in a test). A step worth naming
    becomes a function; a step too small to name stays a paragraph. No blank line between every
    statement, none in a one-step function (one guard and its return, one loop, one `switch`), and
    no comment that only labels a paragraph. clang-format removes two blank lines in a row and one
    at the start or end of a block.
*   **One way to do a thing.** When the codebase already has a helper (`RunOnGameThread`,
    `ForEachObject`), use it rather than a second, slightly different one.

`Start` in `code_vein_ap.cc`, in paragraphs: say it loaded; find and check the engine; give `ue/` its
globals and start the game thread; in dev builds, the diagnostics and the commands.

```cpp
host.Info("code-vein-ap " CVAP_VERSION " loaded (generation {}, pid {})", host.Generation(),
          GetCurrentProcessId());

const Result<build::Engine> engine = build::FindEngine(host);
if (!engine) return std::unexpected(engine.error());  // nothing else can work
if (const Result<bool> checked = build::CheckEngine(host, *engine); !checked) {
  host.Error("{}", checked.error().message);  // the mod carries on: it may still work
}

ue::SetGlobals({.gnames = engine->gnames,
                 .guobjectarray = engine->guobjectarray,
                 .process_event_slot = engine->process_event_slot});
ue::StartGameThread(host, engine->engine_tick_slot);

#ifdef CVAP_DEV
dev::StartDiagnostics(host);
dev::StartCommands(host);
#endif
return {};
```

The same body as one block makes the reader find the steps by decoding every line. A blank line
between `FindEngine` and its `if (!engine)` would split one step in two.

Review enforces the paragraphs: a linter can only place blank lines by syntax (before every
`return`, around every `if`), not by step. Go's `wsl` on a codebase written to this rule reported
485 findings, almost all a blank line before a `return`.

## Why

The mod is read far more often than it is written, often by someone (or an agent) arriving cold
to fix a crash in a running game. Code that mixes levels makes that reader hold offsets and
intent in their head at once. Code split into many tiny pieces hides the order of operations,
which is what matters when the engine is half-loaded or a hook is half-installed. A blank line
between steps shows that order at a glance; a body without any makes the reader find the
steps line by line, and one after every statement hides them again.

## Boundary test

*Can each line of the changed function be read without opening another function, at the same
level as its neighbours, and does each blank line fall between two steps?*

*   Passes: `OnInit` calls `FindEngine`, `CheckEngine`, `StartGameThread`, each a step whose
    name is enough.
*   Passes: `Scan()` is one loop over bytes with no helpers: everything is at the byte level.
*   Passes: `Start` above, four paragraphs; `MatchesAt` in `scan.cc`, one loop and its result with
    no blank line.
*   Fails: a twenty-line function with no blank line, or one with a blank line after every
    statement.
*   Fails: a blank line between a call and the check of its result.
*   Fails: a command handler that checks `Ticked()`, then reads `object + 0x10` by hand, then
    formats a reply: three levels in one function.
*   Fails: a new `EngineFacade` class whose methods each call one free function in `ue/`.
