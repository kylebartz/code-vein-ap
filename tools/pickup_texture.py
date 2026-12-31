"""Write the Archipelago pickup texture as a cooked UE 4.18 package in a v4 pak.

Development input for #135 (research/native-ui.md, "A texture package"). The package holds one
never-streamed, single-mip PF_B8G8R8A8 UI texture, laid out as the game's cooked stock UI
textures are: unversioned, editor-only data filtered, payload inline. It is written from the
format alone; no game file is read. The pixels are the surface that task pickup-icon stages and
checks against libpng (assets/README.md).
"""

import argparse
import hashlib
from pathlib import Path
import struct
import tempfile

import pickup_icon

_ROOT = Path(__file__).resolve().parents[1]
# T_Archipelago.bgra, decoded by libpng 1.6.59 (assets/README.md).
SURFACE_SHA256 = "9f80e79ac3099b1ab5016b83576bab0d702f23da833e646a4a18e09157782702"
# The upstream MIT notice that ships with it, as task pickup-icon stages it (assets/README.md).
LICENSE_SHA256 = "f66c14cec56600dec0a63c5dc14d9fe3dc4efbcdfbf34b100b6fcf1f1e3ded00"
SIZE = 512
PACKAGE = "/Game/CodeVeinAP/T_Archipelago"
OBJECT = "T_Archipelago"
PAK = "CodeVeinAP-WindowsNoEditor.pak"
# Shipped beside the mod's DLL in scripts/: what the release holds from others, and its terms.
NOTICES = "THIRD-PARTY-NOTICES.txt"
NOTICES_HEADER = b"""\
Third-party notices for Code Vein Archipelago (code-vein-ap)

The Archipelago icon in CodeVein/Content/Paks/CodeVeinAP-WindowsNoEditor.pak is data/icon.png
of Archipelago 0.6.8 (https://github.com/ArchipelagoMW/Archipelago, commit
54803be064fc7e80c4628777ed0b46a9390f255f), used under the MIT License:

"""
MOUNT = "../../../CodeVein/Content/"

_TAG = 0x9E2A83C1
_PAK_MAGIC = 0x5A6F12E1
_PKG_FILTER_EDITOR_ONLY = 0x80000000
_RF_PUBLIC_STANDALONE_TRANSACTIONAL = 0x1 | 0x2 | 0x8
_BULKDATA_SINGLE_USE_FORCE_INLINE = 0x08 | 0x40
_EXPORT_SIZE = 104


def _crc_table(polynomial, reflected):
    table = []
    for index in range(256):
        crc = index if reflected else index << 24
        for _ in range(8):
            if reflected:
                crc = (crc >> 1) ^ polynomial if crc & 1 else crc >> 1
            else:
                crc = (crc << 1) ^ polynomial if crc & 0x80000000 else crc << 1
                crc &= 0xFFFFFFFF
        table.append(crc)
    return table


_MSB_TABLE = _crc_table(0x04C11DB7, reflected=False)
_LSB_TABLE = _crc_table(0xEDB88320, reflected=True)


def non_case_hash(name):
    """FCrc::Strihash_DEPRECATED of an ANSI name, as cooked name tables store it."""
    value = 0
    for byte in name.upper().encode("ascii"):
        value = ((value >> 8) & 0x00FFFFFF) ^ _MSB_TABLE[(value ^ byte) & 0xFF]
    return value & 0xFFFF


def case_hash(name):
    """FCrc::StrCrc32 of a name, each character taken as four bytes, low 16 bits."""
    crc = 0xFFFFFFFF
    for char in name:
        code = ord(char)
        for _ in range(4):
            crc = (crc >> 8) ^ _LSB_TABLE[(crc ^ code) & 0xFF]
            code >>= 8
    return (crc ^ 0xFFFFFFFF) & 0xFFFF


def _fstring(text):
    data = text.encode("ascii") + b"\0"
    return struct.pack("<i", len(data)) + data


class _Names:
    """The package's name table and its FName references (number 0)."""

    def __init__(self, names):
        self.names = sorted(set(names), key=str.lower)
        self._index = {name: index for index, name in enumerate(self.names)}

    def __call__(self, name):
        return struct.pack("<ii", self._index[name], 0)

    def table(self):
        return b"".join(
            _fstring(name) + struct.pack("<HH", non_case_hash(name), case_hash(name))
            for name in self.names
        )


