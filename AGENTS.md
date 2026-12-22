# Agent guide

Archipelago randomizer for Code Vein: a Windows x64 client mod (`src/`) and an apworld
(`apworld/`, planned). Read README.md first; it covers building.

## Layout

- `src/`: the client mod, `code-vein-ap.dll`. It exports the hot-reload contract (game-mod-libs) via
  `GML_MOD(on_init, on_shutdown)` in `mod.cpp`; it contains no loader of its own.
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
- The mod is reloaded while the game runs (game-mod-libs' hot-reload), so it must stay reloadable:
  - start threads in `on_init`, and stop *and wait for* them in `on_shutdown`;
  - hook only through the host (`host.hook`); undo anything patched by hand in `on_shutdown`;
  - keep state that must survive a reload in `host.state<T>()`: plain data, no pointers into the
    mod's own code or globals; reconnect sockets in `on_init` rather than keeping them.
- Log through the host (`host.info`/`host.error`), not to files of the mod's own.
- Don't add a `DllMain` that does work: everything starts from `on_init`.
