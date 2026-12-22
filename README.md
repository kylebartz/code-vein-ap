# Code Vein Archipelago

An [Archipelago](https://archipelago.gg) multiworld randomizer for
[Code Vein](https://store.steampowered.com/app/678960/CODE_VEIN/) (PC, Steam).

**Status:** research. Nothing playable yet.

The project has two halves:

- **Client mod** (`src/`): a DLL loaded into the game that will connect to an Archipelago
  server, report location checks and grant received items. Today it loads and logs.
- **apworld** (`apworld/`, planned): the Archipelago game definition (items, locations, logic)
  used to generate seeds.

Code Vein runs on a modified Unreal Engine 4.18, so engine internals (GObjects, FName,
ProcessEvent) are located with our own signatures rather than off-the-shelf UE tooling.
Findings live in [`research/`](research/); what the randomizer will do, and in what order, is in
[`docs/scope.md`](docs/scope.md).

## Building

The mod is a Windows x64 DLL built with the MSVC ABI. CMake presets cover two ways to build it;
both stage the result under `build/<preset>/stage/`, laid out like the game folder.

- **Windows** (`msvc`), from a Visual Studio 2022 developer prompt:
  `cmake --workflow --preset msvc`
- **Linux or macOS** (`cross`): clang-cl and lld-link against Microsoft's CRT and Windows SDK.
  The Nix dev shell (`nix develop`, or direnv) provides all of it; it downloads the SDK under the
  [Microsoft Visual Studio license](https://visualstudio.microsoft.com/license-terms/mt644918/),
  which using the shell accepts (see `flake.nix`). Then: `cmake --workflow --preset cross`
  Without Nix, `xwin --accept-license splat --preserve-ms-arch-notation` makes the same SDK
  layout; point `WINSDK_DIR` at its output.

Those are development builds: they include the hot-reload host (below). `msvc-release` and
`cross-release` build the mod alone, without the host and its command port, for distribution.

The build fetches [game-mod-libs](https://github.com/kylebartz/game-mod-libs) (pinned in
`CMakeLists.txt`). Its hot-reload library provides the contract the mod exports, and the host
that reloads it during development. Its Archipelago library is the mod's client: connection,
saves, items and checks, following the rules in its
[specification](https://github.com/kylebartz/game-mod-libs/blob/main/archipelago/SPEC.md). To work on both at once, configure with
`-DFETCHCONTENT_SOURCE_DIR_GAME-MOD-LIBS=<your game-mod-libs checkout>`.

Format with `nix fmt`; `.clangd` points clangd at the cross build's `compile_commands.json`.

### Installing (development)

The mod (`code-vein-ap.dll`) is loader-agnostic: it exports the hot-reload contract
(`gml_mod_init`, `gml_mod_shutdown`) and nothing else. During development it is loaded like this:

1. [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (x64), installed as
   `CodeVein/Binaries/Win64/winmm.dll`, loads `.asi` files from `scripts/`. (Its `xinput1_3.dll`
   build crashes this game: the game looks XInput functions up by ordinal.)
2. `scripts/hot-reload-host.asi`, the hot-reload host from game-mod-libs, loads `scripts/code-vein-ap.dll` and reloads
   it whenever the file changes, so a rebuilt mod takes effect without restarting the game.
   It logs to `scripts/hot-reload-host.log` (the mod's messages included) and takes commands on
   `127.0.0.1:27050`.

Copy the contents of `build/<preset>/stage/` into the game folder (`steamapps/common/CODE VEIN`),
with the loader installed as above. Delete `scripts/` (and the loader) to uninstall.

How releases will be packaged for players is still to be decided.

The full development setup (the dev loop, the command port, game files for static analysis,
exploration tools) is in [docs/dev-setup.md](docs/dev-setup.md).

## Contributing

Work is tracked as [GitHub issues](https://github.com/kylebartz/code-vein-ap/issues) grouped by
milestone; [docs/tracking.md](docs/tracking.md) explains how to pick one, claim it and record what
you find. The plan is [docs/scope.md](docs/scope.md), progress is
[docs/coverage.md](docs/coverage.md), and what is known about the game is the research map in
[research/README.md](research/README.md). AGENTS.md's "Start here" is the short version.

## Repository rules

- Never commit game files or anything generated from them (binaries, SDK dumps, databases).
  Use the ignored `local/` directory for those.
- Findings (names, signatures, offsets, notes) are text and belong in `research/`.

## License

MIT, see [LICENSE](LICENSE).
