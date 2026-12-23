"""Tests of source_checks.py."""

from pathlib import Path
import sys
import unittest

# Tools share code by importing each other from this folder (never from the current one).
sys.path.insert(0, str(Path(__file__).resolve().parent))
import source_checks  # pylint: disable=wrong-import-position


def check(text: str, path: str = "src/ue/x.cc") -> list[str]:
    return source_checks.check_text(path, text)


class BannedTest(unittest.TestCase):
    def test_std_thread_is_banned_everywhere(self):
        self.assertEqual(len(check("std::thread t(f);", "src/dev/d.cc")), 1)
        self.assertEqual(check("std::jthread t(f); std::this_thread::yield();"), [])
        self.assertEqual(check("std::thread::id made_on;"), [])

    def test_file_streams_only_in_dev(self):
        self.assertEqual(len(check("std::ofstream out(path);")), 1)
        self.assertEqual(check("std::ofstream out(path);", "src/dev/diagnostics.cc"), [])


if __name__ == "__main__":
    unittest.main()
