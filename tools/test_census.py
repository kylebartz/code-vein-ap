"""Tests for census.py on a made-up extract and community lists: `task test`."""

from collections import Counter
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest

import census

ITEM = ["BP_FieldTriggerItem", "BP_FieldTriggerItemBase", "FieldTriggerItemBase"]
CHEST = ["BP_ItemBox", "BP_ItemChestBase", "ItemChestBase"]
BOSS = ["BP_BossArea", "BP_BossAreaBase", "BossAreaBase"]
MISTLE = ["BP_CheckPoint", "BP_CheckPointBase", "CheckPointBase"]
CHAIR = ["BP_FieldTriggerMessage_SittingChair1", "BP_FieldTriggerItemBase", "FieldTriggerItemBase"]
HAZE = ["BP_LostExp", "FTLostExp", "FieldTriggerItemBase"]
ENEMY = ["BP_SlaveVampire_Sword_St02Underpass", "BP_SlaveVampire", "EnemyCommonBase"]

IRON = "CodeVein/Content/Items/Category/BuildUp/DA_Item_QueenIron"
AXE = "CodeVein/Content/Characters/Blueprints/Player/Weapons/Hammer/DA_WeaponArticle_Hammer_B"
PART = "CodeVein/Content/Items/Category/BloodCrystal/DA_Item_BloodCrystal_Hunter_A"
EAGLE = "CodeVein/Content/Items/Category/Key/DA_Item_Important_Key_3"
REGEN = "CodeVein/Content/Items/Category/ItemHeal/DA_ItemHeal"
MAP = "CodeVein/Content/Environment/St02_Underpass/Maps/St02_Underpass_GameBP.umap"
EXIT_MAP = "CodeVein/Content/Environment/St02_Underpass/Maps/St02_St05_Exit_GameBP.umap"
ENEMY_MAP = "CodeVein/Content/Environment/St02_Underpass/Maps/St02_Underpass_Enemy.umap"


def ref(asset: str) -> dict:
    return {"ObjectName": "ItemArticleBase'x'", "ObjectPath": asset + ".0"}


def actor(map_path, name, classes, location=(0.0, 0.0, 0.0), inherited=None, **properties):
    """An extracted actor: the properties it stores, over those its class defaults give."""
    return {
        "map": map_path,
        "level": "PersistentLevel",
        "actor": name,
        "classes": classes,
        "location": list(location),
        "properties": {**(inherited or {}), **properties},
        "own_properties": list(properties),
    }


def article(asset, name, article_id, flag, kind="ItemArticleBase") -> dict:
    return {
        "asset": asset + ".uasset",
        "object": Path(asset).name,
        "classes": [kind],
        "name": name,
        "properties": {
            "ArticleID": article_id,
            "ArticleFlagSymbol": flag,
            "bIsUseArticleFlag": True,
        },
    }


ACTORS = [
    actor(MAP, "BP_FieldTriggerItem1", ITEM, ItemArticle=ref(IRON), ItemCount=1),
    # The same actor name in another level of the area, and the same article: one flag, two
    # locations.
    actor(EXIT_MAP, "BP_FieldTriggerItem1", ITEM, (500.0, 0.0, 0.0), ItemArticle=ref(IRON)),
    actor(MAP, "BP_FieldTriggerItemKetsuei_3", ITEM, (900.0, 0.0, 0.0), ItemArticle=ref(PART)),
    actor(
        MAP,
        "BP_ItemBox2_1139",
        CHEST,
        (1500.0, 0.0, 0.0),
        SpawnItemInfos=[{"ItemArticle": ref(AXE), "ItemCount": 1}],
    ),
    actor(
        ENEMY_MAP,
        "BP_BossArea_St02",
        BOSS,
        BossDefeatSymbol="Boss_St02",
        BossAreaRewards=[{"ItemArticle": ref(AXE), "ItemCount": 1}],
    ),
    actor(ENEMY_MAP, "BP_BossArea1", BOSS, BossDefeatSymbol="Boss_St02_Sub1", bNotGoal=True),
    actor(MAP, "BP_CheckPoint2_482", MISTLE, ARRIVED_FLAG="St02_Underpass_GameBP.BP_CheckPoint2"),
    # A chair holds only the placeholder article its Blueprint base class gives.
    actor(
        MAP,
        "BP_FieldTriggerMessage_SittingChair1",
        CHAIR,
        inherited={"ItemArticle": ref(REGEN), "PriorityType": "EFieldTriggerPriorityType::Message"},
    ),
    actor(MAP, "BP_LostExp1", HAZE, ItemArticle=ref(IRON)),
    # An enemy that drops a key once, behind its own symbol, besides its weighted pool; and one
    # with only a pool, which is no location.
    {
        **actor(ENEMY_MAP, "BP_SlaveVampire_Sword_St02Underpass_7", ENEMY),
        "drops": [
            {"ItemArticle": ref(IRON), "Weight": 20, "DropProgressSymbol": ""},
            {"ItemArticle": None, "Weight": 80, "DropProgressSymbol": ""},
            {"ItemArticle": ref(EAGLE), "Weight": 100, "DropProgressSymbol": "IAF_Important_Key_3"},
        ],
    },
    {
        **actor(ENEMY_MAP, "BP_SlaveVampire_Sword_St02Underpass_8", ENEMY),
        "drops": [{"ItemArticle": ref(IRON), "Weight": 100, "DropProgressSymbol": ""}],
    },
]

