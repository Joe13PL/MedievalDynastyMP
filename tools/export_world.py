"""Exports what can be gathered in the world of the RUNNING game: every tree, plant, stone and deposit of its resource
layers with its place, and what each layer gives, reading the game's memory only. Run it while the game is in a world of
the map named:

    python -I export_world.py OUTPUT_FOLDER valley|oxbow|backwood

writes OUTPUT_FOLDER/world_<map>.json. It is the game's own content: for a server on the same owner's machine (tools/
make_items.py puts it into the server's data folder), never to be committed or published.
"""
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from export_data import Exporter  # noqa: E402
from ue_probe import Game, Unreal  # noqa: E402

MAPS = ("valley", "oxbow", "backwood")
SEASONS = {"spring": "SpringItems", "summer": "SummerItems", "autumn": "AutumnItems", "winter": "WinterItems"}
# E_Tools by the internal names of its values, which are not their numbers (as the game shows them, 2.7.0.5)
TOOLS = {"NewEnumerator0": None, "NewEnumerator1": "axe", "NewEnumerator2": "pickaxe", "NewEnumerator5": "knife",
         "NewEnumerator17": "shovel", "NewEnumerator9": "hoe", "NewEnumerator10": "scythe"}
# the experience a layer gives, as its own fields say it (the values of the enums by their internal names): of the layer
# itself, and of the two stages of what a felled tree falls into
EXPERIENCE = ("Skill", "ValueSkill", "Technology_OnItemsDrop", "ValueTechnology_OnItemsDrop", "Technology_OnDestroy",
              "ValueTechnology_OnDestroy")
STAGE_EXPERIENCE = ("Skill", "ValueSkillStage1", "ValueSkillStage2", "Technology", "ValueTechnologyStage1",
                    "ValueTechnologyStage2")
HIDDEN_BELOW = -100000  # what the game has taken out of the world stands far under it


class Reader:
    def __init__(self):
        self.u = Unreal(Game())
        self.e = Exporter(self.u)
        self.g = self.u.g
        self.by_class = {}

    def fields(self, cls):
        if cls not in self.by_class:
            out, walk = {}, cls
            while walk:
                for name, kind, offset, size, field in self.e.fields(walk):
                    out.setdefault(name, (kind, offset, size, field))
                walk = self.g.ptr(walk + 0x40)
            self.by_class[cls] = out
        return self.by_class[cls]

    def where(self, obj, wanted):
        return self.fields(self.u.class_of(obj)).get(wanted)

    def get(self, obj, wanted):
        found = self.where(obj, wanted)
        if not found:
            return None
        kind, offset, size, field = found
        return self.e.value(kind, obj + offset, size, field, 0)

    def places(self, component):
        """the translations of PerInstanceSMData (a matrix of 64 bytes each); the layers stand at the world's origin"""
        found = self.where(component, "PerInstanceSMData")
        data = self.g.unpack(component + found[1], "<Qii") if found else None
        if not data or not 0 < data[1] <= 2_000_000:
            return []
        raw = self.g.read(data[0], data[1] * 64)
        if not raw:
            raise SystemExit("the instances of a layer cannot be read: is the game in a world?")
        return [struct.unpack_from("<3f", raw, i * 64 + 48) for i in range(data[1])]


def stacks(entries):
    """[[item row, least, most]] of FST_ItemSource entries; a negative least is a chance of none"""
    out = []
    for entry in entries or []:
        row = (entry.get("Item") or {}).get("RowName")
        least, most = int(entry.get("MinResourceCount") or 0), int(entry.get("MaxResourceCount") or 0)
        if row and row != "None" and most > 0:
            out.append([row, least, max(least, most)])
    return out


def experience(reader, obj, wanted):
    out = {}
    for name in wanted:
        value = reader.get(obj, name)
        if value is not None:
            out[name] = round(value, 4) if isinstance(value, float) else value
    return out


def export(reader):
    u, g = reader.u, reader.g
    chains, components, defaults = {}, [], {}
    for obj in u.objects():
        cls = u.class_of(obj)
        if cls not in chains:
            chains[cls] = u.class_chain(obj) if cls else []
        name = u.object_name(obj)
        if name.startswith("Default__"):
            if name.startswith("Default__BP_SpawnedFoliage") or name.startswith("Default__BP_ResourceItem"):
                defaults[name[len("Default__"):]] = obj
        elif "BP_MasterFoliage_C" in chains[cls]:
            components.append((obj, chains[cls]))
    if not components:
        raise SystemExit("no resource layers: the game must be in a world")

    layers, objects = {}, {}
    for component, chain in components:
        name = chain[0]
        if name not in layers:
            tool = reader.get(component, "ToolType")
            seasons = reader.get(component, "Items") or {}
            given = {season: stacks(seasons.get(field)) for season, field in SEASONS.items()}
            label = reader.get(component, "InteractNameText")
            entry = {"layer": name, "label": label if label and not label.startswith("[") else None,
                     "tool": TOOLS.get(tool, tool), "regrow": int(reader.get(component, "NumberOfSeasonsToReset") or 0),
                     "forever": bool(reader.get(component, "RemoveForever")),
                     "experience": experience(reader, component, EXPERIENCE)}
            if any(given.values()):
                entry["items"] = given
            if "BP_TimerResourceFoliage_C" in chain and entry.get("items"):
                entry["use"] = "pick"
            elif "BP_InfinityResourceFoliage_C" in chain and entry.get("items"):
                entry["use"] = "mine"
            elif reader.get(component, "AdditionalStage"):
                # a tree: what comes of it is what the thing it falls into holds
                found = reader.where(component, "StageClass")
                stage = g.ptr(component + found[1]) if found else 0
                default = defaults.get(u.object_name(stage)) if stage else None
                if default:
                    entry["use"] = "fell"
                    entry["branches"] = stacks(reader.get(default, "Stage1_Items"))
                    entry["stageExperience"] = experience(reader, default, STAGE_EXPERIENCE)
                    logs = {}
                    for piece in (reader.get(default, "Stage2_Items") or {}):
                        held = defaults.get(piece)
                        item = (reader.get(held, "Item") or {}) if held else {}
                        row = (item.get("Item") or {}).get("RowName")
                        if row and row != "None":
                            logs[row] = logs.get(row, 0) + int(item.get("Count") or 1)
                    entry["logs"] = sorted(logs.items())
            layers[name] = entry
        if "use" in layers[name]:
            for x, y, z in reader.places(component):
                if z > HIDDEN_BELOW:
                    objects.setdefault(name, []).append((round(x), round(y), round(z)))
    kept = [layers[name] for name in sorted(objects)]
    return kept, {name: sorted(set(places)) for name, places in objects.items()}


def main():
    if len(sys.argv) != 3 or sys.argv[2] not in MAPS:
        sys.exit(__doc__)
    folder, name = sys.argv[1], sys.argv[2]
    layers, objects = export(Reader())
    os.makedirs(folder, exist_ok=True)
    target = os.path.join(folder, f"world_{name}.json")
    with open(target + ".new", "w", encoding="utf-8") as out:
        json.dump({"format": 1, "map": name, "layers": layers, "objects": objects}, out, ensure_ascii=False,
                  separators=(",", ":"))
    os.replace(target + ".new", target)
    uses = {}
    for layer in layers:
        uses[layer["use"]] = uses.get(layer["use"], 0) + len(objects[layer["layer"]])
    print(f"{len(layers)} layers, {sum(uses.values())} objects {uses} -> {target}")


if __name__ == "__main__":
    main()
