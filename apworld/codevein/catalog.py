"""Load the generated catalog from the installed world package."""

import json
import pkgutil

CATALOG = json.loads(pkgutil.get_data(__package__, "world.json"))
if CATALOG["schema_version"] != 1:
    raise ValueError("Code Vein requires world.json schema version 1")

ITEMS = {row["id"]: row for row in CATALOG["items"]}
LOCATIONS = {row["id"]: row for row in CATALOG["locations"]}
GOAL = LOCATIONS[CATALOG["goal_location"]]
