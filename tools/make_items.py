"""Makes the catalogs of the Roleplay gamemode from the game's own tables: its items and its crafting recipes.

The catalogs are the game's content: they are for a server on the same owner's machine, in the server's data folder, and
must not be committed or published. Export the game's tables first (python -I export_data.py gamedata, with the game
running), then:

    python -I make_items.py GAMEDATA_FOLDER SERVER_FOLDER

writes SERVER_FOLDER/data/rp_inventory/items.json and SERVER_FOLDER/data/rp_crafting/recipes.json; restart the server
(or those resources) to take them.
"""
import json
import math
import os
import re
import sys

# The values of the game's enums, as it shows them (read in the running game, 2.7.0.5). The export names them by their
# internal names ("NewEnumerator3"), whose numbers are not their values.
CATEGORIES = {"NewEnumerator8": "none", "NewEnumerator1": "tools", "NewEnumerator9": "clothes",
              "NewEnumerator0": "food", "NewEnumerator2": "crafting", "NewEnumerator7": "misc"}
SLOTS = {"NewEnumerator0": None, "NewEnumerator2": "feet", "NewEnumerator5": "legs", "NewEnumerator4": "chest",
         "NewEnumerator1": "gloves", "NewEnumerator6": "hood", "NewEnumerator3": "head", "NewEnumerator7": "ammo",
         "NewEnumerator8": "torch", "NewEnumerator9": "backpack", "NewEnumerator10": "pouch",
         "NewEnumerator11": "saddle", "NewEnumerator12": "horseshoes", "NewEnumerator13": "saddlebag",
         "NewEnumerator14": "shield", "NewEnumerator15": "dye"}
TOOLS = {"NewEnumerator0": None, "NewEnumerator1": "axe", "NewEnumerator2": "pickaxe", "NewEnumerator5": "knife",
         "NewEnumerator3": "hammer", "NewEnumerator9": "hoe", "NewEnumerator10": "scythe",
         "NewEnumerator11": "scissors", "NewEnumerator13": "basket", "NewEnumerator14": "blunt",
         "NewEnumerator15": "waterskin", "NewEnumerator16": "bag", "NewEnumerator17": "shovel",
         "NewEnumerator18": "spear", "NewEnumerator19": "bucket", "NewEnumerator26": "torch", "NewEnumerator27": "rock",
         "NewEnumerator4": "bow", "NewEnumerator28": "crossbow", "NewEnumerator31": "fishingspear",
         "NewEnumerator32": "fishingrod"}


def item_id(row):
    """The platform's name of a row of the game's table: 1 to 48 of a-z 0-9 _ . -"""
    return re.sub(r"_+", "_", re.sub(r"[^a-z0-9_.-]", "_", row.lower())).strip("_")[:48]


def number(value, most):
    value = value or 0
    return max(-most, min(most, float(value))) if math.isfinite(float(value)) else 0


def catalog(rows):
    ids = {}
    for row in rows:
        name = item_id(row)
        if not name or name in ids.values():
            raise SystemExit(f"two rows of the item table would be the same item: {row!r}")
        ids[row] = name

    def known(reference):
        """a reference to another row: its item, or None"""
        row = (reference or {}).get("RowName")
        return ids.get(row) if row and row != "None" else None

    def stacks(entries):
        out = []
        for entry in entries or []:
            name, count = known(entry.get("Item")), int(entry.get("Count") or 0)
            if name and count > 0:
                out.append([name, count])
        return out[:4]

    out = []
    for row, data in rows.items():
        settings, stats = data.get("Settings") or {}, data.get("Stats") or {}
        item = {"id": ids[row], "row": row, "name": (settings.get("Name") or row)[:80],
                "weight": int(round(max(0.0, number(stats.get("Weight"), 1000)) * 1000)),
                "category": CATEGORIES.get(settings.get("Category"), "misc")}
        about = " ".join((settings.get("Description") or "").split())
        if about and about != "[Description]":
            item["about"] = about[:400]
        slot = SLOTS.get((data.get("OutfitSettings") or {}).get("EquipmentSlot"))
        if slot:
            item["slot"] = slot
        tool = TOOLS.get((data.get("ToolSettings") or {}).get("ToolType_Activity"))
        if tool:
            item["tool"] = tool
        portions = int(settings.get("Capacity") or 0) if settings.get("UseCapacity") else 0
        strength = int(round(number(stats.get("HP"), 1_000_000))) if settings.get("UseCondition") else 0
        if portions > 0:
            item["portions"] = portions
            exhausted = known(settings.get("ExhaustedItem"))
            if exhausted:
                item["exhausted"] = exhausted
        elif strength > 0:
            item["wear"] = strength
            broken = stacks(settings.get("BrokenItems"))
            if broken:
                item["broken"] = broken
        if settings.get("UseFreshness") and number(settings.get("FreshnessPerSeason"), 1000) > 0:
            item["fresh"] = round(number(settings.get("FreshnessPerSeason"), 1000), 4)
            expired = stacks(settings.get("ExpiredItems"))
            if expired:
                item["expired"] = expired
        for key, field in (("food", "Food"), ("water", "Water"), ("health", "Health"), ("poison", "Poison")):
            value = round(number(stats.get(field), 100), 4)
            if value:
                item[key] = value
        price = round(number(stats.get("Price"), 1_000_000_000), 2)
        if price > 0:
            item["price"] = price
        mesh = settings.get("WorldMesh")
        if mesh and mesh != "None":
            item["model"] = True
        if settings.get("Quest"):
            item["quest"] = True
        if settings.get("DLC") not in (None, "DLC_NONE"):
            item["dlc"] = settings["DLC"]
        out.append(item)
    return out


