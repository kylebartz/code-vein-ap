import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import source_checks  # noqa: E402

PAGES = {"game-memory", "threads"}


def check(text: str, path: str = "src/ue/x.cpp") -> list[str]:
    return source_checks.check_text(path, text, PAGES)


class MarkersTest(unittest.TestCase):
    def test_nolint_with_check_and_reason_passes(self):
        self.assertEqual(check("x();  // NOLINT(bugprone-foo) -- the game needs it"), [])
        self.assertEqual(check("// NOLINTNEXTLINE(a-b,c-d) -- why"), [])
        self.assertEqual(check("// NOLINTEND(a-b)"), [])
        self.assertEqual(check("// NOLINT(clang-analyzer-core.NullDereference) -- deliberate"), [])

    def test_nolint_without_check_or_reason_fails(self):
        self.assertEqual(len(check("x();  // NOLINT")), 1)
        self.assertEqual(len(check("x();  // NOLINT(bugprone-foo)")), 1)
        self.assertEqual(len(check("// NOLINTNEXTLINE -- why")), 1)
        self.assertEqual(len(check("// NOLINTBEGIN(a-b) --")), 1)

    def test_std_exception_names_a_page_or_check(self):
        self.assertEqual(check("// std-exception: game-memory -- the stack walk"), [])
        self.assertEqual(check("// std-exception: bugprone-foo -- why"), [])
        self.assertIn("names no page", check("// std-exception: memory -- why")[0])
        self.assertEqual(len(check("// std-exception: game-memory")), 1)
        self.assertEqual(len(check("// std-exception: -- why")), 1)


class BannedTest(unittest.TestCase):
    def test_std_thread_is_banned_everywhere(self):
        self.assertEqual(len(check("std::thread t(f);", "src/dev/d.cpp")), 1)
        self.assertEqual(check("std::jthread t(f); std::this_thread::yield();"), [])

    def test_file_streams_only_in_dev(self):
        self.assertEqual(len(check("std::ofstream out(path);")), 1)
        self.assertEqual(check("std::ofstream out(path);", "src/dev/diagnostics.cpp"), [])


if __name__ == "__main__":
    unittest.main()
