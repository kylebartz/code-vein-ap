"""Bundle a Frida script with the engine helper and the mod's signatures, ready for `frida -l`.

    python -I tools/frida_bundle.py <script> [-o <file>]

<script> is a name from tools/frida/ (`trace`) or a path. The bundle is the signatures from
src/build/signatures.inc (as SIGNATURES), tools/frida/ue.js, the script, and a footer that calls
the script's main(params) with frida's -P parameters. It is written to local/frida/<name>.js
(or -o) and its path printed. Nothing here touches the game; run the bundle with frida on the
PC with the game (tools/README.md, "Frida scripts").
"""

import argparse
import json
from pathlib import Path
import sys

if sys.version_info < (3, 11):
    sys.exit("needs Python 3.11 or newer")

# Tools share code by importing each other from this folder (never from the current one).
sys.path.insert(0, str(Path(__file__).resolve().parent))
import sigscan  # pylint: disable=wrong-import-position

REPO = Path(__file__).resolve().parent.parent
SCRIPTS = REPO / "tools/frida"
HELPER = SCRIPTS / "ue.js"

FOOTER = """
// Frida calls init with -P's parameters once the script has loaded.
rpc.exports.init = (stage, parameters) => main(parameters || {});
"""


def find_script(arg: str) -> Path:
    path = Path(arg)
    if path.is_file():
        return path
    named = SCRIPTS / f"{arg}.js"
    if named.is_file() and named != HELPER:
        return named
    choices = ", ".join(sorted(p.stem for p in SCRIPTS.glob("*.js") if p != HELPER))
    sys.exit(f"no Frida script {arg!r} (tools/frida/ has: {choices})")


def bundle(script: Path, signatures: Path = sigscan.SIGNATURES) -> str:
    sigs = sigscan.parse(signatures.read_text(encoding="utf-8"))
    table = [
        {"name": s.name, "pattern": s.pattern, "offset": s.offset, "resolve": s.resolve}
        for s in sigs
    ]
    return "\n".join(
        [
            f"// Bundled by tools/frida_bundle.py from {script.name}; do not edit.",
            f"const SIGNATURES = {json.dumps(table, indent=1)};",
            HELPER.read_text(encoding="utf-8"),
            f"// ---- {script.name}",
            script.read_text(encoding="utf-8"),
            FOOTER,
        ]
    )


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("script", help="a name from tools/frida/ (e.g. trace) or a .js path")
    parser.add_argument("-o", "--output", type=Path, help="default: local/frida/<name>.js")
    args = parser.parse_args(argv)

    script = find_script(args.script)
    out = args.output or REPO / "local/frida" / script.name
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(bundle(script), encoding="utf-8")
    print(out)


if __name__ == "__main__":
    main()
