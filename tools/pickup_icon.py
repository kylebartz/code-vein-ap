"""Prepare the single pinned Archipelago pickup texture for offline import."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

_ROOT = Path(__file__).resolve().parents[1]
# Pin settings as well as both upstream files and the independent pixel reference.
# See assets/README.md. Never decode an unreviewed PNG.
_MANIFEST = "a21207d8e8c0de7687599b42fcb3427d12b6ffd68ff058334d4ca20aedba74c2"


def _paeth(left, above, corner):
    estimate = left + above - corner
    return min((left, above, corner), key=lambda value: abs(estimate - value))


def _pixels(png):
    """Decode only the reviewed non-interlaced RGBA8 stream and its four filters."""
    compressed = bytearray()
    offset = 8
    while offset < len(png):
        length = struct.unpack_from(">I", png, offset)[0]
        if png[offset + 4 : offset + 8] == b"IDAT":
            compressed.extend(png[offset + 8 : offset + 8 + length])
        offset += length + 12

    scanlines = bytearray(zlib.decompress(compressed))
    stride = 512 * 4
    previous = bytearray(stride)
    pixels = bytearray()
    for start in range(0, len(scanlines), stride + 1):
        method = scanlines[start]
        row = scanlines[start + 1 : start + stride + 1]
        for index, residual in enumerate(row):
            left = row[index - 4] if index >= 4 else 0
            if method == 1:
                predictor = left
            elif method == 2:
                predictor = previous[index]
            elif method == 4:
                predictor = _paeth(left, previous[index], previous[index - 4] if index >= 4 else 0)
            elif method == 0:
                predictor = 0
            else:
                raise ValueError("unexpected PNG filter")
            row[index] = (residual + predictor) & 255
        pixels.extend(row)
        previous = row

    pixels[0::4], pixels[2::4] = pixels[2::4], pixels[0::4]
    return pixels


def _check(name, data, digest):
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"{name}: SHA-256 mismatch")


def stage(source: Path, output: Path):
    """Build a new import folder or verify an existing one without overwriting it."""
    manifest = (source / "import.json").read_bytes().replace(b"\r\n", b"\n")
    _check("import.json", manifest, _MANIFEST)
    hashes = json.loads(manifest)["sha256"]
    png = (source / "icon.png").read_bytes()
    notice = (source / "LICENSE").read_bytes().replace(b"\r\n", b"\n")
    _check("icon.png", png, hashes["icon.png"])
    _check("LICENSE", notice, hashes["LICENSE"])

    pixels = _pixels(png)
    _check("T_Archipelago.bgra", pixels, hashes["T_Archipelago.bgra"])
    files = {
        "import.json": manifest,
        "icon.png": png,
        "LICENSE": notice,
        "T_Archipelago.bgra": pixels,
    }
    if not output.exists():
        output.mkdir(parents=True)
        for name, data in files.items():
            with (output / name).open("xb") as stream:
                stream.write(data)

    if output.is_symlink() or {path.name for path in output.iterdir()} != files.keys():
        raise ValueError(f"{output}: expected exactly {sorted(files)}")
    for name, data in files.items():
        path = output / name
        if path.is_symlink() or not path.is_file() or path.read_bytes() != data:
            raise ValueError(f"{path}: invalid staged file")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    output = _ROOT / "local" / "pickup-icon"
    try:
        stage(_ROOT / "assets" / "archipelago", output)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"Checked pickup texture inputs in {output}")


if __name__ == "__main__":
    main()