ARTICLES = [
    article(IRON, "Queen Iron", "Item_QueenIron_NAME", "IAF_QueenIron"),
    article(EAGLE, "Eagle Key", "Item_Important_Key_3_NAME", "IAF_Important_Key_3"),
    article(AXE, "Heavy Axe", "Weapon_5010_NAME", "WAF_Hammer_B", "WeaponArticleBase"),
    # Two articles under one ArticleID, as the game's gifts and their "Past" twins are.
    article(PART, "Hunter Vestige Part A", "Weapon_5010_NAME", "IAF_BloodCrystal_Hunter_A"),
]

MANUAL = [
    {"name": "RCU, Item In Front Of Mistle (Queen Iron)", "category": ["Ruined City Underground"]},
    {"name": "RCU, Item In 1st Chest (Heavy Axe +3)", "category": ["Ruined City Underground"]},
    # A chest only as a landmark: a ground item.
    {"name": "RCU, Item By 1st Chest (Queen Iron)", "category": ["Ruined City Underground"]},
    # A typo the similar-name pass accepts.
    {"name": "RCU, Vestige (Hunted Vestige Part A)", "category": ["Ruined City Underground"]},
    {"name": "Beat Oliver Collins", "category": ["Ruined City Underground"]},
    {"name": "RCU, Enemy Drop (Eagle Key)", "category": ["Ruined City Underground"]},
    {"name": "RCU, Quest Item (Yellowed Book)", "category": ["Ruined City Underground"]},
    {"name": "Starting Weapon", "category": ["Starting Locations"], "region": "Ruined City"},
]

GUIDE = "\n".join(
    [
        "# area\titem\tcount\tcontainer",
        "Ruined City Underground\tQueen Iron\t2\tground",
        "Ruined City Underground\tHeavy Axe\t1\tchest",
    ]
)


def write_census(folder: Path) -> None:
    def lines(name: str, records: list[dict]) -> None:
        text = "".join(json.dumps(r) + "\n" for r in records)
        (folder / name).write_text(text, encoding="utf-8")

    lines("actors.jsonl", ACTORS)
    lines("articles.jsonl", ARTICLES)
    lines("tables.jsonl", [{"asset": "DT_X", "row_struct": "STR_TradeItemInfo", "rows": {"a": 1}}])
    community = folder / "community"
    community.mkdir()
    (community / "locations.json").write_text(json.dumps(MANUAL), encoding="utf-8")
    (community / "fextralife.tsv").write_text(GUIDE, encoding="utf-8")


