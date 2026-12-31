# Pickup icon

These are the inputs for Archipelago's standard app icon on outbound pickup rows (#135).
The source files are from
[Archipelago 0.6.8](https://github.com/ArchipelagoMW/Archipelago/tree/54803be064fc7e80c4628777ed0b46a9390f255f),
commit `54803be064fc7e80c4628777ed0b46a9390f255f`.

| Local file | Upstream Git blob | SHA-256 (LF for text) |
|---|---|---|
| [archipelago/icon.png](archipelago/icon.png) | [data/icon.png](https://github.com/ArchipelagoMW/Archipelago/blob/54803be064fc7e80c4628777ed0b46a9390f255f/data/icon.png) | `55b8e964106cde2f52839e9bb5cdcceb95e427dce00a71892b116c91118e9273` |
| [archipelago/LICENSE](archipelago/LICENSE) | [LICENSE](https://github.com/ArchipelagoMW/Archipelago/blob/54803be064fc7e80c4628777ed0b46a9390f255f/LICENSE) | `f66c14cec56600dec0a63c5dc14d9fe3dc4efbcdfbf34b100b6fcf1f1e3ded00` |

The upstream tree has no separate license in `data/`. Its root MIT license applies.
Keep the complete file with the image and any distribution of the texture, including
the copyright lines for LLCoolDave, Berserker66, CaitSith2 and LegendaryLinux and
the permission notice. Website branding has separate terms and is excluded.

## Import inputs

Run `task pickup-icon` with Python 3.11 or newer. The original
[import manifest](archipelago/import.json) lists the two upstream inputs and describes
one UI texture. The importer pins the manifest and verifies the files
before decoding. Only the text files have CRLF normalized to LF.

The private `local/pickup-icon/` folder holds those three files and
`T_Archipelago.bgra`, a single 512 × 512 surface. Each row is 2,048 bytes, top first,
with blue, green, red and straight alpha bytes per pixel. There is no header, padding,
color conversion or resampling. A second run compares every byte and rejects missing
or extra files. Move aside a stale or interrupted stage before rebuilding.

For an independent reference, decode the pinned PNG with libpng 1.6.59's simplified
API using `PNG_FORMAT_BGRA`, no background and default row stride. The 1,048,576
bytes had SHA-256 `9f80e79ac3099b1ab5016b83576bab0d702f23da833e646a4a18e09157782702`.
The importer matched byte for byte. Libpng warned `iCCP: duplicate`. Both profiles
inflate to identical bytes. Preserve the upstream PNG and compare any future import
against this buffer, including transparent pixels.

CMake builds `CodeVeinAP-WindowsNoEditor.pak` from the checked inputs. Both `task deploy`
and the mod ZIP include it under `CodeVein/Content/Paks/` and install the full icon
license and library notices in `THIRD-PARTY-NOTICES.txt` beside the DLL.
See [packaging and Steam evidence](../research/native-ui.md#a-texture-package-135).
No game files, editor, libpng dependency or network access are needed.
