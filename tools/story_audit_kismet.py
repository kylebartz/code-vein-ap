"""Cooked Code Vein package tables and Kismet operands.

Adapted from codevein-coop's storyscan.py and kismetdump.py at 9375e9d.
See story-audit/LICENSE. Layout and opcodes are for the game's UE 4.18 build.

Copyright (c) 2026 eight8pac
License: MIT
"""

from dataclasses import dataclass
import json
import struct

from story_audit_pak import read_string


@dataclass(frozen=True)
class Export:
    class_index: int
    outer: int
    name: str
    size: int
    offset: int


class Package:
    """Package header tables used by a cooked UFunction."""

    def __init__(self, data: bytes):
        if data[:4] != b"\xc1\x83\x2a\x9e":
            raise ValueError("expected a UE4 package")
        (custom_versions,) = struct.unpack_from("<i", data, 20)
        if custom_versions < 0:
            raise ValueError("invalid custom version count")
        offset = 24 + custom_versions * 20
        (self.header_size,) = struct.unpack_from("<i", data, offset)
        _, offset = read_string(data, offset + 4)
        names, name_offset, _, _, exports, export_offset, imports, import_offset = (
            struct.unpack_from("<8i", data, offset + 4)
        )
        for count, start, width in (
            (names, name_offset, 8),
            (exports, export_offset, 104),
            (imports, import_offset, 28),
        ):
            if min(count, start) < 0 or start + count * width > self.header_size:
                raise ValueError("invalid package table range")
        self.names = []
        for _ in range(names):
            name, name_offset = read_string(data, name_offset)
            name_offset += 4  # Cooked name hashes.
            self.names.append(name)
        if not name_offset <= self.header_size <= len(data):
            raise ValueError("invalid package header size")

        self.imports = []
        for index in range(imports):
            start = import_offset + index * 28
            (outer,) = struct.unpack_from("<i", data, start + 16)
            self.imports.append((self.name(data, start + 20), outer))
        self.exports = []
        for index in range(exports):
            start = export_offset + index * 104
            class_index, _, _, outer = struct.unpack_from("<4i", data, start)
            size, offset = struct.unpack_from("<qq", data, start + 28)
            self.exports.append(
                Export(class_index, outer, self.name(data, start + 16), size, offset)
            )

    def name(self, data: bytes, offset: int) -> str:
        index, number = struct.unpack_from("<ii", data, offset)
        if not 0 <= index < len(self.names) or number < 0:
            raise ValueError(f"invalid FName ({index}, {number})")
        return f"{self.names[index]}_{number - 1}" if number else self.names[index]

    def reference(self, index: int) -> str:
        if index < 0 and -index <= len(self.imports):
            return self.imports[-index - 1][0]
        if index > 0 and index <= len(self.exports):
            return self.exports[index - 1].name
        if index == 0:
            return "null"
        raise ValueError(f"invalid package index {index}")

    def owner(self, index: int) -> str:
        if index < 0 and -index <= len(self.imports):
            return self.reference(self.imports[-index - 1][1])
        if index > 0 and index <= len(self.exports):
            return self.reference(self.exports[index - 1].outer)
        return ""

    def script(self, data: bytes, offset: int, size: int) -> tuple[int, bytes]:
        """Return a UFunction's on-disk script offset and isolated bytecode."""
        if offset < 0 or size < 0 or offset + size > len(data):
            raise ValueError("function export outside package data")
        body = data[offset : offset + size]
        cursor = self.skip_properties(body)
        # SuperStruct, followed by the cooked children array of package indices.
        (children,) = struct.unpack_from("<i", body, cursor + 8)
        if children < 0:
            raise ValueError("negative function child count")
        cursor += 12 + 4 * children
        _, disk_size = struct.unpack_from("<ii", body, cursor)
        cursor += 8
        if disk_size < 0 or cursor + disk_size > size:
            raise ValueError(f"invalid function script size {disk_size}")
        return offset + cursor, body[cursor : cursor + disk_size]

    def skip_properties(self, data: bytes) -> int:
        offset = 0
        tag_extras = {
            "StructProperty": 24,
            "BoolProperty": 1,
            "ByteProperty": 8,
            "EnumProperty": 8,
            "ArrayProperty": 8,
            "SetProperty": 8,
            "MapProperty": 16,
        }
        while self.name(data, offset) != "None":
            tag = self.name(data, offset + 8)
            (size,) = struct.unpack_from("<i", data, offset + 16)
            if size < 0:
                raise ValueError("negative property size")
            offset += 24 + tag_extras.get(tag, 0)
            offset += 1 + (16 if data[offset] else 0)
            offset += size
        return offset + 8


@dataclass(frozen=True)
class Call:
    offset: int
    callee: str
    owner: str
    arguments: list[tuple[int, str]]


NAME_CALLS = frozenset({0x1B, 0x45})
INDEX_CALLS = frozenset({0x1C, 0x46, 0x68})


