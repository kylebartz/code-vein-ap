---
rule: A test takes its expectations from an independent source, drives the public surface, is proven red once, and is never weakened to get green.
read-when: Writing or changing a test, or changing code a test covers.
---

# Testing

Two tiers (the README, "Tests", says how to run them):

*   **Unit tests** (`tests/`, doctest) run without the game: on Linux natively under ASan and UBSan
    (`native`) and TSan (`native-tsan`), on Windows under ASan (`msvc-test`). They cover the
    portable code and the engine layer against fake game memory (`tests/support/`,
    `tests/ue/fake_engine`). CI runs them and reports their coverage.
*   **In-game tests** run inside the live game through the `test` dev command (`task game-test`).
    They are where engine assumptions (layouts, signatures, the tick hook, hot reload) are proven
    per build. CI can't run them: run them before pushing a change to the engine, build or
    game-thread code.

**Assisted tests** use the development commands to reach a feature's setup faster on a
disposable Offline save. These include `goto`, the grants and the checkpoint `teleport`. They
prove how the feature behaves, never the route to it. An end-to-end playthrough uses normal
movement and combat only. A routine death during setup may be retried from the verified
baseline within the agreed window. Stop and report a crash, an unexpected save or reward
change, or an unexplained respawn. Only `goto`'s verified points move the player
(research/engine.md, "Positions and approach points").

A sanitizer finding is fixed like a failed expectation, never suppressed to get to green.
The tests use doctest (`TEST_CASE`, `CHECK`, `REQUIRE`): a failed `CHECK` prints its values and
carries on, a failed `REQUIRE` ends the test, for what the rest of it reads (an optional's value,
an element by index). One expectation per `CHECK` reads best on failure.

The rules:

*   **Expectations come from an independent source**: the research note, the SDK, a hand-made
    byte pattern, a value read in the live game. Never from running the code under test and
    copying its output into the assertion.
*   **Drive the public surface.** Test what the header promises, not private helpers or the order
    of internal calls. A refactor that keeps behaviour must not break a test.
*   **Prove a new test red once.** Before trusting it, break the code it covers (or the fixture) and
    see it fail. A test that can't fail tests nothing. Say how it was shown red in the commit or
    issue.
*   **Never weaken a red test to get to green.** A failing test is either right (fix the code) or
    wrong (fix the expectation from its source, and say why). Loosening a tolerance, deleting a
    check or marking it skipped to pass is not allowed.
*   **Real dependency, then fake, then mock.** Use the real thing when it runs in the test (the
    scanner on real bytes). Otherwise a fake that behaves like it (fake game memory with a name
    pool and object array). A mock that checks calls is the last resort.
*   **No wall-clock waits.** No `sleep` to let something happen. Wait on the condition with a
    timeout that only fires on failure.
*   **Test names say the behaviour** (`the load guard leaves out objects being loaded or
    destroyed`), so a failure in CI reads as the broken rule.
*   **In-game suites report pass, fail or skip**, and a skip says why (no save loaded). The list of
    expected suites is in the repository, so a missing suite fails.

## Why

A test whose expectation came from the code passes on the bug it was meant to catch. A test that
was never red may not run at all. A test weakened to pass hides exactly the regression it was
written for. Sleeps make tests slow on fast machines and flaky on slow ones, and CI runners are
slow.

## Boundary test

*For each new or changed assertion: where does the expected value come from, and how was the
test shown red?*

*   Passes: a scanner test whose pattern and expected offset are written by hand into a byte
    buffer, shown red by changing one byte.
*   Fails: an expected dump copied from the mod's own `dump` output.
*   Fails: a test that was red and now passes because `CHECK(n == 3)` became `CHECK(n >= 1)`.
