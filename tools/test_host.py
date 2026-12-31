"""Tests for host.py against a fake hot-reload host on a loopback port: `task test`."""

import contextlib
import io
from pathlib import Path
import socket
import tempfile
import threading
import unittest

import host


class FakeHost:
    """Answers one connection the way the hot-reload host does: one line in, a reply, close."""

    def __init__(self, reply: bytes) -> None:
        self.listener = socket.create_server(("127.0.0.1", 0))
        self.port = self.listener.getsockname()[1]
        self.received = b""
        self.thread = threading.Thread(target=self.serve, args=(reply,))
        self.thread.start()

    def serve(self, reply: bytes) -> None:
        with self.listener, self.listener.accept()[0] as client:
            while b"\n" not in self.received:
                chunk = client.recv(256)
                if not chunk:
                    break
                self.received += chunk
            client.sendall(reply)

    def join(self) -> None:
        self.thread.join(5)


def run(*argv: str) -> tuple[int, str, str]:
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = host.main(list(argv))
    return code, out.getvalue(), err.getvalue()


class HostTest(unittest.TestCase):
    def test_sends_one_line_and_prints_the_reply(self) -> None:
        fake = FakeHost(b"line 1\nline 2\n")
        code, out, _ = run("--host", f"127.0.0.1:{fake.port}", "log", "2")
        fake.join()
        self.assertEqual(fake.received, b"log 2\n")
        self.assertEqual((code, out), (0, "line 1\nline 2\n"))

    def test_preview_send_preserves_name_boundaries(self) -> None:
        fake = FakeHost(b"ok\n")
        code, _, _ = run("--host", f"127.0.0.1:{fake.port}", "preview-send", "100% Bow", "Alice 雪")
        fake.join()
        self.assertEqual(code, 0)
        self.assertEqual(fake.received, "preview-send 100%\x1fBow Alice\x1f雪\n".encode())

    def test_maximum_preview_fits_one_host_line(self) -> None:
        fake = FakeHost(b"ok\n")
        code, _, _ = run("--host", f"127.0.0.1:{fake.port}", "preview-send", "%" * 256, "É" * 128)
        fake.join()
        self.assertEqual(code, 0)
        self.assertLess(len(fake.received), 1024)
        self.assertEqual(
            fake.received, b"preview-send " + b"%" * 256 + b" " + "É".encode() * 128 + b"\n"
        )

    def test_invalid_preview_never_connects(self) -> None:
        for name in ("", " ", "É" * 129, "A\x1fB", "A\tB"):
            with self.subTest(name=name), self.assertRaises(SystemExit):
                run("--host", "127.0.0.1:1", "preview-send", name, "Alice")

    def test_error_reply_fails(self) -> None:
        fake = FakeHost(b"error: unknown command; commands: status\n")
        code, out, _ = run("--host", f"127.0.0.1:{fake.port}", "nope")
        fake.join()
        self.assertEqual(code, 1)
        self.assertTrue(out.startswith("error:"))

    def test_output_writes_the_reply_to_a_file(self) -> None:
        fake = FakeHost("class\t/Script/Ünïcode\n".encode())
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "sub/dump.txt"
            code, out, _ = run("--host", f"127.0.0.1:{fake.port}", "-o", str(path), "dump")
            fake.join()
            self.assertEqual(code, 0)
            self.assertEqual(path.read_text(encoding="utf-8"), "class\t/Script/Ünïcode\n")
            self.assertIn("1 lines written", out)

    def test_unreachable(self) -> None:
        with socket.create_server(("127.0.0.1", 0)) as s:
            port = s.getsockname()[1]
        code, out, err = run("--host", f"127.0.0.1:{port}", "status")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("cannot reach the hot-reload host", err)

    def test_address(self) -> None:
        self.assertEqual(host.address("localhost:27050"), ("localhost", 27050))
        self.assertEqual(host.address("[::1]:1"), ("::1", 1))
        for bad in ["27050", "host:", ":1", "host:0", "host:x"]:
            with self.assertRaises(Exception, msg=bad):
                host.address(bad)


if __name__ == "__main__":
    unittest.main()
