# Tracking

How work is planned, claimed and recorded, so several sessions (people or agents) can work at
once without stepping on each other. Four places, each answering one question:

| Question | Where | Changes when |
|---|---|---|
| What are we building? | [scope.md](scope.md) | a decision changes |
| What do we know, and what not yet? | [research map](../research/README.md#research-map) | a finding is recorded or verified |
| How much of the product works? | [coverage.md](coverage.md) | a location, item or gate kind moves |
| Who is doing what next? | GitHub issues, grouped by milestone | work is planned, claimed, finished |

The three files are **state**: they live in git, so every session reads the same thing and a
change to them is reviewed with the work that caused it. Issues are the **queue**: they live on
GitHub because claiming and commenting there never causes a merge conflict.

## Issues

- **One issue per unit of work** a single session can finish: one research question, one
  feature, one tool. Bigger things are split before they're claimed.
- Every issue has a **milestone** (M0–M8, R1 from the scope; `v1` for the release itself), a
  **type** label and, if it applies, `needs-game`.
- The body says what "done" means (the files that will change: a research note, a coverage row,
  code; and how it's verified), and ends with `Depends on: #a, #b` (or `none`): the issues that
  must be closed first.

Labels:

| Label | Meaning |
|---|---|
| `type:research` | answer a question; the result is a note in `research/` |
| `type:build` | mod code in `src/` |
| `type:tooling` | `tools/` (extraction, pak, test rigs) |
| `type:data` | the shared location and item tables |
| `type:apworld` | `apworld/` |
| `type:docs` | `docs/`, README, setup guides |
| `type:refactor` | same behaviour, better code |
| `needs-game` | needs the game running on a test machine |
| `blocked` | waits on something outside the issue list (a decision, a tool, access) |
| `decision` | needs the owner's call before work goes on |

Milestones show progress per deliverable (open vs closed issues) without any extra tooling. A
GitHub Project board can sit on top later (the CLI token needs the `project` scope for it).

## Claiming and finishing work

1. **Claim**: assign the issue (or comment `claimed by <session>` for agents that share an
   account) before starting. An issue with an assignee or a claim comment younger than a day is
   taken; an older claim with no trail may be taken over after a comment saying so.
2. **Work in your own working copy** (a separate clone or `git worktree`), so sessions on one
   machine never share files.
3. **Leave a trail**: progress, dead ends and findings that aren't final go in issue comments, so
   another session can pick the work up.
4. **Finish** in the same commit (or the last of a series) as the work: update the state files it
   touched (the research note and its row in the research map, the coverage row, the scope if a
   decision changed), and put `Closes #<n>` in the commit message. Work isn't done until its
   state is recorded.
5. New questions found on the way become **new issues**, not scope creep in the current one.

**Commits go straight to `main` for now**: `git pull --rebase` before every push, small commits,
messages in the past tense like the history ("Added the flag observer"). If the rebase conflicts
in a state file (a table row), keep both rows. A pull-request process (branch
`<issue number>-<short-name>`, review, `Closes #<n>` in the PR) replaces this once the project is
more established; this section will say so.

## Starting a session

1. Read, in order: README.md, AGENTS.md, this file, then the parts of [scope.md](scope.md) and
   the [research map](../research/README.md#research-map) your issue touches.
2. Pick an issue ([below](#picking-work)) and claim it.
3. Read the issue's comments: earlier sessions leave their progress and dead ends there.
4. Work in your own working copy; finish as in [Claiming and finishing
   work](#claiming-and-finishing-work).

### Picking work

An issue is **ready** when it is open, unclaimed, and every issue on its `Depends on:` line is
closed. Among ready issues:

1. the lowest milestone first (M0 before M1; R1 and M2 can run beside M1);
2. if no test machine is free, issues without `needs-game`;
3. otherwise the one that unblocks the most others.

`gh issue list --milestone "M0 Engine layer" --search "no:assignee"` lists a milestone's
unclaimed issues; `gh issue view <n> --comments` shows one with its trail.

If no issue is ready, the next step is usually a planning issue (`Plan Mx: split into issues`):
splitting a milestone into issues is work too.

### Kinds of work

| Kind | Label | Produces |
|---|---|---|
| Research | `type:research` | a note in `research/` ([format](#research-notes)) and its research-map row |
| Implementation | `type:build`, `type:tooling`, `type:apworld`, `type:data` | code, plus coverage rows it moves |
| Refactor | `type:refactor` | code with the same behaviour; says why in the commit message |
| Docs | `type:docs` | `docs/`, README, guides |

Found something on the way that isn't your issue (a bug, a refactor, an open question)? Open an
issue for it with a milestone and `Depends on:` if it has one, and carry on with yours.

### Game files for static work

Static analysis and the tools need the game's own files, but not the game running: see
[dev-setup.md](dev-setup.md#game-files-for-static-work).

## Research notes

One file per topic in `research/` (`engine.md`, `save.md`, `story-order.md`, …), named in the
research map. Each finding says:

- **what** it is (a function, a field, a flag, a behaviour), with the names the game uses;
- **how to find it**: a byte signature (`48 8B 05 ?? ?? ?? ?? 48 85 C0`, with the offset of the
  interesting instruction) or a reflection path
  (`/Script/Extensions.CharacterHelper:AcquireBloodCode`), never a bare address. An address
  may follow as a note, always with the build;
- **the build** it was checked on (`Steam 1.53.93354`);
- **status**: verified (how: live test, decompile) or third-party (source);
- **evidence**: the log lines, decompiled snippet or test that shows it, short.

Open questions go at the end of the note under `Open`, and become issues when someone should
answer them.

## Test machines

The game can only be tested on a Windows machine that has it installed, so `needs-game` work is
limited by machines, not by sessions. Plan and track work the same way regardless: the queue says
what needs the game, and the machines decide how much of it runs at once.

- **Your own machine** (a contributor with the game): no coordination needed.
- **A shared machine** (the project's own test PC, used by several sessions): one session at a
  time. Its pinned issue, **"Shared test machine"**, is the lock: comment `taken for #<n>` before
  starting the game, `released` when done (and say if the game is left running, and on which
  save). A `taken` with no `released` for more than two hours may be taken over after a comment.
- **Keep the game-bound part small**: do the static work (signatures, decompiles, tooling) first,
  so the game is held only to check and record.
- Never leave the machine in a different state than you found it without saying so in the lock
  comment: installed mod build, loader, saves (back them up first, [dev-setup](dev-setup.md)).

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
