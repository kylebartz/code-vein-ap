"""World framework checks against the #73 preview catalog and slot contract."""

from collections import Counter

from BaseClasses import CollectionState
from test import bases

BASE_CHECKS = {611000, 611001, 611002, 611003}
BASE_ITEMS = Counter({610000: 2, 610001: 1, 610002: 1})


class TestUnderground(bases.WorldTestBase):
    game = "Code Vein"

    def test_installed_archive(self):
        self.assertIsNotNone(self.world.zip_path)
        self.assertEqual(self.world.zip_path.name, "codevein.apworld")

    def test_active_checks_and_balanced_pool(self):
        extra_pickups = bool(self.options.get("extra_pickups"))
        checks = BASE_CHECKS | ({611004} if extra_pickups else set())
        items = BASE_ITEMS + (Counter({610003: 1}) if extra_pickups else Counter())

        locations = self.multiworld.get_unfilled_locations(self.player)
        self.assertEqual({location.address for location in locations}, checks)
        self.assertEqual(len(locations), len(checks))
        self.assertEqual(Counter(item.code for item in self.multiworld.itempool), items)
        state = CollectionState(self.multiworld)
        for location in locations:
            with self.subTest(location=location.name):
                self.assertTrue(location.can_reach(state))

    def test_oliver_event_completes_without_check_reward(self):
        (event,) = (
            location
            for location in self.multiworld.get_locations(self.player)
            if location.address is None
        )
        boss = next(
            location
            for location in self.multiworld.get_locations(self.player)
            if location.address == 611003
        )
        self.assertTrue(event.locked)
        self.assertIsNone(event.item.code)
        self.assertEqual(event.item.player, self.player)
        self.assertTrue(boss.can_reach(self.multiworld.state))
        self.assertTrue(event.can_reach(self.multiworld.state))
        self.assertIsNone(boss.item)
        complete = self.multiworld.completion_condition[self.player]
        self.assertFalse(complete(self.multiworld.state))
        self.multiworld.state.sweep_for_advancements()
        self.assertTrue(complete(self.multiworld.state))

    def test_slot_data_matches_contract(self):
        self.assertEqual(
            self.world.fill_slot_data(),
            {
                "slot_data_version": 1,
                "data_version": 1,
                "goal": "oliver",
                "features": {"extra_pickups": bool(self.options.get("extra_pickups"))},
                "partner": self.options.get("partner", "none"),
            },
        )
        self.assertIs(type(self.world.fill_slot_data()["features"]["extra_pickups"]), bool)


class TestExtraPickups(TestUnderground):
    options = {"extra_pickups": True}


class TestVanillaPartner(TestUnderground):
    options = {"partner": "vanilla"}
