# Tracking

How work and knowledge are recorded, so anyone can see what is planned, what is known and what
works. Four places, each answering one question:

| Question | Where | Changes when |
|---|---|---|
| What are we building? | [scope.md](scope.md) | a decision changes |
| What do we know, and what not yet? | [research map](../research/README.md#research-map) | a finding is recorded or verified |
| How much of the product works? | [coverage.md](coverage.md) | a location, item or gate kind moves |
| What is planned or in progress? | GitHub issues, grouped by milestone | work is planned, taken, finished |

The three files are state kept in git, so a change to them is reviewed with the work that caused
it. Issues are the queue.

## Issues

*   **One issue per unit of work** that one person can finish: one research question, one feature,
    one tool. Bigger things are split first.
*   Every issue has a **milestone** (M0–M8, R1 from the scope; `v1` for the release itself), a
    **type** label and, if it applies, `needs-game`.
*   The body says what "done" means (the files that will change: a research note, a coverage row,
    code; and how it's verified), and ends with `Depends on: #a, #b` (or `none`): the issues that
    must be closed first. An issue is **ready** when everything on that line is closed.
*   If you take an issue, assign yourself, and leave progress and dead ends in its comments so
    someone else can continue it.
*   Questions found along the way become new issues rather than growing the current one.

Labels:

| Label | Meaning |
|---|---|
| `type:research` | answer a question; the result is a note in `research/` |
| `type:build` | mod code in `src/` |
| `type:tooling` | `tools/` and automation (extraction, pak, test rigs, packaging) |
| `type:data` | the shared location and item tables |
| `type:apworld` | `apworld/` |
| `type:tracker` | PopTracker pack in `poptracker/` |
| `type:docs` | `docs/`, README |
| `type:refactor` | same behaviour, better code |
| `needs-game` | needs the game installed and running |
| `blocked` | waits on something outside the issue list (a decision, a tool, access) |
| `decision` | needs the maintainer's call before work goes on |

Renovate's pull requests (`.renovaterc.json5`, run by `.github/workflows/renovate.yaml`) carry
their own labels: `update:major`, `update:minor`, `update:patch`, `update:digest` or
`update:lockfile` for the kind of update, and `renovate:github-action`, `renovate:nix` or
`renovate:cmake` for where it comes from. Nothing merges automatically; the dependency dashboard
is the issue "Renovate Dashboard".

## Finishing work

A change carries its own record: the research note and its row in the research map, the coverage
row it moves, the scope if a decision changed. Commit messages are in the past tense like the
history ("Added the flag observer"); the commit that finishes an issue says `Closes #<n>`.

## Research notes

One file per topic in `research/` (`engine.md`, `save.md`, `story-order.md`, …), named in the
research map. Each finding says:

*   **what** it is (a function, a field, a flag, a behaviour), with the names the game uses;
*   **how to find it**: a byte signature (`48 8B 05 ?? ?? ?? ?? 48 85 C0`, with the offset of the
    interesting instruction) or a reflection path
    (`/Script/Extensions.CharacterHelper:AcquireBloodCode`), never a bare address. An address
    may follow as a note, always with the build;
*   **the build** it was checked on (`Steam 1.53.93354`);
*   **status**: verified (how: live test, decompile) or third-party (source);
*   **evidence**: the log lines, decompiled snippet or test that shows it, short.

Open questions go at the end of the note under `Open`, and become issues when someone should
answer them.

## Research status

The research map lists every topic the scope depends on, with one of:

| Status | Meaning |
|---|---|
| **none** | nobody has looked |
| **third-party** | found by another project (prior-art), not yet checked by us |
| **partial** | we've looked; some of it is recorded, the rest is open (the row says what) |
| **verified** | checked by us at the primary source (the live game for game facts; the code or document itself otherwise), recorded in `research/` or the scope |

A topic is never marked verified from someone else's findings alone. Each row links to its note
and to the issue working on it.
