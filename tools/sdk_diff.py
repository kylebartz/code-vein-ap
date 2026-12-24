"""Compare the mod's type dump with a Dumper-7 SDK, to check the engine layer's reflection.

    python -E -s tools/sdk_diff.py [<dump>] [<Dumpspace folder or dump>] [--declared] [-o <file>]

<dump> is the reply of the mod's `dump` command (default local/dump/types.txt); the SDK is the
Dumpspace folder of a Dumper-7 dump (default: the first one under local/sdk/), or another dump (a
new build's). Prints a summary and writes every difference to local/dump/sdk-diff.txt (or -o).
Nothing here touches the game.

With --declared, <dump> is the reply of the `types` command, the game layer's declarations in the
same format with only the members they declare, and only what it names is compared: a game update
shows which declarations moved.

The dump is one record per line, tab-separated, each type followed by its fields:

    class|struct  <path> <its class> <super's path or -> <size> <alignment>
      prop|param  <name> <property class> <offset> <element size> <array dim> <flags> <bit mask>
      func        <name> <EFunctionFlags> <parms size> <return offset or -1> <Func RVA>
    enum          <path> <its class>
      value       <name>  <value>

Numbers are hex (0x…) except array dims, return offsets and enum values. A bool's offset is its
byte, and its mask the bit (0xFF for a whole bool). Function parameters follow their `func`. The
`types` reply adds `group` and `decl` records (ue/dump.h), which are skipped.
"""

import argparse
from collections.abc import Iterable
from dataclasses import dataclass
from dataclasses import field
import json
from pathlib import Path
import sys

if sys.version_info < (3, 11):
    sys.exit("needs Python 3.11 or newer")

REPO = Path(__file__).resolve().parent.parent
DEFAULT_DUMP = REPO / "local/dump/types.txt"
DEFAULT_OUT = REPO / "local/dump/sdk-diff.txt"

# EFunctionFlags (UE 4.18) by the names Dumper-7 writes.
FUNCTION_FLAGS = {
    "Final": 0x1,
    "RequiredAPI": 0x2,
    "BlueprintAuthorityOnly": 0x4,
    "BlueprintCosmetic": 0x8,
    "Net": 0x40,
    "NetReliable": 0x80,
    "NetRequest": 0x100,
    "Exec": 0x200,
    "Native": 0x400,
    "Event": 0x800,
    "NetResponse": 0x1000,
    "Static": 0x2000,
    "NetMulticast": 0x4000,
    "MulticastDelegate": 0x10000,
    "Public": 0x20000,
    "Private": 0x40000,
    "Protected": 0x80000,
    "Delegate": 0x100000,
    "NetServer": 0x200000,
    "HasOutParams": 0x400000,  # sic
    "HasDefaults": 0x800000,
    "NetClient": 0x1000000,
    "DLLImport": 0x2000000,
    "BlueprintCallable": 0x4000000,
    "BlueprintEvent": 0x8000000,
    "BlueprintPure": 0x10000000,
    "EditorOnly": 0x20000000,
    "Const": 0x40000000,
    "NetValidate": 0x80000000,
}

CPF_PARM, CPF_RETURN_PARM = 0x80, 0x400


@dataclass
class Member:
    offset: int
    size: int
    array_dim: int
    bit: int | None = None  # a bitfield bool's bit index


@dataclass
class Function:
    flags: int
    func: int  # RVA
    params: list[str] = field(default_factory=list)  # without the return value


@dataclass
class Type:
    kind: str  # class, struct, enum
    super: str | None = None  # short name
    size: int = 0
    members: dict[str, Member] = field(default_factory=dict)
    functions: dict[str, Function] = field(default_factory=dict)
    values: dict[str, int] = field(default_factory=dict)


def short(path: str) -> str:
    """The object name at the end of a path: /Script/Engine.Actor -> Actor."""
    return path.rsplit(".", 1)[-1].rsplit(":", 1)[-1]


def bit_index(mask: int) -> int | None:
    if mask in (0, 0xFF):
        return None
    return mask.bit_length() - 1


