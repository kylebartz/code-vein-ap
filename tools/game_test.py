"""Run the mod's in-game test suites through the hot-reload host and check them.

    python -E -s tools/game_test.py [--host HOST:PORT] [--suites FILE] [--no-reload] [--allow-skip]

Needs the game running with a development build and a save loaded (README, "Tests"). Reloads the
mod first (so the `reload` suite runs on a reloaded mod), then sends `test` and compares its reply
(`pass <suite>`, `fail <suite>: why`, `skip <suite>: why`) with the expected list
(tests/game/suites.txt). Exits 1 on any fail, any skip (unless --allow-skip), a suite missing from
the reply or not in the list, or no connection. After the reload it waits up to 10 s for the
mod's first tick (the engine ticks at the title screen too, but the suites need a loaded save).
Then prints the mod's `perf` reply: frame times, its tick work and each hook's cost since the
reload.
"""

import argparse
from pathlib import Path
import sys
import time

import host

if sys.version_info < (3, 11):
    sys.exit("needs Python 3.11 or newer")

ROOT = Path(__file__).resolve().parent.parent
SUITES = ROOT / "tests" / "game" / "suites.txt"
NOT_TICKED = "error: the engine hasn't ticked yet"
TICK_WAIT = 10


def run_tests(where: tuple[str, int]) -> str:
    """The mod's reply to `test`, waiting up to TICK_WAIT s for a reloaded mod's first tick."""
    for _ in range(TICK_WAIT):
        reply = host.send(where, "test")
        if not reply.startswith(NOT_TICKED):
            return reply
        time.sleep(1)
    return reply


def expected_suites(text: str) -> list[str]:
    """The suite names in a suites file: one per line, # comments and blank lines left out."""
    names = []
    for line in text.splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            names.append(line)
    return names


def problems(reply: str, expected: list[str], allow_skip: bool) -> tuple[list[str], list[str]]:
    """The reply's lines as a report, and what is wrong with it."""
    report, wrong, seen = [], [], []
    for line in reply.splitlines():
        if not line.strip():
            continue
        kind, _, rest = line.partition(" ")
        name, _, why = rest.partition(": ")
        if kind not in ("pass", "fail", "skip") or not name:
            wrong.append(f"not a suite's result: {line!r}")
            continue
        seen.append(name)
        report.append(line)
        if kind == "fail":
            wrong.append(f"{name} failed: {why}")
        elif kind == "skip" and not allow_skip:
            wrong.append(f"{name} was skipped: {why}")
        if name not in expected:
            wrong.append(f"{name} is not in the expected list")
    for name in expected:
        if name not in seen:
            wrong.append(f"{name} didn't run")
    return report, wrong


def print_performance(where: tuple[str, int]) -> None:
    """The mod's `perf` reply: its timings since the reload, the suites included."""
    try:
        reply = host.send(where, "perf")
    except OSError as e:
        print(f"no performance report: {e}", file=sys.stderr)
        return
    print("performance since the reload (`perf`):")
    for line in reply.splitlines():
        print(f"  {line}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--host",
        type=host.address,
        default=host.address(host.DEFAULT),
        help=f"default: {host.DEFAULT}",
    )
    parser.add_argument("--suites", type=Path, default=SUITES, help="the expected suites")
    parser.add_argument("--no-reload", action="store_true", help="don't reload the mod first")
    parser.add_argument("--allow-skip", action="store_true", help="a skipped suite isn't a failure")
    args = parser.parse_args(argv)

    try:
        expected = expected_suites(args.suites.read_text(encoding="utf-8"))
    except OSError as e:
        print(f"cannot read the suites file: {e}", file=sys.stderr)
        return 1
    try:
        if not args.no_reload:
            reloaded = host.send(args.host, "reload")
            print(reloaded.strip())
            if reloaded.startswith("error:"):
                return 1
        reply = run_tests(args.host)
    except OSError as e:
        print(f"cannot reach the hot-reload host: {e}", file=sys.stderr)
        return 1
    if reply.startswith("error:"):
        print(reply.strip(), file=sys.stderr)
        return 1
    report, wrong = problems(reply, expected, args.allow_skip)
    for line in report:
        print(line)
    for line in wrong:
        print(f"FAILED: {line}", file=sys.stderr)
    passed = sum(line.startswith("pass ") for line in report)
    print(f"{passed} of {len(expected)} suites passed")
    print_performance(args.host)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
