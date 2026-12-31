"""Send one command to the hot-reload host's port and print its reply.

    python -E -s tools/host.py [--host HOST:PORT] [-o FILE] <command> [<argument>...]

The host (game-mod-libs, development builds only) takes one line per connection and answers until
it closes: `status`, `reload`, `load`, `unload`, `log [lines]`, and passes any other command to
the mod (README, "Running a development build"). It listens on 127.0.0.1:27050 by default, on
the machine running the game; to reach it from another machine, forward that port (for example
with `ssh -L`) and give --host. Exits 1 if the host can't be reached or the reply is an error. -o
writes the reply to a file (UTF-8) instead, e.g. the mod's `dump` for tools/sdk_diff.py.
"""

import argparse
from pathlib import Path
import socket
import sys

if sys.version_info < (3, 11):
    sys.exit("needs Python 3.11 or newer")

DEFAULT = "127.0.0.1:27050"
# `reload` waits for the old mod to stop and the new one to start; don't give up before that.
TIMEOUT = 60.0


def address(text: str) -> tuple[str, int]:
    host, sep, port = text.rpartition(":")
    if not sep or not host or not port.isdigit() or not 0 < int(port) < 65536:
        raise argparse.ArgumentTypeError(f"not host:port: {text!r}")
    return host.strip("[]"), int(port)


def send(where: tuple[str, int], line: str, timeout: float = TIMEOUT) -> str:
    with socket.create_connection(where, timeout=timeout) as s:
        s.sendall(line.encode("utf-8") + b"\n")
        chunks = []
        while chunk := s.recv(65536):
            chunks.append(chunk)
    return b"".join(chunks).decode("utf-8", "replace")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--host", type=address, default=address(DEFAULT), help=f"default: {DEFAULT}"
    )
    parser.add_argument("-o", "--output", type=Path, help="write the reply to this file")
    parser.add_argument(
        "command", nargs="+", help="status, reload, load, unload, log [lines], or a mod command"
    )
    args = parser.parse_args(argv)

    line = " ".join(args.command)
    if "\n" in line or "\r" in line:
        parser.error("a command is one line")
    if args.command[0] == "preview-send":
        # The registry splits at spaces. Reserve ASCII US for spaces within
        # names so even the longest pair fits the host's 1024-byte line.
        if len(args.command) != 3 or any(
            not name.strip() or not name.isprintable() or len(name.encode("utf-8")) > 256
            for name in args.command[1:]
        ):
            parser.error("preview-send needs two printable names of at most 256 UTF-8 bytes each")
        line = " ".join(word.replace(" ", "\x1f") for word in args.command)
    host, port = args.host
    try:
        reply = send(args.host, line)
    except OSError as e:
        print(
            f"cannot reach the hot-reload host at {host}:{port}: {e}\n"
            "Is the game running with a development build deployed (task deploy)?",
            file=sys.stderr,
        )
        return 1
    text = reply if reply.endswith("\n") or not reply else reply + "\n"
    if args.output and not reply.startswith("error:"):
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(text, encoding="utf-8", newline="\n")
        print(f"{len(text.splitlines())} lines written to {args.output}")
    else:
        sys.stdout.write(text)
    return 1 if reply.startswith("error:") else 0


if __name__ == "__main__":
    sys.exit(main())