class PlacementTest(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        write_census(Path(self.folder.name))
        self.census = census.read_census(Path(self.folder.name))

    def tearDown(self):
        self.folder.cleanup()

    def test_kinds_and_areas(self):
        kinds = {p.actor_path: (p.kind, p.area) for p in self.census.placements}
        area = "Ruined City Underground"
        self.assertEqual(
            kinds,
            {
                "St02_Underpass_GameBP.BP_FieldTriggerItem1": ("ground", area),
                "St02_St05_Exit_GameBP.BP_FieldTriggerItem1": ("ground", area),
                "St02_Underpass_GameBP.BP_FieldTriggerItemKetsuei_3": ("vestige", area),
                "St02_Underpass_GameBP.BP_ItemBox2_1139": ("chest", area),
                "St02_Underpass_Enemy.BP_BossArea_St02": ("boss", area),
                "St02_Underpass_Enemy.BP_BossArea1": ("miniboss", area),
                "St02_Underpass_GameBP.BP_CheckPoint2_482": ("mistle", area),
                "St02_Underpass_Enemy.BP_SlaveVampire_Sword_St02Underpass_7": ("drop", area),
            },
        )
        self.assertEqual(
            self.census.skipped,
            {
                "BP_FieldTriggerMessage_SittingChair1": 1,
                "BP_LostExp": 1,
                "BP_SlaveVampire_Sword_St02Underpass": 1,
            },
        )

    def test_articles_of_a_chest_and_a_boss(self):
        by_path = {p.actor_path: p for p in self.census.placements}
        self.assertEqual(by_path["St02_Underpass_GameBP.BP_ItemBox2_1139"].articles, [(AXE, 1)])
        self.assertEqual(by_path["St02_Underpass_Enemy.BP_BossArea_St02"].articles, [(AXE, 1)])
        drop = by_path["St02_Underpass_Enemy.BP_SlaveVampire_Sword_St02Underpass_7"]
        self.assertEqual(
            (drop.articles, drop.once_symbols), ([(EAGLE, 1)], ["IAF_Important_Key_3"])
        )

    def test_key_collisions(self):
        found = census.key_collisions(self.census)
        self.assertEqual(found["actor path (level.actor)"], {})
        self.assertEqual(
            found["actor name alone"],
            {"BP_FieldTriggerItem1": ["St02_Underpass_GameBP", "St02_St05_Exit_GameBP"]},
        )
        self.assertEqual(
            found["vanilla article's ArticleFlagSymbol"],
            {
                "IAF_QueenIron": [
                    "St02_Underpass_GameBP.BP_FieldTriggerItem1",
                    "St02_St05_Exit_GameBP.BP_FieldTriggerItem1",
                ]
            },
        )
        self.assertEqual(found["article ArticleID"], {"Weapon_5010_NAME": [AXE, PART]})
        self.assertEqual(found["article object name"], {})
        self.assertEqual(found["boss BossDefeatSymbol"], {})

    def test_a_drop_symbol_on_two_enemies_collides(self):
        once = {"ItemArticle": ref(EAGLE), "Weight": 100, "DropProgressSymbol": "St02_Drop01"}
        enemies = [
            {**actor(ENEMY_MAP, name, ENEMY), "drops": [once]} for name in ("Enemy_1", "Enemy_2")
        ]
        placed = census.Census([census.placement_of(e) for e in enemies], {}, [], Counter())
        self.assertEqual(
            census.key_collisions(placed)["drop DropProgressSymbol"],
            {"St02_Drop01": ["St02_Underpass_Enemy.Enemy_1", "St02_Underpass_Enemy.Enemy_2"]},
        )
        self.assertEqual(census.key_collisions(self.census)["drop DropProgressSymbol"], {})

    def test_duplicates_need_two_maps_and_one_spot(self):
        self.assertEqual(census.duplicates(self.census), [])
        self.assertEqual(
            census.duplicates(self.census, reach=600.0),
            [
                (
                    "Queen Iron",
                    "St02_Underpass_GameBP.BP_FieldTriggerItem1",
                    "St02_St05_Exit_GameBP.BP_FieldTriggerItem1",
                )
            ],
        )

    def test_match_with_the_manual(self):
        community = [census.manual_location(r) for r in MANUAL]
        match = census.match_area(self.census, "Ruined City Underground", community)
        self.assertEqual(match.matched, 5)
        self.assertEqual(match.kind_differs, [])
        self.assertEqual(
            match.name_differs,
            [
                "RCU, Vestige (Hunted Vestige Part A) ~ "
                "St02_Underpass_GameBP.BP_FieldTriggerItemKetsuei_3: huntervestigeparta"
            ],
        )
        self.assertEqual(match.only_community, ["RCU, Quest Item (Yellowed Book) [ground]"])
        self.assertEqual(match.only_files, [])
        self.assertEqual(match.bosses, (1, 2))

    def test_a_kind_that_differs_is_matched_and_listed(self):
        community = [
            census.Community("guide", "Ruined City Underground", "chest", "Queen Iron", "QI"),
        ]
        match = census.match_area(self.census, "Ruined City Underground", community)
        self.assertEqual(match.matched, 1)
        self.assertEqual(
            match.kind_differs,
            ["QI (chest) ~ St02_Underpass_GameBP.BP_FieldTriggerItem1 (ground)"],
        )


class ManualTest(unittest.TestCase):
    def kind_and_item(self, name: str, category: str = "Ruined City Underground"):
        location = census.manual_location({"name": name, "category": [category]})
        return location.kind, location.item

    def test_kinds(self):
        self.assertEqual(
            self.kind_and_item("RCU, Item In 1st Chest (Heavy Axe)"), ("chest", "Heavy Axe")
        )
        self.assertEqual(
            self.kind_and_item("DUT, Caverns Cliffs Chest (Night Spear +3)")[0], "chest"
        )
        self.assertEqual(self.kind_and_item("RCU, Item By 1st Chest (Queen Iron)")[0], "ground")
        self.assertEqual(self.kind_and_item("Beat Oliver Collins"), ("boss", "Oliver Collins"))
        self.assertEqual(
            self.kind_and_item("HP, Enemy Drop After Door (Moss-Covered Key)")[0], "drop"
        )
        self.assertEqual(
            self.kind_and_item("Depths: COR South Path Cliffs Of Rust Key 2 Enemy Drop"),
            ("drop", "Cliffs Of Rust Key 2"),
        )
        self.assertEqual(self.kind_and_item("COSB, Leda Gives Isis Vestige Part D")[0], "other")
        self.assertEqual(
            self.kind_and_item("RCU, Berserker Vestige Core"), ("ground", "Berserker Vestige Core")
        )
        self.assertEqual(self.kind_and_item("RCU, Activate Bloodspring")[0], "other")
        self.assertEqual(self.kind_and_item("Starting Weapon", "Starting Locations")[0], "other")

    def test_a_typo_in_the_parentheses(self):
        self.assertEqual(
            self.kind_and_item("COSB, Item In Second Invasion Room (Pure Blood_"),
            ("ground", "Pure Blood"),
        )
        self.assertEqual(
            self.kind_and_item("HP, Item After Mistle (Awake MJ109)_"), ("ground", "Awake MJ109")
        )

    def test_names(self):
        self.assertEqual(census.names_of("Chemical Light 2"), ["chemicallight2", "chemicallight"])
        self.assertEqual(census.names_of("Stamp Icon 01"), ["stampicon01", "stampicon"])
        self.assertEqual(census.normalize("Depth Den Of The Dead Map"), "mapdenofthedead")
        self.assertEqual(census.normalize("Map: Den of the Dead"), "mapdenofthedead")
        self.assertEqual(census.normalize("RV Master 101"), census.normalize("Rv Mastery (101)"))
        self.assertEqual(census.normalize("Zweihander +1"), "zweihander")

    def test_similar(self):
        self.assertTrue(census.similar("heavyaxefortification", "heavyaxe"))
        self.assertTrue(census.similar("harmonavestigeparte", "harmoniavestigeparte"))
        self.assertFalse(census.similar("queeniron", "queensteel"))
        self.assertFalse(census.similar("map", "ma"))


class MainTest(unittest.TestCase):
    def test_writes_the_report_and_tables(self):
        with tempfile.TemporaryDirectory() as folder:
            write_census(Path(folder))
            with contextlib.redirect_stdout(io.StringIO()) as printed:
                self.assertEqual(census.main(["--census", folder]), 0)
            report = (Path(folder) / "report.md").read_text(encoding="utf-8")
            self.assertEqual(printed.getvalue(), report)
            self.assertIn("| Ruined City Underground | 2 | 1 | 1 | 1 | 1 | 1 | 1 | 8 |", report)
            self.assertIn("| STR_TradeItemInfo | 1 | 1 |", report)
            for name in ("placements", "articles", "collisions", "mismatches"):
                self.assertTrue((Path(folder) / f"{name}.tsv").is_file(), name)
            placements = (Path(folder) / "placements.tsv").read_text(encoding="utf-8")
            self.assertEqual(len(placements.splitlines()), 1 + 8)

    def test_a_missing_extract_is_a_message(self):
        with tempfile.TemporaryDirectory() as folder:
            message = census.main(["--census", folder])
        self.assertIsInstance(message, str)
        self.assertIn("task census-extract", message)

    def test_a_malformed_input_is_a_message_naming_its_line(self):
        cases = {
            "community/fextralife.tsv": (
                "Ruined City Underground\tQueen Iron\ttwo\tground\n",
                ":1:",
            ),
            "actors.jsonl": ('{"map": "x"}\n', "actors.jsonl:1:"),
            "articles.jsonl": ("{not json\n", "articles.jsonl:1:"),
            "community/locations.json": ('[{"category": []}]', "location 1"),
            "tables.jsonl": ('{"asset": "DT_X", "rows": {}}\n', "tables.jsonl:1:"),
        }
        for name, (text, where) in cases.items():
            with self.subTest(name), tempfile.TemporaryDirectory() as folder:
                write_census(Path(folder))
                (Path(folder) / name).write_text(text, encoding="utf-8")
                with contextlib.redirect_stdout(io.StringIO()):
                    message = census.main(["--census", folder])
                self.assertIsInstance(message, str)
                self.assertIn(where, message)

    def test_an_input_that_is_missing_or_not_utf8_is_a_message(self):
        for name in ("articles.jsonl", "tables.jsonl", "community/fextralife.tsv"):
            with self.subTest(name), tempfile.TemporaryDirectory() as folder:
                write_census(Path(folder))
                (Path(folder) / name).unlink()
                message = census.main(["--census", folder])
                self.assertIsInstance(message, str)
                self.assertIn(str(Path(name)), message)
        for name in ("actors.jsonl", "community/locations.json", "community/fextralife.tsv"):
            with self.subTest(name), tempfile.TemporaryDirectory() as folder:
                write_census(Path(folder))
                (Path(folder) / name).write_bytes(b"\xff\xfe\n")
                message = census.main(["--census", folder])
                self.assertIsInstance(message, str)
                self.assertIn("not UTF-8", message)


if __name__ == "__main__":
    unittest.main()
