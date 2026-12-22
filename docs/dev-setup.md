# Development setup

Everything a contributor needs, from a fresh clone, for each kind of work. Building itself is in
the [README](../README.md#building); this file is what comes around it. Tools that don't exist yet
are marked with their issue (milestone **Dev setup**); replace the mark with the instructions when
the issue closes.

## What you need, by kind of work

| Work | Needs |
|---|---|
| Docs, planning, the apworld | this repository; Python 3 and Archipelago for the apworld |
| Mod code that you don't run | the build tools (README): Windows with Visual Studio 2022, or Linux/macOS with the Nix dev shell |
| Static analysis, tools | the game's files in `local/game/` ([below](#game-files-for-static-work)); a disassembler (Ghidra works well) |
| Anything `needs-game` | a Windows PC with Code Vein (Steam) installed, the loader and a dev build ([below](#running-a-dev-build)) |

You need your own copy of the game for anything that reads or runs it. The project never ships
or commits game files.

## The game

- **Build**: Steam, version **1.53.93354** (the current and only one we target so far). The game
  exe `CodeVein/Binaries/Win64/CodeVein-Win64-Shipping.exe` has SHA-256
  `8fa550fe00a8c28c8947a9511128c21924860be0bb4ebf5a09b8a6cf50e0e172` (from the co-op mod's
  write-up; confirm yours and note any difference in an issue).
- **Install folder**: `steamapps/common/CODE VEIN`.
- **Saves**: `%LOCALAPPDATA%\CodeVein\Saved\SaveGames\<account>\`. **Back them up before testing
  anything that writes to a save.** Save sets: #30.
- **Play offline** while testing (title screen network mode), so nothing reaches other players.

## Running a dev build

1. Install [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases) (x64)
   as `CodeVein/Binaries/Win64/winmm.dll`. Not its `xinput1_3.dll` build: it crashes this game.
2. Build a development preset (`cross` or `msvc`, README) and copy the contents of
   `build/<preset>/stage/` into the game folder. A deploy tool: #26.
3. Start the game. `scripts/hot-reload-host.asi` loads `scripts/code-vein-ap.dll`.
4. **The loop**: rebuild and copy the new `code-vein-ap.dll` over the old one; the host notices
   and reloads the mod in the running game. No restart, unless you changed the host itself.
5. **Logs**: `scripts/hot-reload-host.log` holds the host's and the mod's lines.
6. **Commands**: the host listens on `127.0.0.1:27050` (one line in, the reply until the
   connection closes): `status`, `reload`, `load`, `unload`, `log [lines]`. From PowerShell on the
   game's machine:

   ```powershell
   $c = [Net.Sockets.TcpClient]::new('127.0.0.1', 27050); $s = $c.GetStream()
   $w = [IO.StreamWriter]::new($s); $w.WriteLine('status'); $w.Flush()
   [IO.StreamReader]::new($s).ReadToEnd(); $c.Close()
   ```

   A small client for any machine: #27. Commands for the mod itself (give an item, set a flag,
   teleport): #28 and #8.

Uninstall by deleting `scripts/` and `winmm.dll`.

### When the game is on another machine

Build where you like (the `cross` preset builds on Linux and macOS), then get the stage onto the
game's machine with whatever you use (a file share, `scp`). The command port only listens on
localhost there: reach it through a tunnel (for example `ssh -L 27050:127.0.0.1:27050 <machine>`)
or run the command on that machine. If the machine is shared, take its lock first
([tracking](tracking.md#test-machines)).

## Game files for static work

Static analysis and the tools read the game's files, not the running game:

- `CodeVein/Binaries/Win64/CodeVein-Win64-Shipping.exe`
- `CodeVein/Content/Paks/*.pak`

Copy them into `local/game/` keeping that layout, and write the version and the exe's SHA-256 into
`local/game/VERSION`. `local/` is ignored by git; never commit anything from it.

What to know before opening the exe (details in `research/prior-art.md`):

- **No ASLR**: the image always loads at its preferred base, so addresses are stable within one
  build. Still record findings as signatures (tracking, Research notes).
- **Denuvo** moved many function bodies: the original address often holds a 5-byte `jmp` into a
  large `.code` section with ordinary compiler output. Follow the jump; signatures should match the
  body, not the stub.
- **No RTTI**: name classes through UE reflection (an object dump) rather than the exe.
- In Ghidra, a full auto-analysis of this exe takes long; analysing the functions you need is
  usually enough.
- Signatures checked offline against `local/game`: #29.

## Exploration tools (development only)

None of these are part of the mod or its releases; use them to find things, then record what you
found in `research/` as signatures or reflection paths.

- **Object dump / SDK**: [Dumper-7](https://github.com/Encryqed/Dumper-7) supports UE 4.18; inject
  it into the running game and write the SDK to `local/`. A public dump exists too
  ([RoeanAigis/CodeVein-SDK](https://github.com/RoeanAigis/CodeVein-SDK); `ProcessEvent` is vtable
  index `0x3F`). The mod's own dump: #5.
- **UE4SS** (live object browser, Lua console): v3.0.1 `experimental-latest` works on this game
  with `HookLoadMap = 0` in `UE4SS-settings.ini` (`1` crashes at the first map travel). Hooks on
  Blueprint-defined functions don't register here, and Lua hooks on some functions Blueprints call
  froze the game: explore with it, but don't design around its hooks. Remove it before testing the
  mod, so results aren't affected.
- **Cheat Engine** tables with signatures for health, Ichor and inventory exist (prior-art).
- **Hangs and crashes**: a watchdog and crash capture for dev builds: #33.
- **The co-op mod's tools** (`eight8pac/codevein-coop`, `tools/`, MIT): a pak reader, a Blueprint
  bytecode decompiler, exe scanners, a minidump reader. They have paths hard-coded for their
  author's machine; ours replace them as issues need them (#25 sets up `tools/`).

## Archipelago

- The client library's rules: game-mod-libs `archipelago/SPEC.md` (fetched into
  `build/<preset>/_deps/game-mod-libs-src/`).
- A local server and a scripted second player for testing without a real multiworld: #19.

## Checklist for a new contributor

- [ ] Clone, read AGENTS.md's "Start here".
- [ ] Build the `cross` or `msvc` preset (README).
- [ ] For static work: game files in `local/game/` with `VERSION`.
- [ ] For live work: the game, the loader, a dev build installed; saves backed up; the host's
      `status` answers.
- [ ] Pick a ready issue (tracking, "Picking work").
