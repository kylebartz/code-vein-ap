import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import shared_check  # noqa: E402


class SharedCheckTest(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = Path(self.folder.name) / "here"
        self.source = Path(self.folder.name) / "gml"
        for base in (self.root, self.source):
            (base / "a").mkdir(parents=True)

    def tearDown(self):
        self.folder.cleanup()

    def write(self, base: Path, path: str, data: bytes):
        (base / path).write_bytes(data)

    def test_list_leaves_out_comments_and_blank_lines(self):
        text = "# header\n\na/x.sh  # why\n  b/y.md\n"
        self.assertEqual(shared_check.listed(text), ["a/x.sh", "b/y.md"])

    def test_identical_copies_pass(self):
        self.write(self.root, "a/x.sh", b"echo\n")
        self.write(self.source, "a/x.sh", b"echo\n")
        self.assertEqual(shared_check.problems(self.root, self.source, ["a/x.sh"]), [])

    def test_a_changed_line_ending_is_a_difference(self):
        self.write(self.root, "a/x.sh", b"echo\r\n")
        self.write(self.source, "a/x.sh", b"echo\n")
        found = shared_check.problems(self.root, self.source, ["a/x.sh"])
        self.assertEqual(len(found), 1)
        self.assertIn("differs", found[0])

    def test_a_file_missing_on_either_side_fails(self):
        self.write(self.source, "a/only-there.sh", b"x")
        self.write(self.root, "a/only-here.sh", b"x")
        found = shared_check.problems(self.root, self.source, ["a/only-there.sh", "a/only-here.sh"])
        self.assertIn("missing here", found[0])
        self.assertIn("not in game-mod-libs", found[1])


if __name__ == "__main__":
    unittest.main()
