"""Exports the game's data tables (items, recipes ...) from the RUNNING game into JSON files, reading its memory only.

The files are the game's own content: they are for a server on the same owner's machine and must not be committed or
published (the output folder is ignored by git). Only tables the game has loaded at that moment can be exported.

    python -I export_data.py OUTPUT_FOLDER
"""
import json
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ue_probe import Game, Unreal  # noqa: E402

# UE 4.27: FProperty is 0x78 bytes, the members of the property classes follow
SUB = 0x78


class Exporter:
    def __init__(self, unreal):
        self.u = unreal
        self.g = unreal.g
        self.layouts, self.enums = {}, {}
        self.unknown = {}

    def kind(self, field):
        return self.u.name(self.g.i32(self.g.ptr(field + 8)))

    def fields(self, structure):
        if structure not in self.layouts:
            out, walk = [], structure
            while walk:
                field = self.g.ptr(walk + 0x50)
                while field and len(out) < 500:
                    name = re.sub(r"_\d+_[0-9A-F]{32}$", "", self.u.name(self.g.i32(field + 0x28)))
                    out.append((name, self.kind(field), self.g.i32(field + 0x4C), self.g.i32(field + 0x3C), field))
                    field = self.g.ptr(field + 0x20)
                walk = self.g.ptr(walk + 0x40)
            self.layouts[structure] = out
        return self.layouts[structure]

    def fname(self, address):
        data = self.g.unpack(address, "<ii")
        if not data:
            return None
        text = self.u.name(data[0])
        return f"{text}_{data[1] - 1}" if data[1] else text

    def string(self, address):
        data = self.g.unpack(address, "<Qii")
        if not data or not 0 < data[1] <= min(data[2], 20000):
            return ""
        raw = self.g.read(data[0], data[1] * 2)
        return raw.decode("utf-16le", "replace").rstrip("\0") if raw else ""

    # What an FText shows, in the game's language. A text of a string table keeps it a few pointers from its ITextData
    # (followed in the running game, 2.7.0.5: the English text it was made from lies beside it); others keep a string
    # right in their data.
    def text(self, address):
        g = self.g
        holder = g.ptr(address)
        if not holder:
            return None
        entry = g.ptr(g.ptr(holder + 0x18) + 0x38)
        shown = g.ptr(entry + 0x28) if entry else 0
        for at in ((shown + 0x10) if shown else 0, entry + 0x10 if entry else 0):
            found = self.string(at) if at else ""
            if found and found.isprintable():
                return found
        for offset in (0x28, 0x20, 0x30, 0x18):
            found = self.string(holder + offset)
            if found and found.isprintable():
                return found
        return None

    def enum_name(self, enum, value):
        if enum not in self.enums:
            names = {}
            data = self.g.unpack(enum + 0x40, "<Qii")  # UEnum::Names: (FName, int64) pairs
            if data and 0 < data[1] <= 1024:
                for i in range(data[1]):
                    entry = data[0] + 16 * i
                    label, number = self.fname(entry), self.g.unpack(entry + 8, "<q")
                    if label and number:
                        names[number[0]] = label.split("::")[-1]
            self.enums[enum] = names
        return self.enums[enum].get(value, value)

    def value(self, kind, address, size, field, depth):
        g = self.g
        simple = {"IntProperty": "<i", "FloatProperty": "<f", "DoubleProperty": "<d", "Int64Property": "<q", "UInt32Property": "<I",
                  "Int16Property": "<h", "UInt16Property": "<H", "Int8Property": "<b"}
        if depth > 8:
            return None
        if kind in simple:
            data = g.unpack(address, simple[kind])
            if not data:
                return None
            return round(data[0], 5) if kind in ("FloatProperty", "DoubleProperty") else data[0]
        if kind == "BoolProperty":
            layout, byte_offset = g.unpack(field + SUB, "<BB"), 0
            mask = g.unpack(field + SUB + 2, "<B")[0]
            byte_offset = layout[1]
            data = g.unpack(address + byte_offset, "<B")
            return bool(data and data[0] & mask)
        if kind == "NameProperty":
            return self.fname(address)
        if kind == "StrProperty":
            return self.string(address)
        if kind == "TextProperty":
            return self.text(address)
        if kind == "ByteProperty":
            data = g.unpack(address, "<B")
            enum = g.ptr(field + SUB)
            return self.enum_name(enum, data[0]) if enum and data else (data[0] if data else None)
        if kind == "EnumProperty":
            enum = g.ptr(field + SUB + 8)
            raw = g.read(address, size)
            return self.enum_name(enum, int.from_bytes(raw, "little")) if raw else None
        if kind == "StructProperty":
            structure = g.ptr(field + SUB)
            return self.record(structure, address, depth + 1)
        if kind in ("ObjectProperty", "ClassProperty", "WeakObjectProperty"):
            if kind == "WeakObjectProperty":
                return None
            target = g.ptr(address)
            return self.u.object_name(target) if target else None
        if kind in ("SoftObjectProperty", "SoftClassProperty"):
            return self.fname(address + 0x10) or None  # FSoftObjectPath::AssetPathName
        if kind == "ArrayProperty":
            inner = g.ptr(field + SUB)
            data = g.unpack(address, "<Qii")
            if not inner or not data or not 0 <= data[1] <= min(data[2], 5000):
                return []
            item = g.i32(inner + 0x3C)
            return [self.value(self.kind(inner), data[0] + item * i, item, inner, depth + 1) for i in range(data[1])]
        if kind == "MapProperty":
            return self.map(address, field, depth)
        self.unknown[kind] = self.unknown.get(kind, 0) + 1
        return None

    # TMap: a set of pairs in a sparse array. FMapProperty holds the key's and the value's properties and then the layout:
    # where the value is in a pair, and (five numbers on) how far one element is from the next.
    def map(self, address, field, depth):
        g = self.g
        key, value = g.ptr(field + SUB), g.ptr(field + SUB + 8)
        value_at, stride = g.i32(field + SUB + 0x10), g.i32(field + SUB + 0x10 + 0x14)
        if not key or not value:
            return None
        value_size = g.i32(value + 0x3C)
        if not 0 < value_at < stride <= 0x4000 or stride < value_at + value_size:
            self.unknown["MapProperty (layout)"] = self.unknown.get("MapProperty (layout)", 0) + 1
            return None
        out = {}
        for entry in self.elements(address, stride):
            found = self.value(self.kind(key), entry, g.i32(key + 0x3C), key, depth + 1)
            out[str(found)] = self.value(self.kind(value), entry + value_at, value_size, value, depth + 1)
        return out

    # the places of the elements of a sparse array (TSet, TMap): those whose allocation bit is set
    def elements(self, address, stride):
        data = self.g.unpack(address, "<Qii")
        if not data or not 0 <= data[1] <= min(data[2], 100000):
            return
        bits_at, bit_count = self.g.ptr(address + 0x20), self.g.i32(address + 0x28)
        words_address = bits_at or address + 0x10  # up to 128 bits are stored inline
        for index in range(data[1]):
            if index < bit_count:
                word = self.g.unpack(words_address + 4 * (index // 32), "<I")
                if word and not word[0] >> (index % 32) & 1:
                    continue
            yield data[0] + stride * index

    def record(self, structure, address, depth=0):
        return {name: self.value(kind, address + offset, size, field, depth)
                for name, kind, offset, size, field in self.fields(structure)}

    def table(self, obj):
        # UDataTable: RowStruct at 0x28, RowMap (TMap<FName, uint8*>) at 0x30: a sparse array and its allocation bits
        structure = self.g.ptr(obj + 0x28)
        found = self.g.unpack(obj + 0x30, "<Qii")
        if not structure or not found or not 0 <= found[1] <= 100000:
            return None
        rows = {}
        for entry in self.elements(obj + 0x30, 24):
            key, row = self.fname(entry), self.g.ptr(entry + 8)
            if key and row:
                rows[key] = self.record(structure, row)
        return {"rowStruct": self.u.object_name(structure), "rows": rows}


def curves(exporter, unreal):
    """The weather's curves the loaded game has (UCurveFloat "C_..."): name -> [[time, value], ...], as the seasons'
    day presets name them. A curve's keys are in its FloatCurve (an FRichCurve)."""
    g, out = unreal.g, {}
    for obj in unreal.objects():
        name = unreal.object_name(obj)
        if not name.startswith("C_") or unreal.object_name(unreal.class_of(obj)) != "CurveFloat":
            continue
        found, walk = None, unreal.class_of(obj)
        while walk and not found:
            found = next((f for f in exporter.fields(walk) if f[0] == "FloatCurve"), None)
            walk = g.ptr(walk + 0x40)
        if not found:
            continue
        structure = g.ptr(found[4] + SUB)
        keys = None
        while structure and not keys:
            keys = next((f for f in exporter.fields(structure) if f[0] == "Keys"), None)
            structure = g.ptr(structure + 0x40)
        if not keys:
            continue
        values = exporter.value(keys[1], obj + found[2] + keys[2], keys[3], keys[4], 0) or []
        points = [[k.get("Time"), k.get("Value")] for k in values if k.get("Time") is not None]
        if points:
            out[name] = points
    return out


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    target = sys.argv[1]
    os.makedirs(target, exist_ok=True)
    unreal = Unreal(Game())
    exporter = Exporter(unreal)
    index, seen = [], set()
    for obj in unreal.objects():
        if unreal.object_name(unreal.class_of(obj)) not in ("DataTable", "CompositeDataTable"):
            continue
        name = unreal.object_name(obj)
        if name.startswith("Default__"):
            continue
        table = exporter.table(obj)
        if table is None:
            continue
        file_name = re.sub(r"[^A-Za-z0-9_.-]", "_", name)
        while file_name.lower() in seen:
            file_name += "_"
        seen.add(file_name.lower())
        with open(os.path.join(target, file_name + ".json"), "w", encoding="utf-8") as out:
            json.dump(table, out, ensure_ascii=False, indent=1)
        columns = list(next(iter(table["rows"].values()), {}).keys())
        index.append({"table": name, "file": file_name + ".json", "rows": len(table["rows"]), "rowStruct": table["rowStruct"],
                      "columns": columns})
    found = curves(exporter, unreal)
    with open(os.path.join(target, "_curves.json"), "w", encoding="utf-8") as out:
        json.dump(found, out, indent=1)
    print(f"{len(found)} curves -> _curves.json")
    index.sort(key=lambda t: -t["rows"])
    with open(os.path.join(target, "_index.json"), "w", encoding="utf-8") as out:
        json.dump(index, out, ensure_ascii=False, indent=1)
    print(f"{len(index)} tables, {sum(t['rows'] for t in index)} rows -> {target}")
    print("property kinds not exported:", exporter.unknown or "none")


if __name__ == "__main__":
    main()