def _properties(names, size, lighting_guid):
    def tag(name, kind, length, extra=b""):
        # Name, type, size, array index, the type's extra fields, no property GUID.
        return names(name) + names(kind) + struct.pack("<ii", length, 0) + extra + b"\0"

    def byte_enum(name, enum, value):
        return tag(name, "ByteProperty", 8, names(enum)) + names(value)

    return b"".join(
        [
            tag("ImportedSize", "StructProperty", 8, names("IntPoint") + bytes(16))
            + struct.pack("<ii", size, size),
            byte_enum("AddressX", "TextureAddress", "TA_Clamp"),
            byte_enum("AddressY", "TextureAddress", "TA_Clamp"),
            tag("LightingGuid", "StructProperty", 16, names("Guid") + bytes(16)) + lighting_guid,
            tag("NeverStream", "BoolProperty", 0, b"\x01"),
            byte_enum("CompressionSettings", "TextureCompressionSettings", "TC_EditorIcon"),
            byte_enum("LODGroup", "TextureGroup", "TEXTUREGROUP_UI"),
            names("None"),
        ]
    )


def _body(names, size, bgra, header_size, lighting_guid):
    """UTexture2D's cooked export: properties, then one platform's data with inline mip 0."""
    # No object GUID; UTexture and UTexture2D strip flags; bCooked.
    head = _properties(names, size, lighting_guid) + struct.pack("<iHHi", 0, 1, 1, 1)
    head += names("PF_B8G8R8A8")
    platform = struct.pack("<iii", size, size, 1) + _fstring("PF_B8G8R8A8")
    platform += struct.pack("<iii", 0, 1, 1)  # First mip, mip count, mip 0 cooked.
    bulk_at = header_size + len(head) + 4 + len(platform)
    payload_at = bulk_at + 20
    end_at = payload_at + len(bgra) + 8
    return b"".join(
        [
            head,
            struct.pack("<i", end_at),  # Skip offset: the end of this platform's data.
            platform,
            struct.pack(
                "<Iiiq", _BULKDATA_SINGLE_USE_FORCE_INLINE, len(bgra), len(bgra), payload_at
            ),
            bgra,
            struct.pack("<ii", size, size),
            names("None"),  # No further platform.
        ]
    )


