# Release loader (#139)

What gets the mod into the game for a player, with nothing else installed. The candidate is one
`winmm.dll` in `CodeVein/Binaries/Win64/`. It forwards the system DLL's exports, and it contains
the mod and a small loader. It is built only by the `*-release-winmm` presets
(`task release-candidate`). The default release (`task package`) and the development install
(Ultimate ASI Loader, `scripts/hot-reload-host.asi`, `scripts/code-vein-ap.dll`) are unchanged
pending the loader decision. The player instructions, the release notes and the
loader decision ([scope.md](../docs/scope.md#decide), AGENTS.md) are not changed yet.

Status: **partial**. The Linux cross build and the MSVC build with lld-link passed.
The standalone smoke test passed on Windows Server 2025. The [Windows 11 trial](#windows-11-and-steam)
covered the cross-built runner and one Steam session.

## Why winmm.dll

The Steam exe (`CodeVein-Win64-Shipping.exe`, Steam 1.53.93354, sha256 `8fa550fe…e172`) imports
`winmm.dll` statically, by name only: `timeGetDevCaps`, `timeGetTime`, `timeBeginPeriod`
(`llvm-readobj --coff-imports`). winmm.dll is not a KnownDLL, so Windows loads the copy in the
exe's folder first. The development install already relies on this: Ultimate ASI Loader is
installed there as `winmm.dll`, and its `xinput1_3.dll` build crashes the game (README).

## Layout

| ZIP member | Why |
|---|---|
| `CodeVein/Binaries/Win64/winmm.dll` | the loader and the mod; Windows loads it in place of the system's |
| `CodeVein/Binaries/Win64/code-vein-ap/THIRD-PARTY-NOTICES.txt` | the licenses of what winmm.dll contains, and the icon's |
| `CodeVein/Content/Paks/CodeVeinAP-WindowsNoEditor.pak` | the Archipelago icon, which the mod needs to start |

The log is `CodeVein/Binaries/Win64/code-vein-ap/code-vein-ap.log`. It is a new file at each
launch. To remove the mod, delete `winmm.dll`, the `code-vein-ap` folder and the pak. Nothing
else is written outside `%LOCALAPPDATA%\CodeVein\Saved` (the mod's config and check logs, as
today).

`tools/loader_check.py` checks the ZIP from the table above (`LAYOUT`). It requires exactly those
files. It rejects any `scripts/` or `hot-reload-host.*` member, and any missing forwarder, extra
export, self-import of winmm.dll, wrong version or development command. An extra export is one by
name, or one by ordinal alone: a nonzero entry of the export table's `NumberOfFunctions` that no
name points at. Before it classifies any export, the contract's included, it rejects the DLL if a
name's ordinal is past `NumberOfFunctions` or names an entry of 0. It also requires every library's
notice. With `--smoke` it checks the smoke
folder too (below). It stays separate from `tools/release.py` until adoption, so the default
preflight is unchanged.

## Forwarding

`src/loader/winmm.def` forwards each of the 179 export names of the Windows SDK's x64
`WinMM.Lib` (all by name; `mciExecute` is exported undecorated) to
`\\.\GLOBALROOT\SystemRoot\System32\winmm.dll.<name>`. The forwarders need no code, so the
loader never calls `LoadLibrary` under the loader lock. A forwarder that names a path loads the
system DLL by that path, not by our module's base name, so it can't resolve to itself.
`\SystemRoot` is the Windows folder wherever Windows is installed.

Verified in the built DLL (cross build, lld-link): 179 exports, each with that forwarder, plus
the mod's `gml_mod_init` and `gml_mod_shutdown`. It imports only kernel32, shell32, ole32,
ws2_32, crypt32 and bcrypt, so winmm.dll never loads itself. An earlier spike showed lld-link
writes the quoted forwarders from the `.def` as given.

On Windows Server 2025 the case program called the timer functions and resolved all
179 SDK names with `GetProcAddress`. Each address belonged to the system WinMM file.
The smoke run below covers that runner only. Two compatibility questions remain.

*   **Ordinals**: the cross build assigns 1–181 in name order, including the mod contract
    at 18 and 19. These numbers differ from the system DLL's. A module that
    imports winmm by ordinal would get the wrong function. The exe (Steam 1.53.93354, read-only,
    2026-12-31) imports winmm statically by name alone (`timeGetDevCaps`, `timeGetTime`,
    `timeBeginPeriod`), and has no delay-load import of it. Its ordinal imports are other DLLs'
    (oleaut32, wldap32, ws2_32, d3d12). Its 12 delay-loaded DLLs (PhysX, APEX, NvCloth, Vorbis,
    Steam API, Vulkan, Aftermath) and the Windows system DLLs weren't available to check. Once the
    candidate is loaded as winmm.dll, a later import of winmm.dll in the process, a system DLL's
    too, gets the candidate. An import by ordinal would get the wrong function, and one by a name
    that the SDK's `WinMM.Lib` lacks would fail to load.
*   **Proton/Wine**: not claimed. GLOBALROOT paths are a Windows object-manager feature, and
    Proton also needs a `winmm=n,b` DLL override.

## Lifecycle

`src/loader/loader.cc` gives the mod the hot-reload contract (`gml/mod_abi.h`, ABI 2), with no
hot reload. It provides:

*   logging to the file above;
*   hooks through game-mod-libs' `HookSet`, which suspends the other threads while it writes a
    jump and never frees a trampoline;
*   zero-filled state blocks, never freed;
*   a command handler that it accepts and never calls (a release has no commands).

The mod is linked into the same DLL and keeps its `GML_MOD(OnInit, OnShutdown)` exports
unchanged. The loader calls the exported `gml_mod_init` through the C contract, with this
build's `GML_MOD_ABI_VERSION`. Linking means the two sides can't disagree about the ABI.

The contract has two ends, and the candidate treats them differently:

*   **Explicit unload** is `gml_mod_shutdown`, which a loader calls before it unmaps the mod. The
    hot-reload host does this on `unload` and `reload`. The candidate never unloads: `DllMain`
    pins the DLL (`GET_MODULE_HANDLE_EX_FLAG_PIN`), so `FreeLibrary` can't unmap the mod's code,
    and starts the startup thread only once the pin succeeded. It therefore never calls
    `gml_mod_shutdown`.
*   **OS termination** is `ExitProcess`. Windows ends every other thread, the game thread among
    them, before `DLL_PROCESS_DETACH`. The mod's `Stop` needs a live game thread (the title label
    and `ap::FinishChecks` run on it), so it can't run there. Neither can anything that waits
    under the loader lock. The candidate does nothing at detach, which is what the hot-reload
    host does at exit today.

Init returning is not game readiness. `gml_mod_init` returning 0 means only that the mod's init
returned: the mod's `OnInit` (`src/code_vein_ap.cc`) returns true even when its `Start` fails,
so that a reload can try again. Whether the mod runs in the game is what the mod itself logs,
plus the title indicator. The loader's event is named for what it knows: `mod init returned 0`.

The loader logs one exact line per event. Each line carries its process ID:
`HH:MM:SS.mmm LEVEL SOURCE PID MESSAGE`, with `SOURCE` either `loader` or `mod`. The loader's
messages:

*   `loader thread started`
*   `mod init returned 0` or `mod init returned <n>`
*   `mod init crashed (exception …)`
*   `removed <n> hooks, <m> stuck`
*   one `refused: …` line per refusal, from `start_policy.h`

No refusal contains another event's text.

| Case | What happens | Shown by |
|---|---|---|
| Normal start | `DllMain` (attach) only pins the DLL and, once it is pinned, starts one startup thread. That thread runs once the loader lock is free, opens the log, takes the start checks (`loader/start_policy.h`) and calls `gml_mod_init` once (`mod init returned 0`) | smoke `forward`: once each, this process only; one Steam start on Windows 11 |
| Normal quit | the game's `ExitProcess`: no shutdown call, nothing at detach. The mod's state on disk is what it had committed, as in development (README: evidence held only in memory is lost at exit) | smoke `forward` (return from main, exit 0 within 30 s) |
| Startup failure (the mod's) | `OnInit` logs its error and still returns true, as under the host. Outside the game that is always the case: the mod finds no supported build, so the smoke test reports it apart, as `non-game` | smoke `forward`: the mod's `init: …` line, exactly once |
| Startup failure (init's) | if `gml_mod_init` returns nonzero or crashes (SEH, as the host does), the loader removes every hook it installed and logs it; the code stays mapped, since its threads may run | not exercised (the mod's init always returns 0) |
| Duplicate startup | a second copy of the DLL in the process, under another name, finds the per-process mutex `Local\code-vein-ap-loader-<pid>` and refuses, adding its lines to the same log | smoke `duplicate`: 2 thread starts, 1 init, 1 refusal, 1 mod load; the copy stays mapped after `FreeLibrary` |
| Development install beside it | refuses if `scripts/code-vein-ap.dll` or `scripts/hot-reload-host.asi` exists in Win64, since the hot-reload host loads the mod too (through another proxy). It logs which file and to remove it | smoke `development`: the refusal once, no init, no mod line, the fixture unchanged |
| Early exit | `ExitProcess` while the startup thread may still be in `gml_mod_init`: Windows ends the thread, and detach does nothing | smoke `early-exit`: exit code 7 within 30 s, at most one start |

The startup thread is a raw `CreateThread`, not a `std::jthread` as the threads standard asks of
the mod's. It is never joined: nothing runs at detach and the DLL is never unloaded, so there is
no point at which a join could run. It must not throw under the loader lock, and its handle is
closed at once. It ends on its own after `gml_mod_init` returns.

`DllMain` neither allocates nor throws, and is `noexcept`. It passes the DLL's handle to the
thread as its argument. The loader's state (`The()`, with its `HookSet`, maps and mutexes) is made
first thing on the startup thread, inside its `try`, and only then marked made. Until it is
marked, `Log` returns at once, so a failed making is never retried from the catch path.

### Error handling (audited)

Each failure either refuses to start, logging why, or is recorded here as accepted:

| Failure | Handling |
|---|---|
| `GetModuleFileNameW` fails in `DllMain`, so no pin is tried, or `GetModuleHandleExW(PIN)` fails | no thread starts: the mod never runs, so a later `FreeLibrary` can't unmap running code. Nothing is logged, since the log is the thread's; a missing log folder beside the DLL is the sign. The forwarders still work, so the game runs as without the mod. Accepted: a thread in an unpinned DLL could be unmapped under it, and nothing else is safe under the loader lock |
| `CreateThread` fails in `DllMain` | the same: nothing starts and nothing is logged |
| `GetModuleFileNameW` fails on the startup thread | no folder, so no log; the mod doesn't start |
| The mutex can't be made | refuses: `cannot make the process's loader mutex (error <n>)` |
| A development file's presence can't be checked (e.g. access denied) | refuses, failing closed: `cannot check for a development install at <file> (<error>)` |
| The log folder or file can't be made | the mod still starts, without a log. Accepted: the log is diagnostics, and the title indicator shows the player whether the mod runs |
| A state block's `VirtualAlloc` fails | that name's `state()` returns NULL, as the contract allows, on every call |
| A hook fails | `hook()` returns nonzero and the loader logs `hook at … failed: …`; the mod handles the refusal |
| Making the loader's state throws (e.g. out of memory) | the startup thread ends with no log and the mod doesn't start; the catch path's `Log` doesn't try to make it again |
| An exception escapes `Start` | the startup thread logs it and ends; nothing is retried |
| `gml_mod_init` returns nonzero or crashes | its hooks are removed, the count and any stuck ones logged; the code stays mapped |
| Process exit at any point | nothing runs at detach and nothing waits, so exit is bounded by Windows alone |

The refusals and their order (the mutex, then each development file) are
`src/loader/start_policy.cc`. Its unit tests run on Linux (`test_loader`, below).

Gaps in the lifecycle:

*   **Init timing.** The startup thread starts once the process's static imports are initialized,
    around the exe's entry point. Ultimate ASI Loader's timing in development may differ (not
    measured). The mod already treats the first load as possibly before the engine (the engine's
    entry points are found by signature, and the game thread starts at the engine's first tick),
    but that has only been seen under the host. It needs the game: the title indicator and the
    log.
*   **No clean disconnect at exit.** At exit the Archipelago connection and the mod's threads end
    with the process, as in development today. A clean shutdown at quit would need a hook on the
    game's own exit path that runs while the game thread is alive (a new design, not this one).
*   **The static CRT at termination.** If `ExitProcess` ends the startup thread while it holds the
    log's or the CRT's lock, the CRT's own detach could block on it. The UCRT skips stdio cleanup
    when the process terminates, and the hot-reload host has the same exposure. Not observed.

## Conflict detection (before extraction)

A check inside `winmm.dll` runs too late for this: by then the ZIP has already replaced the
file. So the check is the player's, before extracting:

1.  Open `steamapps/common/CODE VEIN/CodeVein/Binaries/Win64/` and look for `winmm.dll`. Code
    Vein is not expected to ship one, since the development install adds Ultimate ASI Loader there
    under that name. Not yet confirmed on a clean install: check it on the issue's test install.
2.  If one is there, another mod owns it: Ultimate ASI Loader (the development setup, or
    CodeVeinFix's install) or another proxy. Don't extract. The candidate can't sit beside it: one
    folder holds one `winmm.dll`, and the candidate doesn't chain-load another proxy.
3.  A development install (`scripts/code-vein-ap.dll`, `scripts/hot-reload-host.asi`) must be
    removed first. If it is left, the candidate refuses to start and logs why (above).

Windows Explorer's extraction asks before replacing an existing file ("Replace or Skip"), and
so does 7-Zip (their documented behaviour, not tested here). Skip keeps the other mod, but the
candidate then doesn't load. Neither tool is something the ZIP can rely on, which is why the
instructions must make step 1 explicit.

Supporting coexistence (chain-loading a renamed `winmm.dll`, or loading `.asi` files) is the
scope's open alternative. It is not part of this candidate.

## Bundled proxy fallback, compared

The issue's fallback is a small `winmm.dll` that forwards the same way and `LoadLibrary`s the
unchanged `code-vein-ap.dll` from its startup thread, then calls its exports.

| | Linked (this candidate) | Bundled proxy + mod DLL |
|---|---|---|
| Files | 1 DLL + notices + pak | 2 DLLs + notices + pak |
| ABI | can't disagree (one build) | the proxy checks `gml_mod_init`'s ABI at run time (`abi_version`) |
| Lifecycle | the same as the fallback: startup thread, never unloaded, nothing at detach | the same, plus a second module to pin |
| Hooks | both need a `HookSet` in the loader: the same private gml dependency | the same |
| Dev parity | the mod is linked, not loaded through `GetProcAddress` | closer: the release mod is the same DLL type as in development |
| A crash report's module | `winmm.dll+offset` | `code-vein-ap.dll+offset`, as in development |

Neither design is simpler where it matters: the lifecycle and the hooks are the same. The linked
one has fewer files and no run-time ABI check. The fallback's advantages are dev parity and crash
attribution. If Windows or the game rejects the linked candidate, switching costs one
`LoadLibraryW` and two `GetProcAddress` calls in `loader.cc`.

## Private game-mod-libs dependency (for review)

The loader's hooks are game-mod-libs' `gml::host::HookSet`. It is private to the hot-reload host:
`hot-reload/internal/gml/host/hooks.h` and `hot-reload/host/hooks.cc`, built here from the pinned
fetched source as `cvap_gml_hooks`, with gml's `gml_safetyhook` target. game-mod-libs isn't
changed. Its README says a release can use "any loader that provides these functions", but it
offers no public hook implementation for one. Before adoption, game-mod-libs should publish it (a
`gml::hooks` target, or a `gml::release-loader` library). Until then a game-mod-libs change to
those files can break this build. That needs a game-mod-libs issue (not filed: no external
edits).

The candidate credits safetyhook and includes both upstream MIT licenses verbatim.
[safetyhook v0.8.0](https://github.com/cursey/safetyhook/blob/v0.8.0/CMakeLists.txt)
uses [Zydis v4.1.0](https://github.com/zyantific/zydis/blob/v4.1.0/LICENSE).
Its [zycore gitlink](https://github.com/zyantific/zydis/tree/v4.1.0/dependencies) pins
[Zycore-C 74620ee](https://github.com/zyantific/zycore-c/blob/74620eefd233bec20daeb66e78e744ff06e273b7/LICENSE).
The candidate fetches the two hash-pinned archives solely for their LICENSE files.
The ZIP check compares the SHA-256 of each complete notice with the upstream file.
The cross-built ZIP contained both complete files byte for byte.

Both notice URLs use commits so Renovate cannot move a release tag independently.
A change to safetyhook's amalgamated Zydis.h stops candidate configuration. When
updating that bundle, verify the Zydis revision in safetyhook and follow the
Zycore-C gitlink again. Update both archive URLs and hashes, the header digest
in src/CMakeLists.txt and both LICENSE digests in tools/loader_check.py together.

## Smoke test

Two programs, built with the candidate and staged into `build/<preset>-release-winmm/winmm-smoke/`.
The staging depends on all three files, so rebuilding any of them (a new version alone, say)
restages it. `task release-candidate` then checks that the staged `case/winmm.dll` is byte for byte
the ZIP's (`loader_check.py --smoke`). Before this, a version-only rebuild left the old candidate
in `case/` and the check failed on it. The programs:

*   `winmm-smoke.exe`, the runner (`tests/loader/winmm_smoke.cc`). It imports only kernel32, has
    no `winmm.dll` beside it, and fails if one is loaded in it, at start or at the end.
    A failed temporary directory lookup or relative scratch root stops the run before creation.
*   `case/winmm-smoke-case.exe` (`tests/loader/winmm_smoke_case.cc`), beside a copy of the
    candidate's `winmm.dll`. It imports the game's three timer functions from winmm.dll by name, so
    Windows loads the candidate at its startup, as in the game.

For each case the runner makes a new folder in a new scratch root,
`%TEMP%\cvap-winmm-smoke-<pid>-<ticks>`. It copies the case program and the candidate in, adds
the case's own fixtures and runs the case program there, with a 30 s bound (terminated after it).
`tests/loader/scratch.h` makes every one of those paths, and is the only code that writes or
removes:

*   the root and each folder are created new, and an existing one is refused, never reused;
*   files are created exclusively (`_O_EXCL` on Windows, `"wbx"` elsewhere,
    `copy_options::none`), never overwritten;
*   relative paths can't leave the root;
*   cleanup removes only what it made, plus the loader's two known outputs if a case left them
    (the log and its folder). It removes them newest first, one path at a time, never
    recursively, and reports anything it left.

Nothing is written beside the runner or in the game's folder.

The case program waits for its own process's loader outcome (a `mod init …` or `refused: …`
line). The runner then judges from the exit code and exact event counts for that process ID
alone. Every case requires a well-formed log with no line from another process. Each case's
expectations are in the lifecycle table above. `forward` also requires that the game's three
calls work and that each of the 179 forwarded exports resolve into the same file as
`%SystemRoot%\System32\winmm.dll` (volume and file index), not into the candidate.

**Runbook (Windows 10 or 11, x64, not in the game's folder):**

1.  Copy `build/cross-release-winmm/winmm-smoke/`, with its `case\` folder, to the Windows PC,
    for example to `C:\smoke\`.
2.  `C:\smoke\winmm-smoke.exe` (from any folder).
3.  Read the output:
    *   `scratch: …`;
    *   five `pass` lines;
    *   one `non-game: init: the pak folder is unknown on this build` line and no other init error;
    *   one `early exit reached: …` line;
    *   exit code 0.
    A `FAIL` line names the case and the count that differed; `left …` names a path it didn't
    remove.
4.  Check the hashes below first (`certutil -hashfile <file> SHA256`).

**Reproducing the CI step locally** (PowerShell, from the checkout, after
`task release-candidate PRESET=msvc` in a Visual Studio developer prompt; or from the copied
folder). The `$root` folder must not exist yet: `New-Item` refuses an existing one. The runner
writes only under `$root`. Anything left there fails, and `$root` is removed without `-Recurse`,
which fails on a folder that isn't empty:

```powershell
$root = Join-Path $env:TEMP "cvap-winmm-smoke-$PID"
New-Item -ItemType Directory -Path $root | Out-Null
$env:TMP = $root; $env:TEMP = $root
& .\build\msvc-release-winmm\winmm-smoke\winmm-smoke.exe
$code = $LASTEXITCODE
$left = @(Get-ChildItem -LiteralPath $root -Force -Recurse)
$left | ForEach-Object { Write-Output "left: $($_.FullName)" }
if ($left.Count -gt 0) { exit 1 }
Remove-Item -LiteralPath $root
exit $code
```

Run it in a new PowerShell: it sets that session's `TMP` and `TEMP` and exits.

**CI.** `.github/workflows/loader-candidate.yml` ("Loader candidate") runs by hand only
(`workflow_dispatch`). It is outside `task verify` and the CI and Release workflows, and has its
own concurrency group, so it never cancels or reruns their matrices. On `windows-latest` with
MSVC, Python 3.11 and Task (as CI's windows job, the same pinned actions), it runs
`task release-candidate VERSION=0.0.0-candidate`: the MSVC build, the layout and smoke-folder
checks. It then runs the smoke step above, with `$root` under `RUNNER_TEMP` and a 5-minute step
bound. It has `contents: read` only, and uploads and publishes nothing. On Windows the task doesn't
run clang-tidy (the Linux task does).

The [Windows run on dc07d32](https://github.com/kylebartz/code-vein-ap/actions/runs/53120386500)
stopped before smoke. MSVC link.exe reported 179 LNK2001 errors on the path forwarders.
The unresolved symbols started with `\GLOBALROOT` after the device prefix's dot.
The MSVC candidate now requires CMake 3.29 or newer and LLVM's `lld-link` on PATH.
Only the winmm DLL selects that linker. The Wave 45 run below verified this path.

## Evidence (2026-12-31, Linux, `cross-release-winmm`)

*   The build is clean under the strict release preset's warnings. The stage holds exactly the
    three layout files. `cmake/package.cmake`'s checks pass (no development command, no
    anonymous-namespace names).
*   `task release-candidate VERSION=0.0.0-candidate` reported the candidate layout complete.
    After this change the default `cross-release` stage is byte-identical to before it
    (`scripts/code-vein-ap.dll` `7f3fecce…30ba`, notices `ef3626e1…` matching
    `NOTICES_SHA256`, pak `70a7036a…5bad`). The default package fails the candidate check, for
    its `scripts/` members and the missing `winmm.dll` and notices.
*   The smoke programs' imports: the runner only `KERNEL32.dll`; the case program `WINMM.dll` and
    `KERNEL32.dll`.
*   `src/loader/loader.cc`, `tests/loader/winmm_smoke.cc` and `winmm_smoke_case.cc` are clean
    under clang-tidy (the candidate build's compile database), cpplint and the marker checks.
    `task lint-cpp` leaves those three out, since its `cross-strict` database has no candidate
    build; `task release-candidate` runs clang-tidy on them instead (checks.yaml, "Candidate lint").
    On Windows only the Loader candidate workflow builds them, and its first run failed at link time.
    The portable files (`start_policy.cc`, the three tests) stay in `task lint-cpp` and are clean
    there.
*   `test_loader` (native, ASan and UBSan; also built by `cross-strict` for Windows): 16 cases, 61
    assertions, after the pin refusal moved into `DllMain`. It covers each refusal and its order,
    refusal on a failed check, refusals never reading as starts, the log reader and `Scratch`'s
    rules with preexisting sentinels. Its cases are an existing root, a write or a copy over an
    existing file, a folder holding a file it didn't make, paths leaving the root, and a missing
    output adopted then written by something else. Each of 11 mutations turned them red before that
    move (the pin's one no longer applies; the others weren't rerun after it):
    *   the policy failing open on a failed check, ignoring the pin, allowing a duplicate;
    *   counting across processes, matching a prefix anywhere;
    *   overwriting by write or copy;
    *   recursive cleanup;
    *   leaving the root, reusing the root;
    *   adopting a missing path.
*   `tools/test_loader_check.py`: 20 tests on PE images built from the PE/COFF format, green.
    Each of six mutations of the tool's checks (forwarders, self-import, the development install,
    missing members, extra exports, forwarder detection) turned them red. The later tests cover an
    unused function slot (passes), an export by ordinal alone (fails, red before the check), and
    the smoke folder: complete, each file missing, a stale `case/winmm.dll`. Three mutations of the
    smoke check (no byte comparison, no presence check, `--smoke` ignored) turned them red. Two
    more cover named exports, on the contract's `gml_mod_init`: one whose ordinal is past the
    function table, and one whose entry is 0. Both were red before the check (the 0 entry passed).
    Removing either half of the check turns its test red. The unused-slot case still passes.
*   Staging: with the old POST_BUILD copy, rebuilding with `VERSION=0.0.0-red` left the old
    `case/winmm.dll`, and `task release-candidate` failed on it (`case/winmm.dll isn't the ZIP's
    winmm.dll`). With the file-level staging, rebuilding back to `0.0.0-candidate` restaged it and
    passed; a second build had nothing to do.
*   `src/loader/loader.cc`'s start only after a successful pin is reviewed, not run: it is
    Windows-only and no test can make the pin fail. So is the state being made on the startup
    thread: no test can make it throw.

The following hashes describe the standalone loader branch (`8e9e06d`) before integration.
Candidate hashes (SHA-256, `cross-release-winmm`, `VERSION=0.0.0-candidate`). The project's
builds are meant to be reproducible (README, "Releases"), but these weren't rebuilt in a second
folder here. The ZIP is left out: its members are dated with the commit's time.

| File | SHA-256 |
|---|---|
| `stage/CodeVein/Binaries/Win64/winmm.dll` (= `winmm-smoke/case/winmm.dll`) | `41e47141070ba6aa28cfacaa6b7e0ecdfb628b3e89769c5b2ad07951e2afff0b` |
| `stage/CodeVein/Binaries/Win64/code-vein-ap/THIRD-PARTY-NOTICES.txt` | `c6112caf0512c7e6041307723ae4c98059c85e0ff8a73028717a9c5c6548766f` |
| `stage/CodeVein/Content/Paks/CodeVeinAP-WindowsNoEditor.pak` | `70a7036a4178c210b9f855abb53847108ff30739fd8911deb922760a22095bad` |
| `winmm-smoke/winmm-smoke.exe` | `8b7dc10f74dbe76924df01654d272b7105b5bcb5d8e0aa80d00180193c46c1d9` |
| `winmm-smoke/case/winmm-smoke-case.exe` | `19761660c7766c9936b55cbf3485f7fa65ae7ce6c188988b6d9f82ced7235c10` |

## Wave 40 integration

With the loader changes applied to `a22165d`, the integrated candidate DLL and the smoke copy
both hashed to `94ca52d9118d862d5affa4d2e86a9f7d3d6df96fc1f54b16cf8feb3ea5fb2fc0`.
The cross build passed the ZIP check. A separate build of `a22165d` with the default release
preset matched all three default stage files byte for byte after integration.

The smoke folder check also rejects a stray `winmm.dll` beside the runner. The lowercase and
uppercase fixtures both failed before the check. All 18 checker tests passed afterwards.
The runner imported only KERNEL32. The case program imported the game's three timer functions
and `timeEndPeriod` from WINMM by name. Both portable sanitizer runs passed all 16 loader cases.
The manual workflow passed actionlint 1.7.12. Windows execution was still open at that point.

With the loader changes from `b8618be` applied to `e9138c8`, the candidate and smoke DLLs
both hashed to `4aa0c463a89a176f01e81b0517f47e6529121612826c79c0444d9cfe9e990d2a`.
The cross build and all 20 checker tests passed. The checker rejects a named export with a
missing address or an index outside the address table, including the mod entry points.

## Wave 45 verification

The [Windows run on f5fb7f2](https://github.com/kylebartz/code-vein-ap/actions/runs/53124396896)
passed on 2027-01-01 with Windows Server 2025, image `windows-2025-vs2026`, and
MSVC 19.52.37032.0. The candidate ZIP and smoke folder passed the layout and DLL
comparison. The five smoke verdicts passed on four case processes.

*   Forwarding and normal quit passed, including all 179 system-file comparisons.
*   The same process logged exactly the expected startup failure outside the game,
    `init: the pak folder is unknown on this build`. That check runs outside the game.
*   The second copy stayed mapped and refused startup. The first copy initialized once
    and reported the same expected error.
*   The development install blocked initialization and its fixture survived intact.
*   Early exit returned 7 with zero loader starts and zero initializations observed.
    This run did not exercise an exit during initialization.

The runner exited successfully and the workflow found no scratch files left over.
The workflow published no artifacts. Neither the loader nor the mod ran in Code Vein.

On Linux, `task verify` passed both sanitizer suites, the default package check,
all 244 tool tests and the strict build. The 33 signatures matched the Steam copy.
The separate candidate task passed the cross build, ZIP and smoke folder checks and
clang-tidy. A modified bundled header failed configuration. Removing license body text
failed the ZIP check. Portable tests rejected a relative scratch root and an unrelated
startup failure. A simulated duplicate log also rejected the unrelated failure.

## Windows 11 and Steam

On 2027-01-01 the cross-built smoke runner from `3e2a393` aborted creating the
development fixture. The dump showed an invalid argument (0xc0000409, subcode 5)
on the `_wfopen_s` path with mode `wbx`. The Windows runner now creates a new
file with `_wsopen_s` and `_O_CREAT | _O_EXCL`, wraps the descriptor with
`_fdopen` and closes it on failure. All five smoke verdicts passed with no
scratch residue on the successful run. The mod DLL was byte-identical.

After this run, the runner began recording ownership immediately after exclusive
creation. If conversion fails, it closes the descriptor and reports a stream error.
Cleanup still removes the file. A portable test covers a missing parent directory.
The Windows stream conversion failure has not been forced.

With the development loader and scripts parked, Steam 1.53.93354 ran the
cross-built `0.0.0-candidate` on Windows 11 Home. DLL SHA-256:
`6e933144b7cf140adb79276770347b5c66eaaab9cd5e45d4dac98064de4decc3`.
The log contained one loader start and one init return of zero. The title
showed the candidate version. No development command listener was seen.
Offline Continue restored a disposable bound slot and connected to room
140114 as Vein. Script's 611014 produced one visible Map: Den of the Dead
row. Returning to title requested disconnect and showed the label again.
Quit Game closed the process and game log. An independent manifest check
verified the original saves, deployment and loader after restoration.

## Open

*   Windows 10 smoke, a clean-install trial and the outgoing AP icon on the
    candidate. The incoming map row uses its own icon. First binding used
    development controls in a separate trial.
*   The init-failure path (`gml_mod_init` nonzero or crashing): no case can make the linked mod's
    init fail, so the hook removal there is only reviewed.
*   Whether the game's delay-loaded DLLs or any system DLL the game loads import winmm by
    ordinal, or by a name outside `WinMM.Lib` (above).
*   game-mod-libs' public hook target (above).
*   Then the decision: the scope's loader item, AGENTS.md, README, the notes and the apworld setup
    guide, and the release preflight in `tools/release.py`, from `loader_check.py`'s `LAYOUT`.
