"""Makes the catalogs of the Roleplay gamemode from the game's own tables: its items, its crafting recipes, its seasons
and what can be gathered in its worlds.

The catalogs are the game's content: they are for a server on the same owner's machine, in the server's data folder, and
must not be committed or published. Export the game's tables first (python -I export_data.py gamedata, with the game
running), then:

    python -I make_items.py GAMEDATA_FOLDER SERVER_FOLDER

writes SERVER_FOLDER/data/rp_inventory/items.json, SERVER_FOLDER/data/rp_crafting/recipes.json,
SERVER_FOLDER/data/rp_skills/skills.json, SERVER_FOLDER/data/rp_building/buildings.json,
SERVER_FOLDER/data/rp_furniture/furniture.json,
SERVER_FOLDER/data/rp_farming/crops.json and
SERVER_FOLDER/data/rp_world/seasons.json, SERVER_FOLDER/data/terrain/<map>.bin for every ground grid in GAMEDATA_FOLDER
(grid_<map>.bin, made by make_terrain_grid.py from a scan of the research client), and for every
world exported into GAMEDATA_FOLDER (python -I export_world.py gamedata valley, with the game in that world)
SERVER_FOLDER/data/rp_gathering/<map>/; restart the server (or those resources) to take them.
"""
import glob
import json
import math
import os
import re
import shutil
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
# the experience work gives: E_Skills and E_TechnologyTypes
SKILL_TYPES = {"NewEnumerator4": "extraction", "NewEnumerator2": "hunting", "NewEnumerator0": "farming",
               "NewEnumerator3": "diplomacy", "NewEnumerator8": "survival", "NewEnumerator6": "crafting"}
TECH_TYPES = {"NewEnumerator0": "building", "NewEnumerator1": "survival", "NewEnumerator2": "farming",
              "NewEnumerator6": "crafting"}
TOOLS = {"NewEnumerator0": None, "NewEnumerator1": "axe", "NewEnumerator2": "pickaxe", "NewEnumerator5": "knife",
         "NewEnumerator3": "hammer", "NewEnumerator9": "hoe", "NewEnumerator10": "scythe",
         "NewEnumerator11": "scissors", "NewEnumerator13": "basket", "NewEnumerator14": "blunt",
         "NewEnumerator15": "waterskin", "NewEnumerator16": "bag", "NewEnumerator17": "shovel",
         "NewEnumerator18": "spear", "NewEnumerator19": "bucket", "NewEnumerator26": "torch", "NewEnumerator27": "rock",
         "NewEnumerator4": "bow", "NewEnumerator28": "crossbow", "NewEnumerator31": "fishingspear",
         "NewEnumerator32": "fishingrod"}


WORN = ("head", "hood", "chest", "gloves", "legs", "feet")  # the places on the body clothes are worn at
# the game's kinds of blows (DT_WeaponDamage's DamageTypeClass, DT_Armors' DamageResistances)
DAMAGE_KINDS = {"DamageTypeWeaponSlashing": "slashing", "DamageTypeWeaponPiercing": "piercing",
                "DamageTypeWeaponBludgeoning": "blunt"}


def weapon_of(data, damage):
    """what a weapon of the game's hand does (DT_WeaponDamage, its row named as the item's): damage (the game's, 0..1),
    the arc in degrees, the reach in cm, the share the next one hit takes, the kind of blow, and what a block with it
    takes off (0..1); None for what is no weapon held in the hand (a torch does no harm; a bow's is its arrow's)"""
    holdable = (data.get("ToolSettings") or {}).get("HoldableClass") or ""
    # a bow shoots (rp_combat: its damage is an arrow's at a full draw); crossbows and the rest of the ranged are not
    bow = "/Range/" in holdable and (data.get("ToolSettings") or {}).get("ToolType_Activity") == "NewEnumerator4"
    if not damage or ("/Melee/" not in holdable and not bow):
        return None
    hurt = round(number(damage.get("Damage"), 10), 3)
    kind = DAMAGE_KINDS.get(damage.get("DamageTypeClass"))
    if hurt <= 0 or not kind:
        return None
    stats = data.get("Stats") or {}
    return {"damage": hurt, "angle": round(min(max(number(damage.get("Angle"), 360), 1), 360), 1),
            "reach": round(min(max(number(damage.get("Range"), 500), 10), 500), 1),
            "next": round(min(max(number(damage.get("DamageReductionPerHitMultiplier"), 1), 0), 1), 3),
            "kind": kind, "block": round(min(max(number(stats.get("BlockDamageReduction"), 1), 0), 1), 3)}


