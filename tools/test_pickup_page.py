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
    # Input provenance is independent of the observed pixels.
    send: bool = dataclasses.field(default=False, compare=False)


# Mixed fixtures from the offline #107 study. "AP" denotes the standard app icon.
MIXED = (
    Row(1, "Heavy Axe", "x 1", "native Heavy Axe"),
    Row(2, "Bow", "Sent to Script", "AP", send=True),
    Row(3, "Heavy Axe", "x 1", "native Heavy Axe"),
    Row(4, "Hookshot", "Sent to Script", "AP", send=True),
    Row(5, "Awake MJ018", "x 2", "native Awake MJ018"),
    Row(6, "Map Height", "Sent to Script", "AP", send=True),
    Row(7, "Antique Coin", "x 1", "native Antique Coin"),
    Row(8, "Awake MJ018", "Sent to Alice", "AP", send=True),
    Row(9, "Sledgehammer", "x 1", "native Sledgehammer"),
    Row(10, "Awake MJ018", "x 1", "native Awake MJ018"),
    Row(11, "Bow", "Sent to Alice", "AP", send=True),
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
    visible = tuple(row for row in inputs[:4] if not row.send)
    queued = tuple(row for row in reversed(inputs[4:]) if not row.send)
    pages = tuple(queued[i : i + 4] for i in range(0, len(queued), 4))
    if tuple(remaining) != visible or tuple(tuple(page) for page in later) != pages:
        raise ValueError("stale send or damaged native pickup")


@dataclasses.dataclass(frozen=True)
class RetirementTrace:
    """Observations before expiry, at the next drain and after an optional late gain."""

    visible: tuple[Row, ...]
    overflow: tuple[Row, ...]
    following: tuple[Row, ...]
    events: tuple[tuple[str, int], ...]


def check_retirement(inputs, retired, trace, *, late_gain=None):
    """Check the proposed page boundary after selective cleanup (#107).

    Inputs are submissions before the first expiry. Supply the departing sends'
    ordinals independently of the capture. Overflow is in storage order. Record
    each arm with its submission ordinal and expiry with the ordinal that armed
    it. For an empty drain, record StartHiding and OnHide as hide and end
    with that same ordinal. Only then submit the optional late gain.
    """
    rows = tuple(inputs)
    ordinals = [row.ordinal for row in rows]
    if late_gain is not None:
        ordinals.append(late_gain.ordinal)
    if not rows or len(set(ordinals)) != len(ordinals):
        raise ValueError("empty or ambiguous capture")
    removed = set(retired)
    if not removed <= {row.ordinal for row in rows if row.send}:
        raise ValueError("unknown send or retired gain")

    visible = tuple(row for row in rows[:4] if row.ordinal not in removed)
    overflow = tuple(row for row in rows[4:] if row.ordinal not in removed)
    following = overflow[-4:][::-1]
    events = [("arm", row.ordinal) for row in rows[:4]]
    events.append(("expire", rows[:4][-1].ordinal))
    if not overflow:
        events.append(("hide", rows[:4][-1].ordinal))
        events.append(("end", rows[:4][-1].ordinal))
    if late_gain is not None:
        if overflow or late_gain.send:
            raise ValueError("expected a real gain after final hide")
        following = (late_gain,)
    events.extend(("arm", row.ordinal) for row in following)
    if trace != RetirementTrace(visible, overflow, following, tuple(events)):
        raise ValueError("wrong survivors, overflow, next page or timer events")


class RetirementTest(unittest.TestCase):
    """Hand-written controls for the proposed detach contract in research/native-ui.md."""

    def test_middle_removal_keeps_the_original_boundary(self):
        first, send, third = MIXED[:3]
        fourth = dataclasses.replace(MIXED[8], ordinal=4)
        fifth = MIXED[4]
        sixth = dataclasses.replace(MIXED[9], ordinal=6)
        seventh = MIXED[6]
        inputs = (first, send, third, fourth, fifth, sixth, seventh)
        trace = RetirementTrace(
            (first, third, fourth),
            (fifth, sixth, seventh),
            (seventh, sixth, fifth),
            (
                ("arm", 1),
                ("arm", 2),
                ("arm", 3),
                ("arm", 4),
                ("expire", 4),
                ("arm", 7),
                ("arm", 6),
                ("arm", 5),
            ),
        )
        check_retirement(inputs, {2}, trace)
        for damaged in (
            dataclasses.replace(trace, visible=(first, third, sixth)),
            dataclasses.replace(trace, visible=(*trace.visible, sixth)),
            dataclasses.replace(trace, following=(seventh, fifth)),
        ):
            with self.assertRaises(ValueError):
                check_retirement(inputs, {2}, damaged)

    def test_empty_visible_page_still_expires(self):
        sends = (MIXED[1], MIXED[3], MIXED[5], MIXED[7])
        retired = {2, 4, 6, 8}
        gain = MIXED[8]
        expiry = (("arm", 2), ("arm", 4), ("arm", 6), ("arm", 8), ("expire", 8))
        before = RetirementTrace((), (gain,), (gain,), (*expiry, ("arm", 9)))
        after = RetirementTrace((), (), (gain,), (*expiry, ("hide", 8), ("end", 8), ("arm", 9)))
        check_retirement((*sends, gain), retired, before)
        check_retirement(sends, retired, after, late_gain=gain)
        for events in (expiry[:-1], (*expiry, ("hide", 8)), (*expiry, ("arm", 9), ("arm", 9))):
            with self.assertRaises(ValueError):
                check_retirement(
                    (*sends, gain), retired, dataclasses.replace(before, events=events)
                )
        for events in (before.events, (*expiry, ("hide", 8), ("arm", 9))):
            with self.assertRaises(ValueError):
                check_retirement(
                    sends, retired, dataclasses.replace(after, events=events), late_gain=gain
                )

    def test_only_departing_sends_leave_overflow(self):
        gains = (MIXED[0], MIXED[2], MIXED[4], MIXED[6])
        old, gain, new, last = MIXED[1], MIXED[8], MIXED[10], MIXED[11]
        inputs = (*gains, old, gain, new, last)
        trace = RetirementTrace(
            gains,
            (gain, new, last),
            (last, new, gain),
            (
                ("arm", 1),
                ("arm", 3),
                ("arm", 5),
                ("arm", 7),
                ("expire", 7),
                ("arm", 12),
                ("arm", 11),
                ("arm", 9),
            ),
        )
        # A repeated detach of the old attachment must leave the new Bow alone.
        check_retirement(inputs, [2, 2], trace)
        for wrong in ((old, gain, new, last), (gain, last), (last, new, gain)):
            with self.assertRaises(ValueError):
                check_retirement(inputs, [2, 2], dataclasses.replace(trace, overflow=wrong))


class PickupPageTest(unittest.TestCase):
    def test_stock_icon_survives_detach_only_for_gains(self):
        # Provenance comes from the submissions. All eight use the same icon and count.
        first = tuple(Row(i, "Regen Inducer", "x 1", "stock") for i in range(1, 5))
        alice = Row(5, "Hookshot — Sent to Alice", "x 1", "stock", send=True)
        gain = Row(6, "Regen Inducer", "x 1", "stock")
        bob = Row(7, "Hookshot — Sent to Bob", "x 1", "stock", send=True)
        last = Row(8, "Regen Inducer", "x 1", "stock")
        inputs = (*first, alice, gain, bob, last)

        check_burst(inputs, range(1, 9), (first, (last, bob, gain, alice)))
        for wrong in (bob.item, "Hookshot", "Hookshot — Sent to Al…"):
            changed = dataclasses.replace(alice, item=wrong)
            with self.subTest(wrong=wrong), self.assertRaises(ValueError):
                check_burst(inputs, range(1, 9), (first, (last, bob, gain, changed)))

        check_detach(inputs, first, ((last, gain),))
        with self.assertRaises(ValueError):
            check_detach(inputs, first, ((last, bob, gain),))

        trace = RetirementTrace(
            first,
            (gain, last),
            (last, gain),
            (
                ("arm", 1),
                ("arm", 2),
                ("arm", 3),
                ("arm", 4),
                ("expire", 4),
                ("arm", 8),
                ("arm", 6),
            ),
        )
        check_retirement(inputs, {5, 7}, trace)
        with self.assertRaises(ValueError):
            check_retirement(inputs, {5, 6, 7}, trace)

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
            2,
            "Progressive Bow of Light and Shadow Upgrade",
            "Sent to Bartholomew_1234",
            "AP",
            send=True,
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