def read_dump(text: str) -> dict[str, Type]:
    """The dump's types by short name (a later one of the same name is left out).

    A type whose path comes again (the inventory lists a class once per group that declares it)
    gets the members of both.
    """
    types: dict[str, Type] = {}
    by_path: dict[str, Type] = {}
    current: Type | None = None
    function: Function | None = None
    for line in text.splitlines():
        cols = line.split("\t")
        record = cols[0]
        if record in ("class", "struct") and cols[1] in by_path:
            current, function = by_path[cols[1]], None
        elif record in ("class", "struct"):
            name = short(cols[1])
            super_name = None if cols[3] == "-" else short(cols[3])
            size, alignment = int(cols[4], 16), max(int(cols[5], 16), 1)
            # The SDK's size is rounded up to the alignment, as sizeof would be.
            current = Type(record, super_name, -(-size // alignment) * alignment)
            function = None
            types.setdefault(name, current)
            by_path[cols[1]] = current
        elif record == "enum":
            current = Type("enum")
            types.setdefault(short(cols[1]), current)
        elif record == "prop" and current:
            dim = int(cols[5])  # the SDK's size is the whole array's
            current.members[cols[1]] = Member(
                int(cols[3], 16), int(cols[4], 16) * dim, dim, bit_index(int(cols[7], 16))
            )
        elif record == "func" and current:
            function = Function(int(cols[2], 16), int(cols[5], 16))
            current.functions[cols[1]] = function
        elif record == "param" and function:
            flags = int(cols[6], 16)
            if flags & CPF_PARM and not flags & CPF_RETURN_PARM:
                function.params.append(cols[1])
        elif record == "value" and current:
            current.values[cols[1].rsplit("::", 1)[-1]] = int(cols[2])
    return types


DIGITS = ["Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine"]


def identifier(name: str) -> str:
    """A name as Dumper-7 writes it in C++.

    Other characters than letters, digits and _ become _, and a leading digit is spelled out
    (98 -> Nine8).
    """
    out = "".join(c if c.isalnum() or c == "_" else "_" for c in name)
    return DIGITS[int(out[0])] + out[1:] if out[:1].isdigit() else out


def pair_names(ours: Iterable[str], sdk: Iterable[str], scope: str) -> dict[str, str]:
    """Our names paired with the SDK's, through Dumper-7's renames.

    The renames: identifier(), then _0, _<scope> or a Param_ prefix for a name that clashes with
    another; a function name after a "/" only; and in any case (an FName keeps the case it was
    first made with). Unpaired names are left out.
    """
    left = set(sdk)
    folded = {n.casefold(): n for n in left}  # FNames ignore case: either spelling is the name
    pairs = {}
    for name in ours:
        ident = identifier(name)
        candidates = (
            name,
            ident,
            f"{ident}_0",
            f"{name}_{scope}",
            f"Param_{ident}_0",
            f"Param_{ident}",
            identifier(name.rsplit("/", 1)[-1]),
        )
        for candidate in candidates:
            if candidate not in left:
                candidate = folded.get(candidate.casefold(), "")
            if candidate in left:
                pairs[name] = candidate
                left.discard(candidate)
                break
    return pairs


def unprefixed(name: str, kind: str) -> str:
    """Dumper-7's C++ name without its U/A/F prefix (enums keep theirs)."""
    if kind == "enum" or not name or name[0] not in "UAFI":
        return name
    return name[1:]


def read_sdk(folder: Path) -> dict[str, Type]:
    """The Dumpspace JSON's types by the engine's short name."""
    types: dict[str, Type] = {}

    def load(name: str) -> list[dict]:
        return json.loads((folder / name).read_text(encoding="utf-8"))["data"]

    for kind, file in (("class", "ClassesInfo.json"), ("struct", "StructsInfo.json")):
        for entry in load(file):
            for name, items in entry.items():
                t = Type(kind)
                for item in items:
                    for key, value in item.items():
                        if key == "__InheritInfo":
                            t.super = unprefixed(value[0], kind) if value else None
                        elif key == "__MDKClassSize":
                            t.size = value
                        else:
                            bit = value[4] if len(value) > 4 else None
                            t.members[key] = Member(value[1], value[2], value[3], bit)
                types.setdefault(unprefixed(name, kind), t)
    for entry in load("FunctionsInfo.json"):
        for name, functions in entry.items():
            t = types.get(unprefixed(name, "class"))
            if not t:
                continue
            for item in functions:
                for fname, (_, params, func, flags) in item.items():
                    bits = 0
                    for flag in flags.split("|") if flags else []:
                        bits |= FUNCTION_FLAGS.get(flag, 0)
                    t.functions[fname] = Function(bits, func, [p[2] for p in params])
    for entry in load("EnumsInfo.json"):
        for name, (values, _) in entry.items():
            t = Type("enum")
            for v in values:
                t.values.update(v)
            types.setdefault(name, t)
    return types


@dataclass
class Diff:
    counts: dict[str, int] = field(default_factory=dict)  # differences by what
    compared: dict[str, int] = field(default_factory=dict)  # comparisons by what
    lines: list[str] = field(default_factory=list)

    def add(self, what: str, line: str) -> None:
        self.counts[what] = self.counts.get(what, 0) + 1
        self.lines.append(f"{what}\t{line}")

    def same(self, what: str) -> None:
        self.compared[what] = self.compared.get(what, 0) + 1
        self.counts.setdefault(what, 0)


def compare(
    ours: dict[str, Type],
    sdk: dict[str, Type],
    declared: bool = False,
    names: tuple[str, str] = ("the dump", "the SDK"),
) -> Diff:
    """The differences; with `declared`, only in the types and members `ours` has."""
    diff = Diff()
    # Dumper-7 prefixes an enum named without an E.
    ours = {
        f"E{k}" if t.kind == "enum" and k not in sdk and f"E{k}" in sdk else k: t
        for k, t in ours.items()
    }
    for name in sorted(set(ours) if declared else set(ours) | set(sdk)):
        a, b = ours.get(name), sdk.get(name)
        if not b:
            diff.add(f"only in {names[0]} ({a.kind})", name)
            continue
        if not a:
            diff.add(f"only in {names[1]} ({b.kind})", name)
            continue
        if a.kind != b.kind:
            diff.add("kind", f"{name}: {a.kind} vs {b.kind}")
            continue
        if a.kind == "enum":
            diff.same("enum values")
            pairs = pair_names(a.values, b.values, name)
            values = {pairs.get(k, k): v for k, v in a.values.items()}
            if values != b.values:
                diff.add("enum values", f"{name}: {values} vs {b.values}")
            continue
        diff.same("super")
        if a.super != b.super:
            diff.add("super", f"{name}: {a.super} vs {b.super}")
        diff.same("size")
        if a.size != b.size:
            diff.add("size", f"{name}: {a.size:#x} vs {b.size:#x}")
        scope = name
        members = {
            pair_names(a.members, b.members, scope).get(k, k): v for k, v in a.members.items()
        }
        for m in sorted(set(members) if declared else set(members) | set(b.members)):
            ma, mb = members.get(m), b.members.get(m)
            if not ma or not mb:
                where = names[0] if ma else names[1]
                diff.add("member only in one", f"{name}.{m}: only in {where}")
            else:
                diff.same("member")
                if ma != mb:
                    diff.add("member", f"{name}.{m}: {ma} vs {mb}")
        functions = {
            pair_names(a.functions, b.functions, scope).get(k, k): v for k, v in a.functions.items()
        }
        for f in sorted(set(functions) if declared else set(functions) | set(b.functions)):
            fa, fb = functions.get(f), b.functions.get(f)
            if not fa or not fb:
                where = names[0] if fa else names[1]
                diff.add("function only in one", f"{name}:{f}: only in {where}")
                continue
            params = [pair_names([p], fb.params, scope).get(p, p) for p in fa.params]
            for what, x, y in (
                ("function flags", fa.flags, fb.flags),
                ("function address", fa.func, fb.func),
                ("function parameters", params, fb.params),
            ):
                diff.same(what)
                if x != y:
                    shown = (f"{x:#x} vs {y:#x}") if isinstance(x, int) else f"{x} vs {y}"
                    diff.add(what, f"{name}:{f}: {shown}")
    return diff


def default_sdk() -> Path | None:
    found = sorted((REPO / "local/sdk").glob("**/Dumpspace"))
    return found[0] if found else None


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n", maxsplit=1)[0])
    parser.add_argument("dump", nargs="?", type=Path, default=DEFAULT_DUMP)
    parser.add_argument("sdk", nargs="?", type=Path, default=None)
    parser.add_argument(
        "--declared", action="store_true", help="compare only what the first file names"
    )
    parser.add_argument("-o", "--output", type=Path, default=DEFAULT_OUT)
    args = parser.parse_args(argv)
    sdk = args.sdk or default_sdk()
    if not args.dump.is_file():
        print(f"no dump at {args.dump} (the mod's `dump` or `types` command writes it)")
        return 2
    first = "the declarations" if args.declared else "the dump"
    if sdk and sdk.is_file():
        other, names = read_dump(sdk.read_text(encoding="utf-8")), (first, "the other dump")
    elif sdk and (sdk / "ClassesInfo.json").is_file():
        other, names = read_sdk(sdk), (first, "the SDK")
    else:
        print("no Dumpspace folder (give one or a dump, or put a Dumper-7 dump under local/sdk/)")
        return 2
    ours = read_dump(args.dump.read_text(encoding="utf-8"))
    diff = compare(ours, other, args.declared, names)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text("\n".join(diff.lines) + "\n", encoding="utf-8")
    for what in sorted(diff.counts):
        n = diff.counts[what]
        if what in diff.compared:
            print(f"{what}: {n} of {diff.compared[what]} different")
        else:
            print(f"{what}: {n}")
    print(f"details in {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
