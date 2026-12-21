# Agent guide

Archipelago randomizer for Code Vein: a Windows x64 client mod (`src/`) and an apworld
(`apworld/`, planned). Read README.md first; it covers building.

## Layout

- `src/`: the client mod. `proxy_xinput1_3.cpp` is only the loader; mod code starts in
  `mod.cpp` on its own thread.
- `research/`: reverse-engineering findings as text (notes, symbol names, signatures). This is
  the source of truth; disassembler databases are rebuilt from it, never the other way round.
- `local/` (gitignored): game binary copies, Ghidra projects, generated SDKs, dumps.

## Rules

- Never commit game binaries or anything generated from them (Dumper-7 SDK output, databases).
- Prefer byte signatures over raw offsets, so findings survive game updates.
- The game uses a modified UE 4.18: verify engine-layout assumptions against the live game
  rather than trusting stock UE 4.18 source.
- Keep this repository free of any one developer's setup: no machine names, local paths or
  personal tooling. Builds must work with plain CMake on Windows.
- Never do real work in `DllMain` (loader lock): start a thread, as `mod.cpp` does.
