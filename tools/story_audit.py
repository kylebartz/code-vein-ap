"""Audit progress calls in cooked Code Vein assets without modifying the game.

Adapted from codevein-coop's storyscan.py and storydump.py at 9375e9d.
See story-audit/LICENSE.

Copyright (c) 2026 eight8pac
License: MIT
"""

import argparse
from collections import Counter
from contextlib import ExitStack
import json
from pathlib import Path
import struct
import tempfile
import zlib

from story_audit_kismet import Decoder
from story_audit_kismet import INDEX_CALLS
from story_audit_kismet import NAME_CALLS
from story_audit_kismet import Package
from story_audit_pak import Pak
from story_audit_pak import pak_order

ROOT = Path(__file__).resolve().parents[1]

# Parameter order and names from the Steam 1.53.93354 Extensions SDK.
PARAMETERS = {
    "AppSaveManager.CheckGameProgress": ("Symbol", "WorldContextObject"),
    "AppSaveManager.GetGameProgress": ("Symbol", "WorldContextObject"),
    "AppSaveManager.SetGameProgress": ("Symbol", "WorldContextObject", "Flag"),
    "AppSaveManager.SetGameProgressInt": ("Symbol", "WorldContextObject", "Value"),
    "AppSaveManager.SetGameTempProgress": ("Symbol", "WorldContextObject", "Flag"),
    "ScenarioActor.EvaluateExpression": ("WorldContextObject", "Symbol"),
    "ScenarioActor.GetProgressFlag": ("WorldContextObject", "Symbol"),
    "ScenarioActor.SetProgressFlag": ("WorldContextObject", "Symbol", "Guest"),
    "ScenarioManager.SetProgressFlag": ("WorldContextObject", "Symbol", "Flag"),
}
TARGET_NAMES = frozenset(name.split(".")[1] for name in PARAMETERS)
DECODE_ERRORS = (IndexError, RecursionError, ValueError, struct.error, zlib.error)


def argument(opcode, expression):
    literal = opcode in {0x17, 0x1D, 0x1F, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2A, 0x2C, 0x2D, 0x34}
    return {"expression": expression, "resolution": "literal" if literal else "expression"}


def call_record(call, function, offset):
    callee = f"{call.owner}.{call.callee}" if call.owner else call.callee
    params = PARAMETERS.get(callee, ())
    resolution = "resolved"
    if not call.owner:
        resolution = "callee_owner_unknown"
    elif len(params) != len(call.arguments):
        resolution = "argument_count_mismatch"
    arguments = [argument(opcode, expression) for opcode, expression in call.arguments]
    if resolution == "resolved":
        for name, operand in zip(params, arguments):
            operand["parameter"] = name
    return {
        **function,
        "package_byte": offset + call.offset,
        "callee": callee,
        "resolution": resolution,
        "arguments": arguments,
    }


def reference_patterns(package):
    """Build independent raw byte probes for target imports and name-based calls."""
    patterns = {}
    for index, name in enumerate(package.names):
        if name in TARGET_NAMES:
            patterns[struct.pack("<ii", index, 0)] = (name, NAME_CALLS)
    for index, (name, outer) in enumerate(package.imports, start=1):
        if name in TARGET_NAMES:
            callee = f"{package.reference(outer)}.{name}"
            if callee in PARAMETERS:
                patterns[struct.pack("<i", -index)] = (callee, INDEX_CALLS)
    return patterns


def unmatched_probes(script, patterns, decoded):
    """Return locations with call-shaped bytes absent from the expression walk."""
    for pattern, (callee, opcodes) in patterns.items():
        offset = script.find(pattern, 1)
        while offset >= 0:
            if script[offset - 1] in opcodes and offset - 1 not in decoded:
                yield offset - 1, callee
            offset = script.find(pattern, offset + 1)


def scan_functions(package, header, sidecar, result):
    patterns = reference_patterns(package)
    for index, export in enumerate(package.exports, start=1):
        if package.reference(export.class_index) != "Function":
            continue
        function = {
            "function": f"{package.owner(index)}.{export.name}",
            "function_export": index,
        }
        result["functions"] += 1
        try:
            data, base = (header, 0)
            if export.offset >= package.header_size and sidecar is not None:
                data, base = (sidecar, package.header_size)
            start, script = package.script(data, export.offset - base, export.size)
        except DECODE_ERRORS as error:
            result["gaps"].append({**function, "error": str(error)})
            continue
        decoder = Decoder(package, script, TARGET_NAMES)
        try:
            decoder.decode()
            result["functions_decoded"] += 1
        except DECODE_ERRORS as error:
            result["gaps"].append(
                {
                    **function,
                    "package_byte": base + start + decoder.offset,
                    "error": str(error),
                }
            )
        decoded = {call.offset for call in decoder.calls}
        for call in sorted(decoder.calls, key=lambda item: item.offset):
            if not call.owner or f"{call.owner}.{call.callee}" in PARAMETERS:
                result["calls"].append(call_record(call, function, base + start))
        for offset, callee in unmatched_probes(script, patterns, decoded):
            result["unconfirmed"].append(
                {
                    **function,
                    "package_byte": base + start + offset,
                    "callee": callee,
                }
            )