def package(bgra, package_name=PACKAGE, object_name=OBJECT, size=SIZE):
    """Return the .uasset and .uexp of one square texture from straight BGRA8 rows."""
    if len(bgra) != size * size * 4:
        raise ValueError("surface size does not match the texture")
    seed = hashlib.sha256(package_name.encode("ascii") + bytes(bgra)).digest()
    package_guid, lighting_guid = seed[:16], seed[16:]
    names = _Names(
        [
            package_name,
            object_name,
            "/Script/CoreUObject",
            "/Script/Engine",
            "Class",
            "Package",
            "Texture2D",
            "Default__Texture2D",
            "None",
            "PF_B8G8R8A8",
            "ImportedSize",
            "IntPoint",
            "StructProperty",
            "AddressX",
            "AddressY",
            "ByteProperty",
            "TextureAddress",
            "TA_Clamp",
            "LightingGuid",
            "Guid",
            "NeverStream",
            "BoolProperty",
            "CompressionSettings",
            "TextureCompressionSettings",
            "TC_EditorIcon",
            "LODGroup",
            "TextureGroup",
            "TEXTUREGROUP_UI",
        ]
    )
    name_table = names.table()
    # Class package, class name, outer, object name. Indices -1, -2, -3.
    imports = b"".join(
        [
            names("/Script/CoreUObject")
            + names("Class")
            + struct.pack("<i", -2)
            + names("Texture2D"),
            names("/Script/CoreUObject")
            + names("Package")
            + struct.pack("<i", 0)
            + names("/Script/Engine"),
            names("/Script/Engine")
            + names("Texture2D")
            + struct.pack("<i", -2)
            + names("Default__Texture2D"),
        ]
    )
    # The export's class and class default object are serialized before it is created.
    preload = struct.pack("<ii", -1, -3)

    def summary(header_size, name_at, import_at, export_at, bulk_start):
        depends_at = export_at + _EXPORT_SIZE
        registry_at = depends_at + 4
        return b"".join(
            [
                struct.pack("<Iiiiii", _TAG, -7, 0, 0, 0, 0),  # Unversioned, no custom versions.
                struct.pack("<i", header_size),
                _fstring("None"),
                struct.pack("<I", _PKG_FILTER_EDITOR_ONLY),
                struct.pack("<iiii", len(names.names), name_at, 0, 0),
                struct.pack("<iiii", 1, export_at, 3, import_at),
                struct.pack("<iiiii", depends_at, 0, 0, 0, 0),
                package_guid,
                struct.pack("<iii", 1, 1, len(names.names)),  # One generation.
                (struct.pack("<HHHI", 0, 0, 0, 0) + _fstring("")) * 2,  # Engine versions.
                struct.pack("<IiIi", 0, 0, case_hash(package_name), 0),
                struct.pack("<iqii", registry_at, bulk_start, 0, 0),
                struct.pack("<ii", len(preload) // 4, registry_at + 4),
            ]
        )

    name_at = len(summary(0, 0, 0, 0, 0))
    import_at = name_at + len(name_table)
    export_at = import_at + len(imports)
    header_size = export_at + _EXPORT_SIZE + 8 + len(preload)

    body = _body(names, size, bgra, header_size, lighting_guid)
    uexp = body + struct.pack("<I", _TAG)
    export = b"".join(
        [
            struct.pack("<iiii", -1, 0, -3, 0),  # Class, super, template, outer.
            names(object_name),
            struct.pack("<Iqq", _RF_PUBLIC_STANDALONE_TRANSACTIONAL, len(body), header_size),
            struct.pack("<iii", 0, 0, 0),
            bytes(16),
            struct.pack("<Iii", 0, 1, 1),  # Not always loaded for editor game, an asset.
            struct.pack("<iiiii", 0, 0, 0, len(preload) // 4, 0),
        ]
    )
    head = summary(header_size, name_at, import_at, export_at, header_size + len(body))
    uasset = head + name_table + imports + export + struct.pack("<ii", 0, 0) + preload
    if len(head) != name_at or len(uasset) != header_size or len(export) != _EXPORT_SIZE:
        raise AssertionError("package layout")
    return uasset, uexp


def pak(files, mount=MOUNT):
    """Return a v4 pak of stored, unencrypted entries, each with its SHA-1, in order."""
    data = bytearray()
    index = bytearray(_fstring(mount) + struct.pack("<i", len(files)))
    for name, contents in files:
        digest = hashlib.sha1(contents).digest()
        size = len(contents)

        def entry(offset, size=size, digest=digest):
            # Offset, size, uncompressed size, no compression, hash, unencrypted, block size.
            return struct.pack("<qqqi", offset, size, size, 0) + digest + b"\0" + bytes(4)

        offset = len(data)
        data += entry(0) + contents  # The header copy before the data names no offset.
        index += _fstring(name) + entry(offset)
    index_at = len(data)
    data += index
    data += struct.pack("<BIiqq", 0, _PAK_MAGIC, 4, index_at, len(index))
    data += hashlib.sha1(index).digest()
    return bytes(data)


def build(stage, output):
    """Write the pak and the notices that go with it from a checked pickup-icon stage."""
    bgra = (stage / "T_Archipelago.bgra").read_bytes()
    if hashlib.sha256(bgra).hexdigest() != SURFACE_SHA256:
        raise ValueError("staged surface is not the checked T_Archipelago.bgra")
    notice = (stage / "LICENSE").read_bytes()
    if hashlib.sha256(notice).hexdigest() != LICENSE_SHA256:
        raise ValueError("staged LICENSE is not the checked upstream notice")
    uasset, uexp = package(bgra)
    folder = PACKAGE.removeprefix("/Game/")
    contents = pak([(f"{folder}.uasset", uasset), (f"{folder}.uexp", uexp)])
    output.mkdir(parents=True, exist_ok=True)
    (output / PAK).write_bytes(contents)
    (output / NOTICES).write_bytes(NOTICES_HEADER + notice)
    return output / PAK


def build_from_assets(assets, output):
    """Stage the licensed inputs as task pickup-icon does, in a scratch folder, then build."""
    with tempfile.TemporaryDirectory() as folder:
        stage = Path(folder) / "stage"
        pickup_icon.stage(assets, stage)
        return build(stage, output)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--stage", type=Path, default=_ROOT / "local" / "pickup-icon")
    # The build's way in (src/CMakeLists.txt): from the repository's assets, staged on the fly.
    parser.add_argument("--assets", type=Path, help="stage from this assets/archipelago instead")
    parser.add_argument("--output", type=Path, default=_ROOT / "local" / "pickup-texture")
    args = parser.parse_args()
    try:
        if args.assets:
            path = build_from_assets(args.assets, args.output)
        else:
            path = build(args.stage, args.output)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"Wrote {path} ({PACKAGE}.{OBJECT})")


if __name__ == "__main__":
    main()