def shown_name(text):
    """a name of the game to show, or None: some categories have none, or something that is not a text"""
    if isinstance(text, str) and text.strip() and all(c.isprintable() and ord(c) < 0x2C00 for c in text):
        return text.strip()[:60]
    return None


def recipes(recipe_rows, category_rows, items):
    """The crafting recipes and their categories, as the game's: what a recipe takes and gives, how long it takes (in
    seconds), and the kind of tool the work wears and by how much. Only recipes of a category can be made."""
    ids = {item["row"]: item["id"] for item in items}

    def stacks(entries):
        out = []
        for entry in entries or []:
            row = (entry.get("Item") or {}).get("RowName")
            count = int(entry.get("Count") or 0)
            if row not in ids or count < 1:
                return None
            out.append([ids[row], count])
        return out

    wanted = {handle.get("RowName") for category in category_rows.values() for handle in category.get("Recipes") or []}
    made = {}
    for row, data in recipe_rows.items():
        if row not in wanted:
            continue
        craft = data.get("CraftingRecipe") or {}
        gives, needs = stacks(data.get("Items")), stacks(craft.get("CraftingResources"))
        if not gives or needs is None:
            continue
        recipe = {"id": item_id(row), "gives": gives, "needs": needs,
                  "time": int(math.ceil(max(0.0, number(craft.get("TimeToCraft"), 3600))))}
        tool = TOOLS.get(craft.get("ToolNeededForCrafting"))
        if tool:
            recipe["tool"] = tool
            recipe["toolCost"] = int(math.ceil(max(0.0, number(craft.get("ToolCost"), 100000))))
        if craft.get("IsLockedByTechnology"):
            recipe["locked"] = True
        made[row] = recipe
    categories = []
    for row, category in category_rows.items():
        listed = [made[h["RowName"]]["id"] for h in category.get("Recipes") or [] if h.get("RowName") in made]
        if listed:
            entry = {"id": row, "recipes": listed}
            name = shown_name(category.get("CategoryName"))
            if name:
                entry["name"] = name
            categories.append(entry)
    return list(made.values()), categories


def read_rows(folder, table):
    with open(os.path.join(folder, table + ".json"), encoding="utf-8") as file:
        return json.load(file)["rows"]


def write(server, resource, name, value):
    folder = os.path.join(server, "data", resource)
    os.makedirs(folder, exist_ok=True)
    target = os.path.join(folder, name)
    text = json.dumps(value, ensure_ascii=False, separators=(",", ":"))
    with open(target + ".new", "w", encoding="utf-8") as file:
        file.write(text)
    os.replace(target + ".new", target)
    return f"{target} ({len(text.encode()) // 1024} KB)"


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    source, server = sys.argv[1], sys.argv[2]
    rows = read_rows(source, "DT_ListOfItems")
    if not any((row.get("Settings") or {}).get("Name") for row in rows.values()):
        sys.exit("the export has no names: export the tables again with this version of export_data.py")
    items = catalog(rows)
    target = write(server, "rp_inventory", "items.json", {"format": 1, "items": items})
    counted = {name: sum(1 for item in items if name in item) for name in ("wear", "portions", "fresh", "food", "water")}
    print(f"{len(items)} items ({counted['wear']} wear out, {counted['portions']} have portions, {counted['fresh']} go "
          f"off) -> {target}")
    made, categories = recipes(read_rows(source, "DT_CraftingRecipes"), read_rows(source, "DT_CraftingCategories"), items)
    target = write(server, "rp_crafting", "recipes.json", {"format": 1, "recipes": made, "categories": categories})
    print(f"{len(made)} recipes in {len(categories)} categories ({sum(1 for r in made if 'tool' in r)} take a tool) "
          f"-> {target}")


if __name__ == "__main__":
    main()