def armour_of(resistances):
    """how a piece worn keeps off each kind of blow (DT_Armors: 0..1), or None"""
    out = {}
    for field, kind in DAMAGE_KINDS.items():
        value = round(min(max(number((resistances or {}).get(field), 1), 0), 1), 3)
        if value:
            out[kind] = value
    return out or None


def item_id(row):
    """The platform's name of a row of the game's table: 1 to 48 of a-z 0-9 _ . -"""
    return re.sub(r"_+", "_", re.sub(r"[^a-z0-9_.-]", "_", row.lower())).strip("_")[:48]


def number(value, most):
    value = value or 0
    return max(-most, min(most, float(value))) if math.isfinite(float(value)) else 0


def catalog(rows, weapons=None, armours=None):
    """weapons, armours: the rows of DT_WeaponDamage and DT_Armors, which name the items they are about"""
    weapons, armours = weapons or {}, armours or {}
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
        if slot in WORN:
            outfit = data.get("OutfitSettings") or {}
            for key, field in (("cold", "ColdProtection"), ("heat", "HeatProtection")):
                value = round(number(outfit.get(field), 10), 3)
                if value:
                    item[key] = value
        tool = TOOLS.get((data.get("ToolSettings") or {}).get("ToolType_Activity"))
        if tool:
            item["tool"] = tool
        weapon = weapon_of(data, weapons.get(row))
        if weapon:
            item["weapon"] = weapon
        armour = armour_of((armours.get(row) or {}).get("DamageResistances")) if slot in WORN else None
        if armour:
            item["armour"] = armour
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


def reward(skills, technologies):
    """What a work teaches: {"skill": [skill, experience], "tech": [[kind, points], ...]} from lists of the game's
    (type, value) pairs; the values of the same kind are added up"""
    out, summed = {}, {}
    for kinds, pairs, into in ((SKILL_TYPES, skills, "skill"), (TECH_TYPES, technologies, "tech")):
        found = {}
        for kind, value in pairs:
            value = number(value, 100000)
            if kind in kinds and value > 0:
                found[kinds[kind]] = found.get(kinds[kind], 0.0) + value
        summed[into] = [[name, round(value, 2)] for name, value in found.items()]
    if summed["skill"]:
        out["skill"] = summed["skill"][0]
    if summed["tech"]:
        out["tech"] = summed["tech"]
    return out


def layer_reward(layer):
    """What gathering from an exported layer teaches. One work here is all the game's blows at once: a plant is picked
    (and with that destroyed), a deposit gives and stays, and a tree is felled, stripped and cut into its logs."""
    of, stage = layer.get("experience") or {}, layer.get("stageExperience") or {}
    skills = [(of.get("Skill"), of.get("ValueSkill"))]
    technologies = [(of.get("Technology_OnItemsDrop"), of.get("ValueTechnology_OnItemsDrop"))]
    if layer["use"] != "mine":
        technologies.append((of.get("Technology_OnDestroy"), of.get("ValueTechnology_OnDestroy")))
    if layer["use"] == "fell":
        for part in ("1", "2"):
            skills.append((stage.get("Skill"), stage.get("ValueSkillStage" + part)))
            technologies.append((stage.get("Technology"), stage.get("ValueTechnologyStage" + part)))
    return reward(skills, technologies)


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
        recipe.update(reward([(craft.get("SkillRewardType"), craft.get("SkillRewardValue"))],
                             [(craft.get("TechnologyRewardType"), craft.get("TechnologyRewardValue"))]))
        if craft.get("IsLockedByTechnology"):
            recipe["locked"] = {"tech": TECH_TYPES.get(craft.get("TechnologyNeededType")),
                                "points": max(0, int(craft.get("TechnologyNeededLevel") or 0)),
                                "price": max(0, int(craft.get("TechnologySchemeCost") or 0))}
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