class Decoder:
    """Walk expressions in serialization order and retain complete call operands."""

    def __init__(self, package: Package, script: bytes, targets):
        self.package = package
        self.script = script
        self.targets = targets
        self.offset = 0
        self.calls: list[Call] = []

    def decode(self):
        if not self.script:
            return
        while self.offset < len(self.script):
            if self.script[self.offset] == 0x53:  # EX_EndOfScript
                if self.offset + 1 != len(self.script):
                    raise ValueError("trailing bytes after EX_EndOfScript")
                return
            self.expression()
        raise ValueError("missing EX_EndOfScript")

    def read(self, fmt):
        values = struct.unpack_from("<" + fmt, self.script, self.offset)
        self.offset += struct.calcsize("<" + fmt)
        return values[0] if len(values) == 1 else values

    def name(self):
        name = self.package.name(self.script, self.offset)
        self.offset += 8
        return name

    def reference(self):
        return self.package.reference(self.read("i"))

    def string(self, wide):
        start = self.offset
        if wide:
            while self.read("H"):
                pass
            return self.script[start : self.offset - 2].decode("utf-16-le")
        end = self.script.index(0, start)
        self.offset = end + 1
        return self.script[start:end].decode("latin-1")

    def until(self, terminator):
        values = []
        while self.script[self.offset] != terminator:
            opcode = self.script[self.offset]
            values.append((opcode, self.expression()))
        self.offset += 1
        return values

    def call(self, offset, callee, owner=""):
        args = self.until(0x16)  # EX_EndFunctionParms
        if callee in self.targets:
            self.calls.append(Call(offset, callee, owner, args))
        qualified = f"{owner}.{callee}" if owner else callee
        operands = ", ".join(value for _, value in args)
        return f"{qualified}({operands})"

    def elements(self, terminator):
        return ", ".join(value for _, value in self.until(terminator))

    # The opcode grammar is a flat dispatch. Its branches mirror Kismet's serialized tokens.
    # pylint: disable-next=too-many-branches,too-many-return-statements,too-many-statements
    def expression(self):
        offset = self.offset
        token = self.read("B")
        if token in NAME_CALLS:
            return self.call(offset, self.name())
        if token in INDEX_CALLS:
            index = self.read("i")
            return self.call(offset, self.package.reference(index), self.package.owner(index))
        if token in (0x00, 0x01, 0x02, 0x20, 0x48):
            return self.reference()
        if token in (0x04, 0x4E, 0x4F, 0x51, 0x5D, 0x67):
            return self.expression()
        if token in (0x06, 0x4C, 0x5B):
            return str(self.read("I"))
        if token in (0x07, 0x18):
            self.read("I")
            return self.expression()
        if token == 0x09:
            self.read("HB")
            return self.expression()
        if token == 0x0F:
            self.read("i")
        if token in (0x0F, 0x14, 0x43, 0x44, 0x5C, 0x5F, 0x60, 0x62):
            return f"{self.expression()} op_{token:02x} {self.expression()}"
        if token in (0x12, 0x19, 0x1A):
            context = self.expression()
            self.read("Ii")
            return f"{context}.{self.expression()}"
        if token in (0x13, 0x2E, 0x52, 0x54, 0x55):
            return f"Cast<{self.reference()}>({self.expression()})"
        if token in CONSTANTS:
            return CONSTANTS[token]
        if token in NUMBERS:
            return str(self.read(NUMBERS[token]))
        if token in (0x1F, 0x34):
            return json.dumps(self.string(wide=token == 0x34), ensure_ascii=False)
        if token == 0x21:
            return repr(self.name())
        if token in (0x22, 0x23, 0x2B):
            return str(self.read("10f" if token == 0x2B else "3f"))
        if token == 0x29:
            return self.text()
        if token == 0x2F:
            name = self.reference()
            self.read("i")
            return f"{name}{{{self.elements(0x30)}}}"
        if token == 0x31:
            return f"{self.expression()} = [{self.elements(0x32)}]"
        if token == 0x38:
            conversion = self.read("B")
            return f"conversion_{conversion:02x}({self.expression()})"
        if token in (0x39, 0x3B):
            dest = self.expression()
            self.read("i")
            return f"{dest} = {{{self.elements(token + 1)}}}"
        if token in (0x3D, 0x3F, 0x65):
            self.read("iii" if token == 0x3F else "ii")
            return f"{{{self.elements(token + 1)}}}"
        if token == 0x42:
            member = self.reference()
            return f"{self.expression()}.{member}"
        if token == 0x4B:
            return f"delegate {self.name()}"
        if token == 0x61:
            return f"bind {self.name()}({self.expression()}, {self.expression()})"
        if token == 0x63:  # EX_CallMulticastDelegate has a delegate before its parameters.
            signature = self.reference()
            delegate = self.expression()
            return f"broadcast {delegate}<{signature}>({self.elements(0x16)})"
        if token == 0x64:
            return f"{self.reference()} = {self.expression()}"
        if token == 0x69:
            return self.switch()
        if token == 0x6A:
            if self.read("B") == 4:
                self.name()
            return "instrumentation"
        if token == 0x6B:
            return f"{self.expression()}[{self.expression()}]"
        raise ValueError(f"unknown opcode 0x{token:02x} at script byte {offset}")

    def text(self):
        kind = self.read("B")
        if kind == 0:
            return 'text""'
        if kind == 1:
            source, namespace, key = (self.expression() for _ in range(3))
            return f"text({source}, {namespace}, {key})"
        if kind in (2, 3):
            return f"text({self.expression()})"
        if kind == 4:
            table = self.reference()
            return f"text({table}, {self.expression()}, {self.expression()})"
        raise ValueError(f"unknown text kind {kind}")

    def switch(self):
        count, _ = self.read("HI")
        index = self.expression()
        cases = []
        for _ in range(count):
            value = self.expression()
            self.read("I")
            cases.append(f"{value}: {self.expression()}")
        choices = ", ".join(cases)
        return f"switch({index}, {choices}, default={self.expression()})"


CONSTANTS = {
    0x0B: "nothing",
    0x15: "end parameter value",
    0x17: "self",
    0x25: "0",
    0x26: "1",
    0x27: "true",
    0x28: "false",
    0x2A: "null",
    0x2D: "null",
    0x4A: "op_4a",
    0x4D: "pop flow",
    0x50: "trace",
    0x5A: "trace",
    0x5E: "trace",
}
NUMBERS = {0x1D: "i", 0x1E: "f", 0x24: "B", 0x2C: "B", 0x35: "q", 0x36: "Q"}
