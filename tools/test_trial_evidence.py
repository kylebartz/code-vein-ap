"""The focused 140114 trial with synthetic journal lines, one change per negative."""

import contextlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import ap_generated_room
import trial_evidence

# Handwritten from the trial sheet and data/underground.json. Use the mod's own log
# formats (dev/journal.cc, cv/pickups.cc, cv/chests.cc and ap/).
_TARGETS = {
    611008: ("C", "DA_Item_Expendables_Recovery_1", 5),
    611018: ("C5", "DA_Item_GameSystem_Milestone_1", 10),
    611023: ("R3", "DA_Item_BuildUp_EnhancePlayer_1", 1),
    611026: ("UC5", "DA_DungeonKey_1", 1),
    611028: ("UC7", "DA_Item_GameSystem_ReturnCp_2", 1),
    611030: ("BP_ItemBox4_2171", "DA_JinkakuArticle_Drape2", 1),
}
_SAVED = "character binding: verified first save slot 3"
_BOUND = "Archipelago: character bound to slot 1, 0 offline checks merged"


def _counts():
    before = {article: 0 for _, article, _ in _TARGETS.values()}
    before["DA_Item_Expendables_Recovery_1"] = 2
    final = dict(
        before, DA_Item_Expendables_Recovery_1=7, DA_DungeonKey_1=1, DA_JinkakuArticle_Drape2=1
    )
    return {"before": before, "checkpoint": before.copy(), "final": final}


def _gain(tick, count):
    return f"journal ItemGained tick={tick} article=DA_Item_Expendables_Recovery_1 count={count}"


def _route():
    lines = [_SAVED, "Archipelago: connected as slot 1", _BOUND]
    for location, (short, article, count) in _TARGETS.items():
        level = "St02_St05_GameBP" if short == "UC5" else "St02_Underpass_GameBP"
        tick = location - 610000
        if location == 611030:
            lines.extend(
                [
                    f"chests: withheld the game's award of {short}",
                    f"journal ChestOpened tick={tick} actor={short} level={level} hold_value=1 "
                    f"contents=1 article_0={article} count_0=1 withheld=1",
                ]
            )
        else:
            actor = f"FieldTrigger_Item_{short}"
            fields = f"tick={tick + 1} actor={actor} level={level}"
            lines.extend(
                [
                    f"pickups: withheld the game's award of {actor} at tick {tick}",
                    f"journal PickupEvidence {fields}",
                    f"journal LocationTaken {fields} article={article} count={count} "
                    f"gained=0 hold_tick={tick + 1} hold_value=1 hold_persistent=1",
                ]
            )
        lines.append(f"Archipelago: sending check {location}")
        lines.append(f"Archipelago: confirmed check {location}")
    lines.extend(
        [
            "Archipelago: gave live item 610005 from location 611012",
            _gain(1040, 5),
            "Archipelago: gave live item 610019 from location 611014",
            "Archipelago: gave live item 610021 from location 611003",
        ]
    )
    return lines


def _log(lines):
    return "\n".join(f"12:34:56.{i:03} INFO  mod  {line}" for i, line in enumerate(lines))


