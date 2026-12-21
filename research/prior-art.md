# Prior art

What exists already, checked 2026-12-21.

## Our own

- `notes-2025.txt`: class names and call flows from hooking ProcessEvent (see `research/README.md`).
- 2025 IDA database (kept locally, not in git): IDA's automatic analysis only. Its names are
  string labels (`aUobject…`) and exported Wwise symbols; the type library holds IDA's defaults.
  No engine function was named by hand (`ProcessEvent`, `SpawnContents`, `ItemComponent` don't
  appear), so a fresh Ghidra analysis supersedes it.

## Community

- [AmionSky/cvmodtool](https://github.com/AmionSky/cvmodtool) (GPL-3.0): builds Code Vein
  content mods with a stock **UE 4.18** editor and packs them into `~mods` .pak files. Its
  `extensions` module (by SkacikPL) is a partial C++ reconstruction of the game's own
  `/Script/Extensions` module: enums (`ECharacterDownType`, `ECharacterActionNPCType`, …) and
  `UCharacterHelper` functions (`GetCharacterName`, `AddExp`, `BuddySpawn`, …). Useful as a
  reference for names and signatures of the classes our notes hook; link to it, don't copy it.
- Cheat Engine table "Code Vein v1.2" by Foxoverload (updated 2023-12), on
  [GamePressure](https://www.gamepressure.com/download/code-vein-cheat-table-v12-mod/zf14b3e).
  Not downloaded yet; may contain byte patterns for the player/inventory.
- DLL mods on Nexus load through proxy DLLs in `CodeVein/Binaries/Win64` (an FXAA mod ships a
  `dinput8.dll`; another uses `dsound.dll` plugins), so a proxy-DLL loader works for this game.
- UE4SS: no evidence it supports Code Vein (the "UE4SS for VEIN" package on Nexus is a different
  game). UEDumper supports UE 4.19+ only; Dumper-7 covers 4.18.

No public SDK dump or GObjects/GNames/ProcessEvent offsets for Code Vein were found.

The game's EULA forbids reverse engineering and modifying its code and assets; keep the project
to interoperability (a randomizer client) and never redistribute game files.