def scan_packages(entries):
    totals = Counter(unresolved_calls=0, expression_arguments=0, expression_symbols=0)
    assets = {}
    for path, (pak, entry) in sorted(entries.items()):
        if not path.endswith((".uasset", ".umap")):
            continue
        totals["packages"] += 1
        if path.endswith(".umap"):
            totals["maps"] += 1
        result = {
            "pak": Path(pak.stream.name).name,
            "functions": 0,
            "functions_decoded": 0,
            "calls": [],
            "unconfirmed": [],
            "gaps": [],
        }
        try:
            header = pak.read(entry)
            package = Package(header)
            totals["headers_read"] += 1
            if TARGET_NAMES.isdisjoint(package.names):
                continue
            totals["candidate_packages"] += 1
            sidecar_entry = entries.get(path.rsplit(".", 1)[0] + ".uexp")
            sidecar = None
            if sidecar_entry is not None:
                archive, data_entry = sidecar_entry
                sidecar = archive.read(data_entry)
                result["export_pak"] = Path(archive.stream.name).name
            scan_functions(package, header, sidecar, result)
        except DECODE_ERRORS as error:
            result["gaps"].append({"error": str(error)})
        assets[path] = result
        for field in ("functions", "functions_decoded"):
            totals[field] += result[field]
        for field in ("calls", "unconfirmed", "gaps"):
            totals[field] += len(result[field])
        for call in result["calls"]:
            if call["resolution"] != "resolved":
                totals["unresolved_calls"] += 1
            for operand in call["arguments"]:
                if operand["resolution"] == "expression":
                    totals["expression_arguments"] += 1
                    if operand.get("parameter") == "Symbol":
                        totals["expression_symbols"] += 1
    return dict(totals), assets


def audit(pak_dir: Path) -> dict:
    """Read stock paks and return the report without writing any files."""
    paths = sorted(pak_dir.glob("*.pak"), key=pak_order)
    if not paths:
        raise ValueError(f"no .pak files in {pak_dir}")
    with ExitStack() as stack:
        entries = {}
        mounted = {}
        for path in paths:
            try:
                pak = Pak(stack.enter_context(path.open("rb")))
            except DECODE_ERRORS as error:
                raise ValueError(f"{path.name}: {error}") from error
            entries.update({name: (pak, entry) for name, entry in pak.entries.items()})
            mounted[path.name] = len(pak.entries)
        totals, assets = scan_packages(entries)
    calls = Counter(call["callee"] for asset in assets.values() for call in asset["calls"])
    return {
        "paks": mounted,
        "coverage": {"effective_files": len(entries), **totals},
        "calls_by_callee": dict(sorted(calls.items())),
        "assets": assets,
    }


def write_report(report, directory):
    directory.mkdir(parents=True, exist_ok=True)
    path = directory / "report.json"
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="w", encoding="utf-8", dir=directory, delete=False
        ) as output:
            temporary = Path(output.name)
            json.dump(report, output, indent=2, ensure_ascii=False)
            output.write("\n")
        temporary.replace(path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "game",
        type=Path,
        nargs="?",
        default=ROOT / "local" / "game",
        help="game install or copy containing CodeVein/Content/Paks (default: local/game)",
    )
    args = parser.parse_args()
    try:
        local = ROOT / "local"
        try:
            directory = (local / "story-audit").resolve()
            game = args.game.resolve()
        except RuntimeError as error:  # Path.resolve on Python 3.11/3.12.
            raise ValueError(str(error)) from error
        if not directory.is_relative_to(local) or directory.is_relative_to(game):
            raise ValueError("output must stay under this worktree's local/ and outside the game")
        report = audit(args.game / "CodeVein" / "Content" / "Paks")
        path = write_report(report, directory)
    except (OSError, ValueError) as error:
        parser.exit(1, f"story-audit: {error}\n")
    coverage = report["coverage"]
    print(json.dumps(coverage, sort_keys=True))
    print(path)
    return 1 if coverage.get("gaps") else 0


if __name__ == "__main__":
    raise SystemExit(main())
