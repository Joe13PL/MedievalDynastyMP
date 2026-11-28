"""Makes the item catalog of the Roleplay gamemode from the game's own item table.

The catalog is the game's content: it is for a server on the same owner's machine, in the server's data folder, and must
not be committed or published. Export the game's tables first (python -I export_data.py gamedata, with the game
running), then:

    python -I make_items.py GAMEDATA_FOLDER SERVER_FOLDER

writes SERVER_FOLDER/data/rp_inventory/items.json; restart the server (or the rp_inventory resource) to take it.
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


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    source = os.path.join(sys.argv[1], "DT_ListOfItems.json")
    with open(source, encoding="utf-8") as file:
        rows = json.load(file)["rows"]
    if not any((row.get("Settings") or {}).get("Name") for row in rows.values()):
        sys.exit("the export has no names: export the tables again with this version of export_data.py")
    items = catalog(rows)
    folder = os.path.join(sys.argv[2], "data", "rp_inventory")
    os.makedirs(folder, exist_ok=True)
    target = os.path.join(folder, "items.json")
    text = json.dumps({"format": 1, "items": items}, ensure_ascii=False, separators=(",", ":"))
    with open(target + ".new", "w", encoding="utf-8") as file:
        file.write(text)
    os.replace(target + ".new", target)
    counted = {name: sum(1 for item in items if name in item) for name in ("wear", "portions", "fresh", "food", "water")}
    print(f"{len(items)} items ({counted['wear']} wear out, {counted['portions']} have portions, {counted['fresh']} go "
          f"off) -> {target} ({len(text.encode()) // 1024} KB)")


if __name__ == "__main__":
    main()
