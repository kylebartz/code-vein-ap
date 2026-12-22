"""Tests for saves.py on a made-up SaveGames folder: `task test`."""

import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import saves


class SavesTest(unittest.TestCase):
    def setUp(self) -> None:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        self.saves = root / "AppData/Local/CodeVein/Saved/SaveGames"
        self.sets = root / "repo/local/saves"
        self.write({"1234/SaveSlot0.sav": "fresh", "1234/Option.sav": "options"})

    def write(self, files: dict[str, str]) -> None:
        for rel, text in files.items():
            (self.saves / rel).parent.mkdir(parents=True, exist_ok=True)
            (self.saves / rel).write_text(text, encoding="utf-8")

    def contents(self) -> dict[str, str]:
        return {
            p.relative_to(self.saves).as_posix(): p.read_text(encoding="utf-8")
            for p in self.saves.rglob("*")
            if p.is_file()
        }

    def run_saves(self, *argv: str) -> str:
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            saves.main(["--saves", str(self.saves), "--sets", str(self.sets), *argv])
        return out.getvalue()

    def test_backup_restore_undo(self) -> None:
        fresh = self.contents()
        self.run_saves("backup", "new-game", "--note", "after character creation")
        self.write({"1234/SaveSlot0.sav": "later", "archipelago/checks.log": "x"})
        later = self.contents()

        self.run_saves("restore", "new-game")
        self.assertEqual(self.contents(), fresh)  # the extra folder is gone too
        self.run_saves("restore", "_previous")
        self.assertEqual(self.contents(), later)

    def test_list(self) -> None:
        self.assertIn("no save sets", self.run_saves("list"))
        self.run_saves("backup", "new-game", "--note", "after character creation")
        self.assertRegex(self.run_saves("list"), r"new-game +\d{4}-\d\d-\d\d \d\d:\d\d  after")

    def test_refuses(self) -> None:
        self.run_saves("backup", "a")
        for argv in [
            ["backup", "a"],  # exists
            ["backup", "_x"],  # reserved
            ["backup", "../x"],
            ["restore", "missing"],
        ]:
            with self.assertRaises(SystemExit, msg=argv), contextlib.redirect_stderr(io.StringIO()):
                self.run_saves(*argv)
        self.run_saves("backup", "a", "--replace")
        # restore empties the folder, so it has to be a SaveGames folder.
        with self.assertRaises(SystemExit):
            saves.main(
                ["--saves", str(self.saves.parent), "--sets", str(self.sets), "restore", "a"]
            )
        self.assertTrue((self.saves / "1234/SaveSlot0.sav").is_file())


if __name__ == "__main__":
    unittest.main()
