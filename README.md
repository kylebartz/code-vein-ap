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
Findings live in [`research/`](research/).

## Building

The mod is a Windows x64 DLL built with the MSVC ABI. CMake presets cover two ways to build it;
both stage the result under `build/<preset>/stage/`, laid out like the game folder.

- **Windows** (`msvc`), from a Visual Studio 2022 developer prompt:
  `cmake --workflow --preset msvc`
- **Linux or macOS** (`cross`): clang-cl and lld-link against Microsoft's CRT and Windows SDK.
  The Nix dev shell (`nix develop`, or direnv) provides all of it, but only once you accept the
  [Microsoft Visual Studio license](https://visualstudio.microsoft.com/license-terms/mt644918/)
  by setting `microsoftVisualStudioLicenseAccepted = true` in `flake.nix`. Then:
  `cmake --workflow --preset cross`
  Without Nix, `xwin --accept-license splat --preserve-ms-arch-notation` makes the same SDK
  layout; point `WINSDK_DIR` at its output.

### Installing

Copy the contents of `build/<preset>/stage/` into the game folder
(`steamapps/common/CODE VEIN`). The mod is `CodeVein/Binaries/Win64/xinput1_3.dll`: the game
loads a DLL of that name from its own folder, and this one passes XInput through to the real one.
It writes `code-vein-ap.log` next to itself. Delete the DLL to uninstall.

## Repository rules

- Never commit game files or anything generated from them (binaries, SDK dumps, databases).
  Use the ignored `local/` directory for those.
- Findings (names, signatures, offsets, notes) are text and belong in `research/`.

## License

MIT, see [LICENSE](LICENSE).