CELL = 20000  # the side of a square of the world's catalog (cm): the server reads one when somebody gathers in it


def gathering(world, items):
    """The layers of an exported world with the platform's items, and its objects split into squares of CELL: for each,
    {layer's number: [x, y, z, x, y, z, ...]}."""
    ids = {item["row"]: item["id"] for item in items}

    def given(entries):
        return [[ids[row], least, most] for row, least, most in entries or [] if row in ids]

    layers, cells = [], {}
    for layer in world["layers"]:
        entry = {"layer": layer["layer"], "use": layer["use"], "label": shown_name(layer.get("label")),
                 "regrow": max(0, int(layer.get("regrow") or 0)), "forever": bool(layer.get("forever"))}
        if layer.get("tool"):
            entry["tool"] = layer["tool"]
        if layer.get("items"):
            entry["items"] = {season: given(found) for season, found in layer["items"].items()}
        if layer["use"] == "fell":
            entry["branches"] = given(layer.get("branches"))
            entry["logs"] = [[ids[row], count] for row, count in layer.get("logs") or [] if row in ids and count > 0]
        entry.update(layer_reward(layer))
        number = len(layers)
        layers.append(entry)
        for x, y, z in world["objects"].get(layer["layer"], []):
            cell = cells.setdefault((math.floor(x / CELL), math.floor(y / CELL)), {})
            cell.setdefault(str(number), []).extend((x, y, z))
    return layers, cells


