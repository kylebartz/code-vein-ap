"""Read-only UE 4.18 pak v4 input for the story audit.

Adapted from codevein-coop's pakv4.py at 9375e9d. See story-audit/LICENSE.

Copyright (c) 2026 eight8pac
License: MIT
"""

from dataclasses import dataclass
from pathlib import Path
import re
import struct
import zlib


def read_string(data: bytes, offset: int) -> tuple[str, int]:
    """Read an Unreal FString and return the next offset."""
    (length,) = struct.unpack_from("<i", data, offset)
    start = offset + 4
    end = start + (length if length >= 0 else -length * 2)
    if end > len(data):
        raise ValueError("truncated FString")
    encoding = "latin-1" if length >= 0 else "utf-16-le"
    return data[start:end].decode(encoding).removesuffix("\0"), end


@dataclass(frozen=True)
class Entry:
    offset: int
    size: int
    compression: int
    blocks: tuple[tuple[int, int], ...]
    encrypted: bool


class Pak:
    """Indexes an open, unencrypted v4 archive without extracting files."""

    def __init__(self, stream):
        self.stream = stream
        size = stream.seek(0, 2)
        if size < 45:
            raise ValueError("truncated pak footer")
        stream.seek(-45, 2)
        encrypted, magic, version, offset, length = struct.unpack("<BIiQQ", stream.read(25))
        if magic != 0x5A6F12E1 or version != 4:
            raise ValueError("expected UE4 pak version 4")
        if encrypted:
            raise ValueError("encrypted pak index")
        if offset + length > size - 45:
            raise ValueError("invalid pak index range")
        self.index_offset = offset
        stream.seek(offset)
        self.entries = self._read_index(stream.read(length))

    @staticmethod
    def _read_index(data):
        mount, offset = read_string(data, 0)
        (count,) = struct.unpack_from("<i", data, offset)
        offset += 4
        if count < 0:
            raise ValueError("invalid pak entry count")
        entries = {}
        for _ in range(count):
            name, offset = read_string(data, offset)
            start, _, size, compression = struct.unpack_from("<qqqi", data, offset)
            offset += 48  # Includes the entry hash.
            blocks = ()
            if compression:
                (block_count,) = struct.unpack_from("<i", data, offset)
                offset += 4
                if block_count < 0:
                    raise ValueError("invalid pak block count")
                blocks = tuple(struct.iter_unpack("<qq", data[offset : offset + 16 * block_count]))
                offset += 16 * block_count
            encrypted = bool(data[offset])
            offset += 5  # Encryption flag and compression block size.
            path = (mount + name).removeprefix("../../../")
            entries[path] = Entry(start, size, compression, blocks, encrypted)
        return entries

    def read(self, entry: Entry) -> bytes:
        if entry.encrypted:
            raise ValueError("encrypted pak entry")
        if entry.compression == 0:
            start = entry.offset + 53  # Serialized v4 header for a stored entry.
            if entry.offset < 0 or not start <= start + entry.size <= self.index_offset:
                raise ValueError("invalid stored entry range")
            self.stream.seek(start)
            data = self.stream.read(entry.size)
        elif entry.compression == 1:  # Zlib, with absolute block offsets in v4.
            if entry.size < 0:
                raise ValueError("negative uncompressed entry size")
            decoded = bytearray()
            for start, end in entry.blocks:
                if not 0 <= entry.offset <= start < end <= self.index_offset:
                    raise ValueError("invalid compressed block range")
                self.stream.seek(start)
                decoded.extend(zlib.decompress(self.stream.read(end - start)))
            data = bytes(decoded)
        else:
            raise ValueError(f"unsupported pak compression method {entry.compression}")
        if len(data) != entry.size:
            raise ValueError("pak entry size mismatch")
        return data


def pak_order(path: Path) -> tuple[int, int, str]:
    """Mount base paks first, then patches in numeric order, for stock game paks."""
    name = path.stem.lower()
    patch = re.search(r"(?:_(\d+))?_p$", name)
    if patch:
        return 1, int(patch[1] or 0), name
    return 0, 0, name