class TrialEvidenceTest(unittest.TestCase):
    """One fresh, uninterrupted run from the first save through the third receipt."""

    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.package = Path(directory.name) / "codevein.apworld"
        package = Path(__file__).resolve().parents[1] / "apworld/package.py"
        subprocess.run(
            [sys.executable, str(package), "--output", str(cls.package)],
            check=True,
            stdout=subprocess.PIPE,
        )
        cls.catalog = ap_generated_room.read_catalog(cls.package)

    def check(self, lines, inventory=None):
        return trial_evidence.validate(_log(lines), self.catalog, inventory)

    def test_fresh_trial_needs_all_six_verdicts_and_real_counts(self):
        good = self.check(_route(), _counts())
        self.assertTrue(good["ok"], good)
        self.assertEqual(list(good["targets"]), list(_TARGETS))
        self.assertEqual({v for v, _ in good["targets"].values()}, {"withheld"})
        bare = self.check(_route())
        self.assertFalse(bare["ok"])
        self.assertEqual({v for v, _ in bare["targets"].values()}, {"unknown"})

    def test_the_first_save_is_not_a_room_binding(self):
        report = self.check([_SAVED], _counts())
        self.assertIn("no room binding", report["notes"])
        for substitute in (
            "",
            _SAVED,
            "character binding: snapshot slot 3",
            _BOUND.replace("slot 1", "slot 3"),
            _BOUND.replace("0 offline", "1 offline"),
        ):
            with self.subTest(substitute):
                lines = _route()
                lines[2] = substitute
                self.assertFalse(self.check(lines, _counts())["ok"])
        lines = _route()
        lines.remove(_SAVED)
        self.assertFalse(self.check(lines, _counts())["ok"])

    def test_one_character_from_verified_save_through_last_delivery(self):
        unload = 'journal SaveUnloaded tick=1012 via=""'
        load = "journal SaveLoaded tick=1013 via=ToFieldAsHost_FromTitle_ViaDecidedSavedataToLoad"
        new_game = "journal NewGame tick=1014"
        for index, events in (
            (1, [load]),  # Before the binding.
            (8, [unload, load]),  # Between the first two checks.
            (8, [unload]),
            (-1, [new_game]),  # Before the veil arrives.
        ):
            with self.subTest(index=index, events=events):
                lines = _route()
                lines[index:index] = events
                report = self.check(lines, _counts())
                self.assertFalse(report["ok"])
                self.assertTrue(any("character transition" in note for note in report["notes"]))
                if index == 8:
                    self.assertEqual(report["targets"][611018][0], "unknown")

        lines = [new_game, *_route(), unload]
        lines.insert(2, "journal NewGameSaved tick=1015")
        self.assertTrue(self.check(lines, _counts())["ok"])

    def test_only_one_binding_after_first_save_and_before_checks_and_grants(self):
        for index in (0, 6, 8, -1):
            with self.subTest(index):
                lines = _route()
                lines.insert(index, lines.pop(2))
                report = self.check(lines, _counts())
                self.assertFalse(report["ok"])
                if index == 8:
                    self.assertTrue(any("sent before binding" in note for note in report["notes"]))
        self.assertFalse(self.check([*_route(), _BOUND], _counts())["ok"])

    def test_no_queued_extra_or_duplicate_check_or_unlogged_grants(self):
        for line in (
            "check 611008 queued for this unbound character",
            "check 611008 queued for reconnect",
            "sending check 611001",
            "confirmed check 611026",
            "sending check 611026",
            "received 2 items while away",
            "gave found item 610003 from location 611004",
        ):
            with self.subTest(line):
                lines = _route()
                lines.insert(8, f"Archipelago: {line}")
                self.assertFalse(self.check(lines, _counts())["ok"])

    def test_missing_ack_wrong_order_or_early_delivery(self):
        for index in (6, 7, -4):
            lines = _route()
            lines.pop(index)
            self.assertFalse(self.check(lines, _counts())["ok"])
        for first, second in ((6, 11), (6, 7), (-1, -2), (-4, -5)):
            lines = _route()
            lines[first], lines[second] = lines[second], lines[first]
            self.assertFalse(self.check(lines, _counts())["ok"])

    def test_deliveries_are_live_unique_and_from_the_expected_location(self):
        for replacement in (
            "found item 610021 from location 611003",
            "live item 610021 from location 611004",
            "live item 610020 from location 611003",
        ):
            lines = _route()
            lines[-1] = "Archipelago: gave " + replacement
            self.assertFalse(self.check(lines, _counts())["ok"])
        log = _log(_route())
        repeated = log + "\n" + log.splitlines()[-2] + "\n" + log.splitlines()[-1]
        self.assertFalse(trial_evidence.validate(repeated, self.catalog, _counts())["ok"])

    def test_an_unidentified_or_ambiguous_withhold_does_not_count(self):
        for old, new in (
            ("of FieldTrigger_Item_C at", "of a removed trigger at"),
            ("hold_persistent=1", "hold_persistent=0"),
            ("article=DA_Item_Expendables_Recovery_1", "article=SomethingElse"),
            ("count=5", "count=4"),
            ("PickupEvidence tick=1009", "PickupEvidence tick=1010"),
            ("at tick 1008", "at tick 1111"),
            ("hold_tick=1009", "hold_tick=none"),
            ("level=St02_St05_GameBP", "level=another"),
            ("withheld=1", ""),
            ("article_0=DA_JinkakuArticle_Drape2", "article_0=another"),
        ):
            with self.subTest(old):
                log = _log(_route()).replace(old, new, 1)
                self.assertFalse(trial_evidence.validate(log, self.catalog, _counts())["ok"])

    def test_an_empty_or_older_catalog_cannot_describe_the_six(self):
        for catalog in ({"data_version": 2}, dict(self.catalog, locations=[])):
            with self.assertRaises(ValueError):
                trial_evidence.validate(_log(_route()), catalog, _counts())

    def test_the_six_withholds_precede_the_six_sends(self):
        lines = _route()
        lines.insert(7, lines.pop(3))
        self.assertFalse(self.check(lines, _counts())["ok"])

    def test_extra_vanilla_count_at_the_checkpoint_is_a_double(self):
        for location, (_, article, count) in _TARGETS.items():
            with self.subTest(location):
                inventory = _counts()
                inventory["checkpoint"][article] += count
                inventory["final"][article] += count
                result = self.check(_route(), inventory)
                self.assertEqual(result["targets"][location][0], "double")
                self.assertFalse(result["ok"])

    def test_owned_map_missing_or_invalid_inventory_cannot_prove_a_withhold(self):
        for n in (True, -1, 1, None, 0.0):
            inventory = _counts()
            inventory["before"]["DA_DungeonKey_1"] = n
            self.assertFalse(self.check(_route(), inventory)["ok"])
        for n in (True, -1):
            inventory = _counts()
            for stage in inventory.values():
                stage["DA_Item_GameSystem_ReturnCp_2"] = n
            self.assertFalse(self.check(_route(), inventory)["ok"])
        for stage in ("before", "checkpoint", "final"):
            inventory = _counts()
            inventory[stage].pop("DA_JinkakuArticle_Drape2")
            self.assertFalse(self.check(_route(), inventory)["ok"])

    def test_a_logged_gain_is_evidence_even_without_counts(self):
        for extra in ([_gain(1008, 1)] * 5, [_gain(1009, 5)]):
            lines = _route()
            lines[6:6] = extra
            self.assertEqual(self.check(lines)["targets"][611008][0], "double")
            self.assertEqual(self.check(lines, _counts())["targets"][611008][0], "unknown")
        lines = _route() + [_gain(1041, 5)]
        self.assertFalse(self.check(lines, _counts())["ok"])

    def test_missing_check_with_concrete_pickup_evidence_is_lost(self):
        for gained in ("0", "1"):
            lines = _route()
            del lines[6:8]
            lines[5] = lines[5].replace("gained=0", f"gained={gained}")
            self.assertEqual(self.check(lines)["targets"][611008][0], "lost")

    def test_cli_accepts_the_trial_and_rejects_bad_inputs(self):
        folder = self.package.parent
        log = folder / "synthetic.log"
        counts = folder / "counts.json"
        log.write_text(_log(_route()), encoding="utf-8")
        counts.write_text(json.dumps(_counts()), encoding="utf-8")
        args = [str(log), "--inventory", str(counts), "--apworld", str(self.package)]
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(trial_evidence.main(args), 0)
            counts.write_text("{}", encoding="utf-8")
            self.assertEqual(trial_evidence.main(args), 1)
            counts.write_text("{", encoding="utf-8")
            self.assertEqual(trial_evidence.main(args), 1)


if __name__ == "__main__":
    unittest.main()
