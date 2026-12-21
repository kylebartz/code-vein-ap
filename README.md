# Code Vein Archipelago

An [Archipelago](https://archipelago.gg) multiworld randomizer for
[Code Vein](https://store.steampowered.com/app/678960/CODE_VEIN/) (PC, Steam).

**Status:** research. Nothing playable yet.

The project has two halves:

- **Client mod** (`mod/`, planned): a DLL loaded into the game that connects to an Archipelago
  server, reports location checks and grants received items.
- **apworld** (`apworld/`, planned): the Archipelago game definition (items, locations, logic)
  used to generate seeds.

Code Vein runs on a modified Unreal Engine 4.18, so engine internals (GObjects, FName,
ProcessEvent) are located with our own signatures rather than off-the-shelf UE tooling.
Findings live in [`research/`](research/).

## Building

The mod targets Windows x64 with the MSVC ABI. Planned build paths, both via CMake presets:

- `windows-msvc`: Visual Studio 2022 on Windows (the primary path).
- `linux-clang-cl`: clang-cl + lld-link with the Windows SDK fetched by `xwin`, for
  cross-compiling from Linux.

## Repository rules

- Never commit game files or anything generated from them (binaries, SDK dumps, databases).
  Use the ignored `local/` directory for those.
- Findings (names, signatures, offsets, notes) are text and belong in `research/`.
