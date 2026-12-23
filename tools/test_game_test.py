"""Tests of game_test.py."""

from pathlib import Path
import sys
import unittest

# Tools share code by importing each other from this folder (never from the current one).
sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_test  # pylint: disable=wrong-import-position

EXPECTED = ["build", "names", "reload"]


class SuitesFileTest(unittest.TestCase):
    def test_names_without_comments_or_blanks(self):
        text = "# the suites\nbuild\n\nnames  # by name\n  reload\n"
        self.assertEqual(game_test.expected_suites(text), EXPECTED)


class ProblemsTest(unittest.TestCase):
    def test_all_passed_is_no_problem(self):
        report, wrong = game_test.problems("pass build\npass names\npass reload\n", EXPECTED, False)
        self.assertEqual(report, ["pass build", "pass names", "pass reload"])
        self.assertEqual(wrong, [])

    def test_a_fail_is_a_problem_with_its_reason(self):
        _, wrong = game_test.problems(
            "pass build\nfail names: name 0 is X, not None\npass reload\n", EXPECTED, False
        )
        self.assertEqual(wrong, ["names failed: name 0 is X, not None"])

    def test_a_skip_is_a_problem_unless_allowed(self):
        reply = "pass build\npass names\nskip reload: no hot reload yet\n"
        self.assertEqual(
            game_test.problems(reply, EXPECTED, False)[1],
            ["reload was skipped: no hot reload yet"],
        )
        self.assertEqual(game_test.problems(reply, EXPECTED, True)[1], [])

    def test_missing_and_unknown_suites_are_problems(self):
        _, wrong = game_test.problems("pass build\npass extra\npass reload\n", EXPECTED, False)
        self.assertEqual(wrong, ["extra is not in the expected list", "names didn't run"])

    def test_a_line_that_isnt_a_result_is_a_problem(self):
        _, wrong = game_test.problems(
            "pass build\nweird\npass names\npass reload\n", EXPECTED, False
        )
        self.assertEqual(wrong, ["not a suite's result: 'weird'"])


if __name__ == "__main__":
    unittest.main()
