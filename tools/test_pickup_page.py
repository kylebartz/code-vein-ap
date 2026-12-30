"""Portable comparison fixture for pickup page observations, without a game or clock."""

import dataclasses
import unittest


@dataclasses.dataclass(frozen=True)
class Row:
    """One observed row, identified by submission ordinal even for identical pickups."""

    ordinal: int
    item: str
    label: str
    icon: str


# Mixed fixtures from the offline #107 study. "AP" denotes the standard app icon.
MIXED = (
    Row(1, "Heavy Axe", "x 1", "native Heavy Axe"),
    Row(2, "Bow", "Sent to Script", "AP"),
    Row(3, "Heavy Axe", "x 1", "native Heavy Axe"),
    Row(4, "Hookshot", "Sent to Script", "AP"),
    Row(5, "Awake MJ018", "x 2", "native Awake MJ018"),
    Row(6, "Map Height", "Sent to Script", "AP"),
    Row(7, "Antique Coin", "x 1", "native Antique Coin"),
    Row(8, "Awake MJ018", "Sent to Alice", "AP"),
    Row(9, "Sledgehammer", "x 1", "native Sledgehammer"),
    Row(10, "Awake MJ018", "x 1", "native Awake MJ018"),
    Row(11, "Bow", "Sent to Alice", "AP"),
    Row(12, "Heavy Axe", "x 1", "native Heavy Axe"),
)

# Steam #126 captures in research/pickup-ui.md, for submissions before the first hide.
ORDER = {
    8: ((1, 2, 3, 4), (8, 7, 6, 5)),
    12: ((1, 2, 3, 4), (12, 11, 10, 9), (8, 7, 6, 5)),
}


def check_burst(inputs, admissions, pages):
    """Compare page admissions and complete page snapshots with the recorded order."""
    if len({row.ordinal for row in inputs}) != len(inputs):
        raise ValueError("ambiguous submission ordinal")
    if tuple(admissions) != tuple(row.ordinal for row in inputs):
        raise ValueError("unexpected admission or replay")
    check_pages(inputs, pages)


def check_pages(inputs, pages):
    """Validate #107 mixed JSON triples or identified Rows against the #126 captures.

    Pass the original inputs in submission order and observations grouped by page.
    Triples alone cannot distinguish a replay from another identical pickup.
    """
    if len(inputs) not in ORDER:
        raise ValueError("no recorded order for this burst size")
    expected = tuple(tuple(inputs[i - 1] for i in page) for page in ORDER[len(inputs)])
    if tuple(tuple(page) for page in pages) != expected:
        raise ValueError("wrong page order or row contents")


def check_silent(admissions, pages):
    """A menu holding new work or a replay in an empty field must stay empty."""
    if admissions or pages:
        raise ValueError("unexpected admission or display")


def check_detach(inputs, remaining, later):
    """Compare surviving rows and subsequent pages after detach during page one."""
    visible = tuple(row for row in inputs[:4] if row.icon != "AP")
    queued = tuple(row for row in reversed(inputs[4:]) if row.icon != "AP")
    pages = tuple(queued[i : i + 4] for i in range(0, len(queued), 4))
    if tuple(remaining) != visible or tuple(tuple(page) for page in later) != pages:
        raise ValueError("stale send or damaged native pickup")


class PickupPageTest(unittest.TestCase):
    def test_mixed_pages(self):
        for size in (8, 12):
            rows = MIXED[:size]
            admissions = range(1, size + 1)
            pages = [rows[:4], rows[4:8][::-1]]
            if size == 12:
                pages.insert(1, rows[8:12][::-1])
            check_burst(rows, admissions, pages)
            with self.assertRaises(ValueError):
                check_burst(rows, admissions, [rows[:4], rows[4:8], *pages[2:]])
            with self.assertRaises(ValueError):
                check_burst(rows, admissions, pages[:-1])
            with self.assertRaises(ValueError):
                check_burst(rows, admissions, [*pages, pages[-1]])

    def test_ambiguous_capture(self):
        rows = list(MIXED[:8])
        with self.assertRaises(ValueError):
            check_pages(rows[:4], [rows[:4]])
        rows[2] = rows[0]
        with self.assertRaises(ValueError):
            check_burst(rows, [row.ordinal for row in rows], [rows[:4], rows[4:][::-1]])

    def test_long_destination_and_identical_sends(self):
        long_send = Row(
            2, "Progressive Bow of Light and Shadow Upgrade", "Sent to Bartholomew_1234", "AP"
        )
        rows = list(MIXED[:8])
        rows[1] = long_send
        rows[7] = dataclasses.replace(long_send, ordinal=8)
        check_pages(rows, [rows[:4], rows[4:][::-1]])
        for wrong in (long_send, dataclasses.replace(rows[7], label="Sent to Barthol…")):
            with self.assertRaises(ValueError):
                check_pages(rows, [rows[:4], [wrong, *rows[6:3:-1]]])

    def test_reused_slot(self):
        # The two Bows have different recipients. Awake appears as both send and gain.
        pages = [MIXED[:4], MIXED[8:][::-1], MIXED[4:8][::-1]]
        for page, slot, change in (
            (1, 1, {"label": "Sent to Script"}),
            (2, 0, {"label": "x 1"}),
            (2, 3, {"icon": "AP"}),
            (2, 3, {"label": "x 1"}),
            (0, 2, {"ordinal": 1}),
        ):
            damaged = [list(rows) for rows in pages]
            damaged[page][slot] = dataclasses.replace(damaged[page][slot], **change)
            with self.subTest(change=change), self.assertRaises(ValueError):
                check_burst(MIXED, range(1, 13), damaged)

    def test_menu_resume_and_replay(self):
        check_silent([], [])
        check_burst(MIXED[:8], range(1, 9), [MIXED[:4], MIXED[4:8][::-1]])
        with self.assertRaises(ValueError):
            check_silent([2], [])
        with self.assertRaises(ValueError):
            check_silent([], [[MIXED[1]]])
        with self.assertRaises(ValueError):
            check_burst(MIXED[:8], [*range(1, 9), 2], [MIXED[:4], MIXED[4:8][::-1]])

    def test_detach_on_first_page(self):
        visible = [MIXED[0], MIXED[2]]
        later = [[MIXED[11], MIXED[9], MIXED[8], MIXED[6]], [MIXED[4]]]
        check_detach(MIXED, visible, later)
        for stale in (MIXED[1], MIXED[10]):
            with self.assertRaises(ValueError):
                check_detach(MIXED, visible, [later[0], [stale, MIXED[4]]])
        with self.assertRaises(ValueError):
            check_detach(MIXED, MIXED[:4], later)
        with self.assertRaises(ValueError):
            check_detach(MIXED, visible, later[:-1])
        with self.assertRaises(ValueError):
            check_detach(MIXED, visible, [later[0] + later[1]])


if __name__ == "__main__":
    unittest.main()
