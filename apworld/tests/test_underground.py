"""World framework checks against the 34-check catalog, or the preview fixture, and slot contract."""

from collections import Counter
import os

from BaseClasses import CollectionState
from BaseClasses import ItemClassification
from Fill import distribute_items_restrictive
from test import bases

BASE_CHECKS = {611000, 611001, 611002, 611003}
BASE_ITEMS = Counter({610000: 2, 610001: 1, 610002: 1})
OLIVER = 611003
SEAL = 610004
GATED = {OLIVER}
# Choose the oracle independently of the package under test. See data/README.md and the
# placement journal in research/checks-rcu.md. The preview fixture is opt-in.
UNDERGROUND = os.environ.get("CODE_VEIN_TEST_PREVIEW") != "1"
if UNDERGROUND:
    BASE_CHECKS.update(range(611005, 611034))
    BASE_ITEMS.update(range(610005, 610025))
    # Three more Awake, a second Ichor and Vivifier, two more small shards and Queen Iron.
    BASE_ITEMS.update({610000: 3, 610006: 1, 610007: 2, 610008: 2, 610017: 1})
    GATED.update({611026, 611028})


class TestUnderground(bases.WorldTestBase):
    game = "Code Vein"

    def test_installed_archive(self):
        self.assertIsNotNone(self.world.zip_path)
        self.assertEqual(self.world.zip_path.name, "codevein.apworld")

    def gated(self):
        return bool(self.options.get("oliver_seal"))

    def test_active_checks_and_balanced_pool(self):
        extra_pickups = bool(self.options.get("extra_pickups"))
        checks = BASE_CHECKS | ({611004} if extra_pickups else set())
        items = BASE_ITEMS + (Counter({610003: 1}) if extra_pickups else Counter())
        # The Seal takes one Awake MJ018's place (data/README.md).
        if self.gated():
            items = items - Counter({610000: 1}) + Counter({SEAL: 1})

        locations = self.multiworld.get_unfilled_locations(self.player)
        self.assertEqual({location.address for location in locations}, checks)
        self.assertEqual(len(locations), len(checks))
        self.assertEqual(Counter(item.code for item in self.multiworld.itempool), items)
        state = CollectionState(self.multiworld)
        for location in locations:
            with self.subTest(location=location.name):
                self.assertEqual(
                    location.can_reach(state), not (self.gated() and location.address in GATED)
                )

    def test_classifications(self):
        # docs/scope.md. The Underground has no Regeneration thresholds. Awake is the
        # preview filler the Seal replaces, even in the extended pool.
        progression = {SEAL}
        useful = {610001, 610002}
        if UNDERGROUND:
            progression.add(610019)
            useful.update({610008, 610016, 610020, 610021, 610022, 610023, 610024})
        for item in self.multiworld.itempool:
            expected = ItemClassification.filler
            if item.code in progression:
                expected = ItemClassification.progression
            elif item.code in useful:
                expected = ItemClassification.useful
            with self.subTest(item=item.name):
                self.assertEqual(item.classification, expected)

    def test_seal_alone_opens_oliver_whether_or_not_his_reward_is_checked(self):
        oliver = self.world.get_location("RCU: Juggernaut Sledgehammer - Oliver Collins")
        event = self.world.get_location("Defeat Oliver Collins")
        for items in ((), ("Heavy Axe", "Juggernaut Sledgehammer", "Awake MJ018")):
            state = CollectionState(self.multiworld)
            for name in items:
                state.collect(self.world.create_item(name), True)
            with self.subTest(items=items):
                self.assertEqual(oliver.can_reach(state), not self.gated())
                self.assertEqual(event.can_reach(state), not self.gated())
            if self.gated():
                state.collect(self.world.create_item("Seal: Oliver Collins"), True)
                self.assertTrue(oliver.can_reach(state))
                self.assertTrue(event.can_reach(state))

    def test_fill_puts_the_seal_before_oliver(self):
        distribute_items_restrictive(self.multiworld)
        placed = {
            location.address: location.item.code
            for location in self.multiworld.get_locations(self.player)
            if location.address is not None
        }
        if self.gated():
            (seal_at,) = (address for address, code in placed.items() if code == SEAL)
            self.assertNotIn(seal_at, GATED)
        else:
            self.assertNotIn(SEAL, placed.values())
        self.multiworld.state.sweep_for_advancements()
        self.assertTrue(self.multiworld.completion_condition[self.player](self.multiworld.state))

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
        if self.gated():
            self.multiworld.state.collect(self.world.create_item("Seal: Oliver Collins"), True)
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
                "data_version": 3 if UNDERGROUND else 2,
                "goal": "oliver",
                "features": {
                    "extra_pickups": bool(self.options.get("extra_pickups")),
                    "oliver_seal": self.gated(),
                },
                "partner": self.options.get("partner", "none"),
            },
        )
        for value in self.world.fill_slot_data()["features"].values():
            self.assertIs(type(value), bool)


class TestExtraPickups(TestUnderground):
    options = {"extra_pickups": True}


class TestVanillaPartner(TestUnderground):
    options = {"partner": "vanilla"}


class TestOliverSeal(TestUnderground):
    options = {"oliver_seal": True}


class TestOliverSealExtraPickups(TestUnderground):
    options = {"oliver_seal": True, "extra_pickups": True}