def write_gathering(source, server, items):
    for name in ("valley", "oxbow", "backwood"):
        path = os.path.join(source, f"world_{name}.json")
        if not os.path.isfile(path):
            continue
        with open(path, encoding="utf-8") as file:
            world = json.load(file)
        if world.get("format") != 1 or world.get("map") != name:
            sys.exit(f"{path} is not an exported world of {name}")
        if not any(layer.get("experience") for layer in world["layers"]):
            print(f"{name}: the world was exported by an older export_world.py: gathering there will teach nothing")
        layers, cells = gathering(world, items)
        folder = os.path.join(server, "data", "rp_gathering", name)
        for old in glob.glob(os.path.join(folder, "cell_*.json")):
            os.remove(old)
        for (cx, cy), cell in cells.items():
            write(server, os.path.join("rp_gathering", name), f"cell_{cx}_{cy}.json", {"format": 1, "objects": cell})
        write(server, os.path.join("rp_gathering", name), "layers.json", {"format": 1, "cell": CELL, "layers": layers})
        total = sum(len(v) // 3 for cell in cells.values() for v in cell.values())
        print(f"{name}: {len(layers)} layers, {total} objects in {len(cells)} squares -> {folder}")


def seasons(rows, found_curves):
    """The game's four seasons with their day presets (the weather a day can have, and how likely, from which year), and
    the curve of each one's temperature over a day (time 0 to 1, in kelvin)."""
    out, wanted = [], set()
    for number in ("0", "1", "2", "3"):
        presets = []
        for preset in (rows.get(number) or {}).get("DayPresets") or []:
            temperature = str(preset.get("Temperature") or "")
            wanted.add(temperature)
            presets.append({"probability": max(0, int(preset.get("Probability") or 0)),
                            "startYear": max(0, int(preset.get("StartYear") or 0)),
                            "rain": "Rain" in str(preset.get("CloudDensity") or ""), "temperature": temperature})
        out.append({"presets": presets[:16]})
    curves = {name: [[round(float(t), 4), round(float(v), 2)] for t, v in points]
              for name, points in found_curves.items() if name in wanted}
    return out, curves


def write_seasons(source, server):
    if not os.path.isfile(os.path.join(source, "DT_ListOfSeasons.json")):
        return
    curves_file = os.path.join(source, "_curves.json")
    found = {}
    if os.path.isfile(curves_file):
        with open(curves_file, encoding="utf-8") as file:
            found = json.load(file)
    else:
        print("no _curves.json (export the tables again with this version of export_data.py): no temperatures")
    made, curves = seasons(read_rows(source, "DT_ListOfSeasons"), found)
    target = write(server, "rp_world", "seasons.json", {"format": 1, "seasons": made, "curves": curves})
    print(f"4 seasons with {sum(len(s['presets']) for s in made)} kinds of days and {len(curves)} temperature curves -> {target}")


def write_skills(source, server):
    if not os.path.isfile(os.path.join(source, "DT_Skills.json")):
        return
    made = []
    for row, data in read_rows(source, "DT_Skills").items():
        needed = [int(value) for value in data.get("ProgressNeededToLevel") or [] if value and value > 0]
        needed = needed[:max(0, int(data.get("MaxLevel") or len(needed)))]
        skill = SKILL_TYPES.get(data.get("SkillType"))
        if skill and needed:
            made.append({"id": skill, "name": shown_name(data.get("Name")) or row, "needed": needed})
    target = write(server, "rp_skills", "skills.json", {"format": 1, "skills": made})
    print(f"{len(made)} skills -> {target}")


FOOTPRINT_MARGIN = 100  # cm added around the farthest module of a building: its walls and eaves
FOOTPRINT_LEAST = 250   # ... and half its side at least: some have only roofs, set in their middle


def module_kind(name):
    for kind, word in (("door", "_Door"), ("window", "_Window"), ("gable", "_Wall_A_Roof"), ("attic", "Attic"),
                       ("roof", "Roof"), ("wall", "Wall")):
        if word in name:
            return kind
    return "other"


def buildings(rows, tables, items, productions=None):
    """The buildings a player can place, as the game's: what technology each takes, how much ground it covers, and what
    its skeleton (foundation and frame) and each of its modules take, in the walls the game puts on it first. Upgrades,
    the buildings placed only on the game's own spots and those no technology unlocks are left out."""
    ids = {item["row"]: item["id"] for item in items}

    def chosen(socket):
        """the module a socket holds at first: (its table, its row), or None"""
        modules = socket.get("Modules") or []
        if not modules:
            return None
        one = modules[max(0, min(int(socket.get("InitialModuleIndex") or 0), len(modules) - 1))]
        return one.get("DataTable"), one.get("RowName")

    def needs(module):
        """what a module takes: [[item, count]], or None when it names an item there is not"""
        if not module or module[0] not in tables:
            return []
        out = {}
        for entry in (tables[module[0]].get(module[1]) or {}).get("BaseResources") or []:
            row, count = (entry.get("Item") or {}).get("RowName"), int(entry.get("Count") or 0)
            if count > 0:
                if row not in ids:
                    return None
                out[ids[row]] = out.get(ids[row], 0) + count
        return [[item, count] for item, count in out.items()]

    made, skipped = [], 0
    for row, data in rows.items():
        technology = data.get("RequiredTechnology") or {}
        kind = TECH_TYPES.get(technology.get("TechnologyType"))
        if data.get("Level") or data.get("PlacementOnlySocket") or not kind:
            continue
        sockets = data.get("Modules") or []
        skeleton, parts, spots = {}, [], []
        base = (data.get("BaseModule") or [{}])[0]
        frame = data.get("FrameModule") or {}
        wrong = len(sockets) > 62 or not sockets
        for socket in (base, frame):
            found = needs(chosen(socket))
            wrong = wrong or found is None
            for item, count in found or []:
                skeleton[item] = skeleton.get(item, 0) + count
        for number, socket in enumerate(sockets):
            module = chosen(socket)
            found = needs(module)
            wrong = wrong or found is None
            if module:
                parts.append({"socket": number, "kind": module_kind(module[1]), "needs": found or []})
        for socket in [base, frame, *sockets]:
            place = (socket.get("Transform") or {}).get("Translation") or {}
            spots.append((abs(number_of(place.get("X"))), abs(number_of(place.get("Y")))))
        if wrong or not parts:
            skipped += 1
            continue
        # the modules lie turned by a quarter against the building: what is x of theirs is y of the building's
        half = [max(FOOTPRINT_LEAST, int(max(y for _, y in spots)) + FOOTPRINT_MARGIN),
                max(FOOTPRINT_LEAST, int(max(x for x, _ in spots)) + FOOTPRINT_MARGIN)]
        entry = {"row": row, "tech": [kind, max(0, int(technology.get("TechnologyLevel") or 0))], "half": half,
                 "skeleton": [[item, count] for item, count in skeleton.items()], "parts": parts}
        # what the building's craftsman makes in the game, by the recipes' names in recipes.json: the gamemode lets a
        # finished building be the workshops that make those
        production = (data.get("WorkersProductionSettings") or {}).get("ProductionSettings")
        makes = []
        for one in ((productions or {}).get(production) or {}).values():
            name = (one.get("RecipeHandler") or {}).get("RowName")
            if name and name != "None":
                makes.append(item_id(name))
        if makes:
            entry["makes"] = sorted(set(makes))
        made.append(entry)
    return made, skipped


def number_of(value):
    return number(value, 100000)


def write_buildings(source, server, items):
    if not os.path.isfile(os.path.join(source, "DT_ListOfBuildings.json")):
        return
    rows = read_rows(source, "DT_ListOfBuildings")
    wanted = {m.get("DataTable") for data in rows.values()
              for socket in [*(data.get("BaseModule") or []), data.get("FrameModule") or {}, *(data.get("Modules") or [])]
              for m in socket.get("Modules") or []}
    tables = {}
    for table in wanted:
        if table and os.path.isfile(os.path.join(source, f"{table}.json")):
            tables[table] = read_rows(source, table)
    productions = {}
    for data in rows.values():
        table = (data.get("WorkersProductionSettings") or {}).get("ProductionSettings")
        if table and os.path.isfile(os.path.join(source, f"{table}.json")):
            productions[table] = read_rows(source, table)
    made, skipped = buildings(rows, tables, items, productions)
    target = write(server, "rp_building", "buildings.json", {"format": 1, "buildings": made})
    print(f"{len(made)} buildings" + (f" ({skipped} could not be read)" if skipped else "") + f" -> {target}")


# ---- furniture ----
# what the merchant sells (server/resources/rp_economy/shop.lua), by the game's rows
MERCHANT = ("RyeBread", "APPLE", "Log", "SimpleTorch", "StoneAxe", "LinenFabric", "LinenThread", "Leather")
# the game's furniture types (E_FurnitureType, by the export's names) that work as a workshop of the gamemode
# (server/resources/rp_crafting/recipes.lua, WORKSHOPS)
WORKSHOP_TYPES = {0: "campfire", 10: "salting", 11: "cauldron", 12: "drying", 13: "loom", 14: "spinning",
                  15: "threshing", 16: "forge", 17: "tailoring", 18: "quern", 21: "stove", 22: "campfire", 23: "juice",
                  24: "wine", 26: "anvil", 34: "carpenter", 36: "brewing", 37: "woodworking", 39: "pottery",
                  40: "herbalist", 41: "well", 44: "millstone"}
# the workbenches (type 3) are told apart by their rows
WORKBENCHES = {"WorkshopWorkbench": "smithy", "BarnWorkbench": "barn", "HuntingLodgeWorkbench": "hunting",
               "FishingHutWorkbench": "fishing"}
CHESTS = {"SimpleChest": 40, "HeavyChest": 60, "ReinforcedChest": 80}  # row -> places in it
# not furniture a player makes: loot of quests, the villages' and bandits' own, plants, and things of systems the
# gamemode does not have (traps, animals, resource piles, the village's signs)
LEFT_OUT = re.compile(r"Contraband|Loot|Shipment|Supplies|Bandit|_Village|^Chest$|Tree|Bush|Shrub|Evergreen|Ivy|^Door_|"
                      r"WindmillFan|^Empty|Legendary|StoneGrate|ToolShedWorkbench|NoticeBoard|Scarecrow")
LEFT_OUT_TYPES = {7, 9, 28, 29, 30, 31, 32, 33, 35, 38, 43, 6}
LEFT_OUT_CATEGORIES = {5, 7, 9, 11, 14, 15}


def enum_number(value):
    found = re.fullmatch(r"NewEnumerator(\d+)", str(value or ""))
    return int(found.group(1)) if found else -1


def obtainable(recipe_list, gathered, items):
    """the platform's items a player can get hold of: gathered, sold by the merchant, or made from such things"""
    ids = {item["row"]: item["id"] for item in items}
    got = {ids[row] for row in [*gathered, *MERCHANT] if row in ids}
    grew = True
    while grew:
        grew = False
        for recipe in recipe_list:
            if all(need[0] in got for need in recipe.get("needs") or []):
                for given in recipe.get("gives") or []:
                    if given[0] not in got:
                        got.add(given[0])
                        grew = True
    return got


def gathered_rows(source):
    out = set()
    for name in ("valley", "oxbow", "backwood"):
        path = os.path.join(source, f"world_{name}.json")
        if not os.path.isfile(path):
            continue
        with open(path, encoding="utf-8") as file:
            world = json.load(file)
        for layer in world["layers"]:
            for found in (layer.get("items") or {}).values():
                out.update(entry[0] for entry in found)
            out.update(entry[0] for entry in layer.get("branches") or [])
            out.update(entry[0] for entry in layer.get("logs") or [])
    return out


def furniture(rows, items, got, names=None):
    """The game's furniture a player can make here: what each is for, where it may stand and what it takes. A piece
    whose materials nobody can get is left out. The workshops the game gives with its buildings have no materials of
    their own: the gamemode says what they cost (server/resources/rp_furniture/costs.lua)."""
    ids = {item["row"]: item["id"] for item in items}
    names = names or {}
    out, unobtainable = [], 0
    for row, data in rows.items():
        kind_number = enum_number(data.get("FurnitureType"))
        category = enum_number(data.get("Category"))
        if LEFT_OUT.search(row) or kind_number in LEFT_OUT_TYPES or category in LEFT_OUT_CATEGORIES:
            continue
        if not re.fullmatch(r"[A-Za-z0-9_]{1,64}", row) or not data.get("BuildingClass"):
            continue
        needs, wrong = {}, False
        for entry in data.get("Resources") or []:
            item_row, count = (entry.get("Item") or {}).get("RowName"), int(entry.get("Count") or 0)
            if count > 0:
                if item_row not in ids:
                    wrong = True
                else:
                    needs[ids[item_row]] = needs.get(ids[item_row], 0) + count
        workshop = WORKBENCHES.get(row) if kind_number == 3 else WORKSHOP_TYPES.get(kind_number)
        if not needs and not workshop and not wrong:
            continue
        if wrong or any(item not in got for item in needs):
            unobtainable += 1
            continue
        entry = {"row": row, "name": (data.get("Name") or names.get(row) or row)[:80],
                 "landscape": bool(data.get("PlacementOnLandscape")), "floor": bool(data.get("PlacementOnFloor")),
                 "wall": bool(data.get("PlacementOnWall")), "needs": [[item, count] for item, count in needs.items()]}
        if row in CHESTS:
            entry["kind"], entry["slots"] = "chest", CHESTS[row]
        elif kind_number == 1:
            entry["kind"] = "bed"
        elif workshop:
            entry["kind"], entry["workshop"] = "workshop", workshop
        else:
            entry["kind"] = "decor"
        if entry["kind"] in ("bed", "chest"):
            entry["group"] = entry["kind"]
        elif kind_number in (0, 22):
            entry["group"] = "fire"
        elif workshop:
            entry["group"] = "workshop"
        elif kind_number in (19, 20, 25):
            entry["group"] = "seats"
        elif category == 10:
            entry["group"] = "light"
        else:
            entry["group"] = "decor"
        technology = TECH_TYPES.get(data.get("TechnologyType"))
        level = int(data.get("TechnologyLevel") or 0)
        if technology and level > 0:
            entry["tech"] = [technology, level]
        out.append(entry)
    return out, unobtainable


def write_furniture(source, server, items, recipe_list):
    if not os.path.isfile(os.path.join(source, "DT_ListOfFurniture.json")):
        return
    rows = read_rows(source, "DT_ListOfFurniture")
    # The game translates a furniture's name only when it first shows it, so the export may have none: names read in
    # the running game (a research build, "do furniture.names 0") may lie beside the tables
    names = {}
    extra = os.path.join(source, "furniture_names.json")
    if os.path.isfile(extra):
        with open(extra, encoding="utf-8") as file:
            names = json.load(file)
    made, unobtainable = furniture(rows, items, obtainable(recipe_list, gathered_rows(source), items), names)
    target = write(server, "rp_furniture", "furniture.json", {"format": 1, "furniture": made})
    named = sum(1 for one in made if one["name"] != one["row"])
    print(f"{len(made)} pieces of furniture ({named} with the game's names; {unobtainable} left out: their materials "
          f"cannot be got here) -> {target}")


# ---- crops ----
# The game's seeds (E ESeeds) and plant stages (EPlantStage) by the export's names, as their values are in the running
# game (2.7.0.5). A plant's stages follow one another; the season's change takes a sown square one further.
SEEDS = {"WheatSeed": 1, "OatSeed": 2, "RyeSeed": 3, "FlaxSeed": 4, "BeetrootSeed": 5, "OnionSeed": 6, "CabbageSeed": 7,
         "CarrotSeed": 8, "PoppySeed": 13}
STAGES = [f"WheatSpringStage{n}" for n in range(4)] + [f"WheatAutumnStage{n}" for n in range(5)] + \
         [f"{plant}Stage{n}" for plant, count in (("Rye", 4), ("Oat", 4), ("Flax", 3), ("Beetroot", 4), ("Onion", 3),
                                                  ("CabbageSpring", 3), ("CabbageSummer", 3), ("CarrotSpring", 4),
                                                  ("CarrotWinter", 4), ("Poppy", 4)) for n in range(count)]
# What is put into the ground for each: the item whose description in the game says it sows fields (with a sack)
SOWN = {"WheatSeed": "WheatGrain", "OatSeed": "OatGrain", "RyeSeed": "RyeGrain", "FlaxSeed": "FlaxGrain",
        "BeetrootSeed": "BeetrootSeed", "OnionSeed": "OnionSeed", "CabbageSeed": "CabbageSeed",
        "CarrotSeed": "CarrotSeed", "PoppySeed": "PoppySeed"}
SEASON_IDS = ("spring", "summer", "autumn", "winter")


def crops(rows, items):
    """The game's field plants: what sows each, in which seasons, and its stages from the sown square on, with what a
    harvest of a stage gives. Orchards (fruit trees and hops) are not among them."""
    ids = {item["row"]: item["id"] for item in items}
    out = []
    for row, data in rows.items():
        if row not in SEEDS or SOWN[row] not in ids:
            continue
        stages = {}  # the variant ("Spring", "" ...) -> [(number, entry)]
        for name, entry in (data.get("StageData") or {}).items():
            found = re.fullmatch(r"(?:VE_)?([A-Z][a-z]+?)(Spring|Summer|Autumn|Winter)?Stage(\d+)", name)
            label = name[3:] if name.startswith("VE_") else name
            if not found or label not in STAGES:
                raise SystemExit(f"a plant stage that is not known: {name!r}")
            gives = []
            for one in entry.get("Items") or []:
                item = ids.get((one.get("Item") or {}).get("RowName"))
                least, most = int(one.get("MinResourceCount") or 0), int(one.get("MaxResourceCount") or 0)
                if item and 0 <= least <= most and most > 0:
                    gives.append([item, least, most])
            stages.setdefault(found.group(2) or "", []).append(
                (int(found.group(3)), {"stage": STAGES.index(label) + 1, "gives": gives}))
        plans = []
        for index, sow in enumerate(data.get("SowSeason") or []):
            if not sow or index >= 4:
                continue
            variant = stages.get(SEASON_IDS[index].capitalize()) or stages.get("")
            if not variant:
                raise SystemExit(f"{row}: no stages for sowing in {SEASON_IDS[index]}")
            plan = [entry for _, entry in sorted(variant, key=lambda one: one[0])]
            if not any(entry["gives"] for entry in plan):
                raise SystemExit(f"{row}: nothing is ever harvested of what is sown in {SEASON_IDS[index]}")
            plans.append({"season": SEASON_IDS[index], "stages": plan})
        if plans:
            out.append({"row": row, "seed": SEEDS[row], "name": data.get("Name") or row, "item": ids[SOWN[row]],
                        "plans": plans})
    return out


def write_crops(source, server, items):
    if not os.path.isfile(os.path.join(source, "DT_ListOfSeeds.json")):
        return
    made = crops(read_rows(source, "DT_ListOfSeeds"), items)
    target = write(server, "rp_farming", "crops.json", {"format": 1, "crops": made})
    print(f"{len(made)} field plants -> {target}")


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


def write_terrain(source, server):
    """The ground of every scanned map, for the server's figures (docs/lua.md, "Map terrain"): the file is copied as it is."""
    for name in ("valley", "oxbow", "backwood"):
        path = os.path.join(source, f"grid_{name}.bin")
        if not os.path.isfile(path):
            continue
        folder = os.path.join(server, "data", "terrain")
        os.makedirs(folder, exist_ok=True)
        shutil.copyfile(path, os.path.join(folder, f"{name}.bin"))
        print(f"{name}: the ground of the map -> {os.path.join(folder, name + '.bin')}")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    source, server = sys.argv[1], sys.argv[2]
    rows = read_rows(source, "DT_ListOfItems")
    if not any((row.get("Settings") or {}).get("Name") for row in rows.values()):
        sys.exit("the export has no names: export the tables again with this version of export_data.py")
    optional = {table: read_rows(source, table) if os.path.isfile(os.path.join(source, table + ".json")) else {}
                for table in ("DT_WeaponDamage", "DT_Armors")}
    items = catalog(rows, optional["DT_WeaponDamage"], optional["DT_Armors"])
    target = write(server, "rp_inventory", "items.json", {"format": 1, "items": items})
    counted = {name: sum(1 for item in items if name in item)
               for name in ("wear", "portions", "fresh", "food", "water", "weapon", "armour")}
    print(f"{len(items)} items ({counted['wear']} wear out, {counted['portions']} have portions, {counted['fresh']} go "
          f"off, {counted['weapon']} are weapons, {counted['armour']} armour) -> {target}")
    made, categories = recipes(read_rows(source, "DT_CraftingRecipes"), read_rows(source, "DT_CraftingCategories"), items)
    target = write(server, "rp_crafting", "recipes.json", {"format": 1, "recipes": made, "categories": categories})
    print(f"{len(made)} recipes in {len(categories)} categories ({sum(1 for r in made if 'tool' in r)} take a tool) "
          f"-> {target}")
    write_gathering(source, server, items)
    write_terrain(source, server)
    write_seasons(source, server)
    write_skills(source, server)
    write_buildings(source, server, items)
    write_furniture(source, server, items, made)
    write_crops(source, server, items)


if __name__ == "__main__":
    main()
