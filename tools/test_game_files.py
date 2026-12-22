"""Tests for game_files.py on a fake install: `task test`."""

import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import game_files


def run(*argv: str) -> str:
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        game_files.main(list(argv))
    return out.getvalue()


class GameFilesTest(unittest.TestCase):
    def setUp(self) -> None:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.game = self.root / "CODE VEIN"
        exe = self.game / game_files.EXE
        exe.parent.mkdir(parents=True)
        exe.write_bytes(b"exe")
        paks = self.game / game_files.PAKS
        paks.mkdir(parents=True)
        (paks / "a.pak").write_bytes(b"a")
        (paks / "b.pak").write_bytes(b"b")

    def test_identify(self) -> None:
        digest = game_files.sha256(self.game / game_files.EXE)
        self.assertEqual(run("identify", str(self.game)), f"unknown build\nsha256 {digest}\n")
        self.assertEqual(
            run("identify", str(self.game / game_files.EXE)), run("identify", str(self.game))
        )

    def test_copy(self) -> None:
        dest = self.root / "local" / "game"
        run("copy", str(self.game), str(dest))
        for rel in [game_files.EXE, game_files.PAKS / "a.pak", game_files.PAKS / "b.pak"]:
            self.assertEqual((dest / rel).read_bytes(), (self.game / rel).read_bytes())
        self.assertTrue(
            (dest / "VERSION").read_text(encoding="utf-8").startswith("unknown build\n")
        )
        self.assertIn("unchanged", run("copy", str(self.game), str(dest)))

    def test_refuses(self) -> None:
        with self.assertRaises(SystemExit):
            run("identify", str(self.root))
        with self.assertRaises(SystemExit):
            run("copy", str(self.game), str(self.game / "out"))


if __name__ == "__main__":
    unittest.main()
