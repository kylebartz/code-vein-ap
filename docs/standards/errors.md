---
rule: A function that can fail returns its error in its result type, marked [[nodiscard]]; errors are logged once, at the entry boundary.
read-when: Writing a function that can fail, handling a failure, or logging an error.
---

# Errors

One convention for the whole mod:

- **A fallible function returns its error in its result**, with the result type
  `research/libraries.md` decides (#36). The error says what failed
  in words a log reader understands ("the engine hasn't ticked yet (load a save)"), with the
  values that matter.
- **`[[nodiscard]]`** on every fallible function, so a dropped error is a compile warning (an
  error in CI).
- **No exceptions across the mod's own interfaces.** The game and the host can't handle them
  (`entry-points`). Code that calls a throwing library (the standard library's allocation,
  `std::filesystem`) uses the non-throwing overload or catches at the boundary.
- **Log once, where the error is handled**: at the entry boundary or the command that replies with
  it. Inner functions return the error; they don't also log it. Facts found along the way
  (`signature gnames: match at …`) are logged with `host.info` where they're found: that is
  progress, not an error.
- **Log through the host** (`host.info`, `host.error`), never to files or `printf` of the mod's
  own. Dev diagnostics write minidumps, which are not logs.
- **Repeated failures have one helper**: "the engine hasn't ticked yet" and "the game thread
  didn't run it (timeout)" are one error each, made in one place, not a string per command.
- **Absent is not an error.** A `find_` that finds nothing returns an empty handle; the caller
  decides whether that is a failure.

Until #40 brings the code in line, the engine layer returns `bool` or `0` on failure and logs where
it fails.

## Why

An error logged at three levels makes the log say the same thing three times, and the reader
can't tell how many failures there were. An error ignored by its caller fails later, somewhere
unrelated, usually inside the game. Exceptions thrown on the game thread end the game. One
convention makes the question "what happens if this fails?" answerable from the signature.

## Boundary test

*For each new fallible function: does its signature carry the error and say `[[nodiscard]]`?
For each new log line about a failure: is it the one place that failure is handled?*

- Passes: `[[nodiscard]] Result<Engine> find_engine(...)`, logged by `on_init` when it fails.
- Fails: `bool find_engine(...)` that logs "signature not found" and also returns false to a
  caller that logs "finding the engine failed".
- Fails: a new `"error: the engine hasn't ticked yet\n"` literal in a command.
