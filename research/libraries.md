# Libraries and language level

What the mod builds on, decided by building each candidate on both toolchains (#36): the language
level, errors, Win32 resources, instruction decoding, the hooking backend, logging, tests and the
data tables. Each section gives the decision, then the evidence. Where a decision is game-mod-libs'
to apply, it is commented on kylebartz/game-mod-libs#8.

**Toolchains** (2026-12-22): the Nix dev shell's clang-cl 21.1.8 with the MSVC STL and CRT of Visual
Studio 17.14 (`_MSVC_STL_UPDATE 202503`), and MSVC 19.52.37032 (Visual Studio 2026, tools 14.52) on
GitHub's `windows-latest`. The two STLs differ by a year: what the mod uses must be in the older
one, the dev shell's. **How:** a scratch CMake project with the mod's flags (static CRT,
`/W4 /utf-8 /permissive- /Brepro`, Release), one small DLL or test program per candidate, built with
both compilers; the test programs ran on Windows (CI runs 51207663016 and 51211435775, on a
temporary branch). The project is not kept in the repository; its parts are described below so it
can be rebuilt. Sizes are Release builds, clang-cl then MSVC.

## Summary

| Topic | Decision | Applied by |
|---|---|---|
| Language level | **C++23** (`cxx_std_23` on the options target) | #40 |
| Errors | **`std::expected<T, E>`** with `[[nodiscard]]`; no fallback type needed | #40 |
| Win32 RAII | **our own minimal wrappers** (a handle, a scope exit), not WIL | #40, when first needed |
| Instruction decoding | **keep the hand-coded helpers**; Zydis when a signature needs more | none yet |
| Hooking backend | **safetyhook, with a guard for short functions** (the maintainer's decision) | game-mod-libs#8, then #45 |
| Logging | **`std::format`-style, checked at compile time** (gml::mod's only style since 0.3.0) | game-mod-libs#8, then #45 |
| Tests | **doctest**, in both repositories | #42, game-mod-libs#8 |
| Data tables | **generated C++ at build time** from `data/*.tsv`, by a CMake script | #21 (M5) |

## Language level: C++23

**Decision:** C++23 on both toolchains. Use `std::expected`, `std::span`, `std::jthread` (with
`std::stop_token`), `std::format` (through logging), `std::to_underlying`, `std::unreachable`,
`std::byteswap`, deducing `this`. Not in the dev shell's STL yet (MSVC 19.52's has them):
`std::flat_map`, `std::start_lifetime_as`.
`std::print` works but has no use in the mod (there is no console); tests may use it.

**Evidence:**

*   Feature-test macros, the same on both compilers: `__cpp_lib_expected 202211`,
    `__cpp_lib_format 202304`, `__cpp_lib_print 202406`, `__cpp_lib_span 202002`,
    `__cpp_lib_jthread 201911`, `__cpp_lib_to_underlying`, `__cpp_lib_byteswap`,
    `__cpp_lib_unreachable`, `__cpp_lib_generator`, `__cpp_lib_mdspan`,
    `__cpp_lib_ranges_enumerate`, `__cpp_lib_stacktrace`, `__cpp_explicit_this_parameter`,
    `__cpp_if_consteval`. `__cpp_lib_flat_map` (202511) and `__cpp_lib_start_lifetime_as` (202207)
    only on MSVC 19.52. CMake passes `-clang:-std=c++23` to clang-cl and `-std:c++23` to MSVC.
*   A program using each (`std::expected` with `and_then`/`transform`, `std::println`, a
    `std::jthread` stopped through its token, deducing `this`) builds and runs on both.
*   The mod itself (main at `0240cae`, standard raised from 20 to 23) builds with warnings as errors
    on both presets with clang-cl; current main (`7f54131`, `cxx_std_23` on `cvap_options`) on
    `cross-strict`, `cross-release` and `native`, and with MSVC 19.52 on `msvc-strict` and
    `msvc-release` (CI run 51218380146). game-mod-libs' targets build within it unchanged.

**Hot reload and `std::jthread`:** a `jthread` joins in its destructor, and a global one would be
destroyed while the DLL unloads, under the loader lock, where joining can deadlock. Threads are
started in `OnInit` and stopped and joined in `OnShutdown` explicitly (`request_stop`, `join`),
never left to static destruction (AGENTS.md, hot reload).

## Errors: `std::expected`

**Decision:** fallible functions return `std::expected<T, E>` and are `[[nodiscard]]`; no result
type of our own, since both toolchains have `<expected>` at C++23 (not at C++20: the switch to
C++23 comes first). The error types and the one helper for "engine not ticked yet" and timeouts
are #40's design.

## Win32 RAII: our own wrappers, not WIL

**Decision:** one small header of our own: an owning handle (null or `INVALID_HANDLE_VALUE` as its
empty value) and a scope exit. WIL would be the choice if the mod's Win32 use grows (COM, the
registry, many handle kinds).

**Evidence:** what `src/dev/diagnostics.cc` does by hand (a file for the minidump, a thread handle
while suspended, restoring page protection on every path), written with WIL v1.0.260126.7
(`wil/resource.h`) and with a 35-line wrapper of our own:

| | DLL size | compile (clang-cl, MSVC) |
|---|---|---|
| own wrappers | 92,160 B; 104,960 B | 0.26 s, 1.9 s |
| WIL | 138,752 B; 158,208 B | 0.72 s, 4.7 s |

WIL builds on both, including clang-cl against the case-sensitive splatted SDK. It brings its
error-reporting machinery (`result_macros.h`, fail-fast) for three call sites; the mod has under
ten handle uses.

## Instruction decoding: hand-coded until a signature needs more

**Decision:** keep `FollowJmp`/`FollowJmps` and the `kRip32` resolve. Take Zydis in the mod when a
signature needs what they don't do: an immediate after the displacement, or a jump other than
`E9`.

**Evidence:** the same two helpers on Zydis 4.1 (decoder) are right where the hand-coded rule is
wrong (a test with code bytes, run natively and on Windows):

*   `C6 05 disp32 imm8` (`mov byte [rip+x], imm`) and `81 3D disp32 imm32`: the `kRip32` rule
    (disp32 is the instruction's last field) is off by the immediate's size; Zydis computes the
    target from the decoded instruction.
*   `EB` (short `jmp`) and `FF 25` (`jmp [rip+x]`): not followed by hand.

None of today's three signatures needs either (`task sigscan` checks them against the exe). The
cost: Zydis' amalgamated source supports none of its `ZYDIS_DISABLE_*` switches (the build fails
without the formatter or the encoder), so it comes whole: the probe DLL is 634,880 B against
91,648 B with the hand-coded helpers (+543 KB; MSVC: 632,832 B against 104,448 B).

## Hooking backend: safetyhook, with a guard

**Done** (#45, 2026-12-23): game-mod-libs' host moved to safetyhook with the guard
(game-mod-libs 1a64f12), and to freeing a trampoline only once no thread can be in it (adfc864);
the mod is pinned past both. In the live game (Steam 1.53.93354) the Tick hook went in from the
waiter thread while the game ran, every development command and all eight in-game suites passed,
four hot reloads each unhooked and rehooked Tick without a fault (and the
`player` command's `IsDying` hook went in and came out with one), and `hang` and
`crash` still wrote their stack, minidump and exception log.

**Hook safety** (#55, 2026-12-23): the mod is pinned to game-mod-libs c965cbe. With it the host
writes each jump with the other threads suspended, moving a thread stopped in the patched bytes
into the trampoline (game-mod-libs#17). It never frees a removed hook's trampoline, so it no
longer waits 100 ms on unload, and it reports a stuck unhook (game-mod-libs#18). It also sets the
mod's original before it writes the jump (game-mod-libs#28), a fix this check led to: at 9653b79,
which has only the first two, the game crashed on the fourth hot reload. The reloaded Tick detour
ran on the game thread before `host.Hook` had returned and called a null original. The host
stored `*original` only after the jump was live, and resuming the game thread as soon as the jump
was written made that window wide. At c965cbe (Steam 1.53.93354), 17 hot reloads went through
without a fault, twelve of them back to back. The suites passed 8 of 8 after each of the six
checks and after `hang`. `hang` logged its stack and wrote a minidump, `crash` logged its stack
and UE wrote its dump, and the log had no other error. One case c965cbe leaves, a thread in a
callee reached by a call in a hooked function's first bytes returning into the middle of the jump,
was fixed after this pin (game-mod-libs#27, 2063d55): the host refuses such a hook and logs why.

**Call guard** (#56, 2026-12-23): the mod is pinned to game-mod-libs 375a7a3, which has that
refusal; no interface changed. In the game (Steam 1.53.93354) both of the mod's hooks were
accepted: Tick at load and after every reload, and the `player` command's `IsDying` hook before
and after six reloads. 15 hot reloads went through without a fault, five of them back to back.
The suites passed 8 of 8 after the 1st, 8th and 14th reloads, and after `hang`.
`hang` logged its stack and wrote a minidump, `crash` logged its stack and UE wrote its dump, the
log had no refusal and no error beyond theirs, and the saves were unchanged.

**CI only** (#64, 2026-12-24): the mod is pinned to game-mod-libs 05ca320. From 375a7a3 it
changes only game-mod-libs' own CI, tasks, presets and test registration (CTest runs the
fake-server cases one test each): no host or library source and no interface, so nothing new runs
in the game. The archive's hash was the same from two downloads.

**Recommendation** (as made, and taken): move game-mod-libs' host to safetyhook, and have the host
refuse a hook whose patch would run past the function's end into other code: it asks
`RtlLookupFunctionEntry` for the function's extent and compares it with the bytes safetyhook
replaced (`InlineHook::original_bytes()`), allowing only `int3`/`nop`/zero padding beyond it. The
reason is threads: this mod installs hooks while the game runs (the Tick hook from a waiter thread
while the game thread ticks), and hot reload removes them while it runs; there MinHook crashed in
every test and safetyhook held. The guard removes the one hazard safetyhook showed. Staying on
MinHook is the alternative if hooks are only ever installed before the game's threads use the
targets, which hot reload rules out.

**Evidence, static** (the Steam 1.53.93354 exe, mapped at its base `0x140000000` on Linux; every
function start in `.pdata`, 213,849 entries; each library's own trampoline builder asked about
each: MinHook 1.3.4's `CreateTrampolineFunction` with HDE64, safetyhook 0.8.0's
`InlineHook::create`, installed and removed):

*   The bodies the mod hooks (`ProcessEvent` `0x149F35790`, `AppGameEngine::Tick` `0x146922CF0`,
    `UGameEngine::Tick` `0x14EBE3C20`, `CharacterHelper:IsDying`'s native `0x147D7C160`): both hook
    all four.
*   MinHook builds a trampoline for 213,185 (99.69%), safetyhook for 213,833 (99.99%); there's no
    function only MinHook takes. Both refuse 12, none of them code (jump tables, fragments).
*   Of the 648 only safetyhook takes, 5 start with a VEX (AVX) instruction, which HDE64 can't
    decode: a real gap in MinHook, rare in this exe. Most of the rest are functions shorter than 5
    bytes (a `ret`) followed by other code: MinHook refuses them; safetyhook writes its 5-byte jump
    over the start of what follows (594 functions). At `0x140131D2C` (`F3 C3 CC CC | 40 53 ...`, a
    2-byte `rep ret`) it saves 6 bytes and overwrites the next function's `push rbx`. Empty UE
    virtual functions are exactly such functions: MinHook says no, safetyhook corrupts a neighbour.

**Evidence, at run time** (Windows, MSVC, each case in its own process):

| Case | MinHook | safetyhook |
|---|---|---|
| Hook a Denuvo-style `jmp` stub | ok | ok |
| Rip-relative first instruction | ok | ok |
| Short `jcc` in the first 5 bytes | ok | ok |
| VEX instruction in the prologue | refused (`MH_ERROR_UNSUPPORTED_FUNCTION`) | ok |
| 4-byte function, `int3` padding after | ok | ok |
| 4-byte function, another function right after | ok: patches above it (`EB F9`), the neighbour works | **installs `E9 .. .. .. .. 90 90`** over the neighbour, which crashes when called |
| Hook and unhook 300 times while 50 threads run the target (the detour doesn't use the trampoline) | **crashed** (access violation; about 15 min in, each cycle suspends 50 busy threads) | ok: 99.8 s, 1.33 billion calls, 0 wrong |
| The same, the detour calling the original | **crashed** | ok: 101.6 s, 1.57 billion calls, 0 wrong |
| The same, 2,000 cycles (run 1) | **crashed** | **crashed** after 7 s (illegal instruction) |

So safetyhook is far more robust when hooks change under running threads, but not proven immune;
MinHook failed every such run. Unhooking while a thread may be inside the detour is a race in any
backend: the host already never unmaps old mod code, and a mod should stop its callers first
where it can.

**Cost of a switch:** the probe host DLL is 700,928 B with safetyhook (it carries Zydis) against
109,056 B with MinHook (MSVC: 688,640 B against 113,664 B), and the host target needs C++23
(`std::expected` in safetyhook's API). The host is in development builds only (AGENTS.md), so its
size never reaches players. The C ABI (`hook`, `unhook`) stays as it is: the host keeps each
`InlineHook` by target and hands out its trampoline as the original.

## Logging: `std::format`-style, checked at compile time

**Decision:** the mod logs `std::format`-style (`host.info("hooked {} at {:#x}", name, address)`),
checked at compile time on both compilers. game-mod-libs keeps its C ABI (formatting stays on the
mod's side) and adds the style as an opt-in (`GML_MOD_FORMAT`), so existing printf users keep
building; its printf members get format attributes, which clang checks. The mod switches when
game-mod-libs has it (game-mod-libs#8), in one change; #40's typed handles then get
`std::formatter`s so they log as themselves.

**Done** (#45, 2026-12-23): `GML_MOD_FORMAT` is on `cvap_options`, so every file of the mod and
its tests logs the one way; addresses log as `{:016X}`, the text MSVC's `%p` gave. The dev
layer's `snprintf` and `swprintf` went to `std::format` too, so `cppcoreguidelines-pro-type-vararg`
is on with no findings (it was 38 findings of debt). The release DLL (cross-release, clang-cl) is
439,808 B.

game-mod-libs 0.3.0 (862c7b1, game-mod-libs#24) removed the printf mode: `std::format` is its only
style, so the mod no longer defines `GML_MOD_FORMAT`.

**Evidence:**

*   Format attributes on the printf members: the mod's current calls all pass `-Wformat` under
    clang-cl; a `uintptr_t` for `%p`, a `std::string` for `%s` and an extra argument are each
    reported. MSVC doesn't check user functions (only with `/analyze` and SAL), so printf calls are
    checked on one toolchain only.
*   A prototype of the opt-in (`mod.hpp` only, kept with the comment on game-mod-libs#8) passes its
    test natively (GCC, C++20 and C++23) and compiles under clang-cl; the test fails when the line
    is truncated one byte short. A leftover printf conversion (`"count %d"`), too few arguments, and
    a spec that doesn't fit the type (`{:d}` for a string) each fail to compile, naming the cause.
*   The mod converted (a script for 40 calls; two by hand: a format chosen at run time became an
    `if`, and one built with a macro), built with warnings as errors on both clang-cl presets at
    C++20 and at C++23: the release DLL grows from 209,920 B to 460,288 B (+250 KB: `std::format`'s
    machinery, once); the mod's sources compile in 10.4 s instead of 6.2 s (summed, 7 files).
*   The same in a probe with ten typical log lines: 116,224 B printf, 389,632 B format, 91,648 B
    without either (MSVC: 135,168 B, 384,000 B, 104,448 B).

## Tests: doctest

**Decision:** doctest (v2.5.3, one header) in both repositories. The mod's unit tests (#42) start on
it; game-mod-libs' `check.hpp` tests move to it there (game-mod-libs#8).

**Evidence:** the same five tests written once and built with each:

| | test exe (clang-cl; MSVC) | compile (clang-cl; MSVC) | on failure |
|---|---|---|---|
| `check.hpp` (game-mod-libs) | 143,360 B; 168,448 B | 0.33 s; 3.4 s | the expression's text |
| doctest 2.5.3 | 478,208 B; 459,776 B | 2.6 s; 14.9 s (with its implementation, once per test program) | the values, too |
| Catch2 3.16.1 | 920,064 B; 798,720 B | 0.8 s; 5.7 s, plus its 110-file library (107 s once on clang-cl) | the values, too |

`check.hpp` has no values on failure and no `REQUIRE` (a failed precondition carries on and may
crash), no subcases and no reporters. Catch2 builds a large library for the same features.
All three pass the same tests on Windows.

## Data tables: generated C++ at build time

**Decision:** the mod's lookups use generated `constexpr` arrays sorted by Archipelago ID,
with `static_assert` checks for order and uniqueness. The prototype used plain CMake generation.
The [shared generator](../data/README.md) now validates and projects the catalog with Python
for all three consumers. Building the runtime with the generated header is a consumer task.

**Evidence:** an 800-row location table (ID, name, kind, flag name), as a generated `constexpr`
array and as JSON embedded in the DLL and parsed at load with nlohmann/json 3.12:

| | DLL size (clang-cl; MSVC) | compile (clang-cl; MSVC) |
|---|---|---|
| generated `constexpr` | 167,424 B; 184,320 B | 0.37 s; 2.1 s |
| JSON + nlohmann | 341,504 B; 335,872 B | 2.1 s; 15.2 s |

The generated table can't fail at run time and is checked by the compiler. Embedding JSON needs a
byte array (MSVC refuses string literals over 64 KB). nlohmann/json comes only with
`gml::archipelago`, privately; since #76 `ap/` also includes the same pinned headers, from the
client's download, to read the room's options in `Connected.slot_data`, and the mod embeds no
JSON.

## Open

*   safetyhook's mid-function and VMT hooks weren't evaluated: the mod doesn't need them yet.
*   A CMake build of Zydis (with Zycore) supports `ZYDIS_MINIMAL_MODE` and the disable switches, and
    would be much smaller than the amalgamation; not measured.
*   safetyhook 0.8.0 was four days old when tested (2026-12-18); its thread-trapping fix is in it.
    Run 1's crash at 2,000 cycles wasn't analysed (no dump was kept).
