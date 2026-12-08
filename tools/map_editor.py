"""The MDMP map editor: maps for a server, with a terrain of their own or on one of the game's maps (docs/mapy.md).

    python tools/map_editor.py [map.mdmap]               the window
    python tools/map_editor.py --render map.mdmap out.png   a picture of the map from above, with its objects
    python tools/map_editor.py --export map.mdmap SERVER    what the window's "Eksportuj na serwer" writes
    python tools/map_editor.py --selftest                 checks of the editor's files without a window (ctest)

Needs only Python 3.9+ with tkinter (part of the usual Windows installer).
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def selftest():
    import json
    import math
    import struct

    from mapedit import export, pngio
    from mapedit.model import Catalog, MapDoc, Terrain, new_object
    failures = []

    def check(ok, what):
        if not ok:
            failures.append(what)
            print("FAILED:", what)

    with tempfile.TemporaryDirectory() as tmp:
        # a terrain of its own: brushes change only what they touch, and as asked
        t = Terrain.flat(256, 128, 200)
        check((t.w, t.h) == (129, 65) and t.x0 == -12800 and t.y0 == -6400, "the flat map's size and place")
        rect = t.sculpt("raise", 0, 0, 1000, 300)
        check(rect is not None and abs(t.height_at(0, 0) - 300) < 1e-3, "raising lifts the middle by the strength")
        check(t.height_at(5000, 0) == 0, "raising leaves what is out of the brush")
        t.sculpt("flatten", 0, 0, 1000, 1.0, target=100.0)
        check(abs(t.height_at(0, 0) - 100) < 1e-3, "flattening reaches the height")
        t.paint_ground(2, 0, 0, 600, 1.0)
        i = (t.h // 2) * t.w + t.w // 2
        check(t.paint[4 * i + 2] == 255 and sum(t.paint[4 * i:4 * i + 4]) == 255, "painting rock")
        check(t.paint[0] == 255, "painting leaves the rest")
        check(abs(t.slope_at(5000, 0)) < 1e-6, "flat ground has no slope")
        # PNG height maps both ways
        png = os.path.join(tmp, "h.png")
        lo, hi = t.to_png16(png)
        back = Terrain.from_png(png, 200, lo, hi)
        check(max(abs(a - b) for a, b in zip(back.heights, t.heights)) < (hi - lo) / 60000 + 1e-3,
              "a 16-bit PNG height map comes back the same")
        w, h, ch, depth, px = pngio.decode(pngio.encode(3, 2, bytes(range(18)), 3, 8))
        check((w, h, ch, depth) == (3, 2, 3, 8) and bytes(px) == bytes(range(18)), "PNG of 8 bits")
        # the project file keeps everything
        doc = MapDoc("Próba", "valley", "custom", t)
        doc.water = 50.0
        doc.layers.append({"id": "l1", "name": "Szkic", "visible": True, "locked": False, "server": False})
        doc.add(new_object("spawn", 100, 200, yaw=90.0))
        doc.add(new_object("building", 2000, 0, row="House1", yaw=45.0))
        doc.add(new_object("place", 0, 0, name="Wyspa", radius=3000.0))
        doc.add(new_object("furniture", 300, 300, row="Lantern", layer="l1"))
        path = os.path.join(tmp, "p.mdmap")
        doc.save(path)
        again = MapDoc.load(path)
        check(again.objects == doc.objects and again.layers == doc.layers and again.water == 50.0,
              "the project file keeps objects, layers and water")
        check(list(again.terrain.heights) == list(t.heights) and again.terrain.paint == t.paint,
              "the project file keeps the terrain")
        # the server's file: heights filled in from the terrain
        server = doc.server_file("mapa_proba")
        b = server["objects"][1]
        check(server["format"] == 1 and server["map"] == "valley" and b["row"] == "House1" and "z" in b,
              "the server's file of objects")
        check(server["layers"][1]["server"] is False, "a draft layer is marked for the server")
        # export: the terrain's pieces are glTF the client reads, the grid is the server's format
        lines = export.export_to_server(doc, tmp, texture=32)
        res = os.path.join(tmp, "resources", "mapa_proba")
        pieces = sorted(n for n in os.listdir(os.path.join(res, "terrain")) if n.startswith("c_"))
        check(pieces == ["c_0_0.glb", "c_1_0.glb"], "two pieces of 64 by 64 cells")
        js, binary = export.read_glb(os.path.join(res, "terrain", "c_0_0.glb"))
        acc = js["accessors"]
        check(acc[0]["count"] == 65 * 65 and acc[3]["count"] == 64 * 64 * 6, "a piece's vertices and triangles")
        check(js["images"][0]["mimeType"] == "image/png" and "materials" in js, "a piece has its picture")
        # the first vertex: the map's corner, in glTF's metres with y up
        x, y, z = struct.unpack_from("<3f", binary, js["bufferViews"][0]["byteOffset"])
        check(abs(x + 128) < 1e-4 and abs(z + 64) < 1e-4 and abs(y - t.heights[0] / 100) < 1e-4,
              "glTF (x, y, z) = the game's (x, z, y) / 100")
        nx, ny, nz = struct.unpack_from("<3f", binary, js["bufferViews"][1]["byteOffset"])
        check(abs(ny - 1) < 1e-4, "the normal of flat ground points up")
        idx = struct.unpack_from("<3H", binary, js["bufferViews"][3]["byteOffset"])
        p = [struct.unpack_from("<3f", binary, js["bufferViews"][0]["byteOffset"] + 12 * k) for k in idx]
        cross_y = (p[1][2] - p[0][2]) * (p[2][0] - p[0][0]) - (p[1][0] - p[0][0]) * (p[2][2] - p[0][2])
        check(cross_y > 0, "triangles face up (counter-clockwise from above)")
        meta = open(os.path.join(res, "meta.xml"), encoding="utf-8").read()
        check(meta.count("<file ") == 3 and "terrain/water.glb" in meta, "the resource lists its files")
        with open(os.path.join(tmp, "data", "terrain", "mapa_proba.bin"), "rb") as f:
            head = json.loads(f.readline())
            heights = struct.unpack(f"<{head['width'] * head['height']}h", f.read(2 * head["width"] * head["height"]))
            flags = f.read()
        check(head["step"] == 200 and head["width"] == 129 and heights[i] == round(t.heights[i]),
              "the server's grid of heights")
        check(flags[i] & 1 and not flags[i] & 2 and flags[0] & 16, "the grid's flags")
        with open(os.path.join(tmp, "data", "rp_mapa", "valley.json"), encoding="utf-8") as f:
            written = json.load(f)
        check(written["terrain"]["resource"] == "mapa_proba" and len(written["terrain"]["manifest"]["chunks"]) == 2,
              "the objects' file names the terrain")
        check(any("data/rp_mapa/valley.json" in line for line in lines), "export says what it wrote")
        # checks before export
        doc.add(new_object("building", 99999, 0, row="House1"))
        found = [text for _, text in doc.problems()]
        check(any("poza mapą" in text for text in found), "an object off the map is found")
        # the picture from above
        from mapedit import render
        w, h, rgb = render.terrain_rgb(again)
        check((w, h) == (129, 65) and len(rgb) == w * h * 3, "the picture from above")
        cat = Catalog()
        cat.load(None)
        check("House1" in cat.buildings and "SimpleChest" in cat.furniture, "the catalogs' minimum")
        check(math.isclose(t.falloff(0, 10), 1.0) and t.falloff(10, 10) == 0, "brush fall-off")
    print(f"map editor self-test: {'OK' if not failures else str(len(failures)) + ' failed'}")
    return 1 if failures else 0


def main(argv):
    if len(argv) > 1 and argv[1] == "--selftest":
        return selftest()
    if len(argv) == 4 and argv[1] == "--render":
        from mapedit.gui import save_render
        from mapedit.model import Catalog, MapDoc
        from mapedit.gui import beside_server
        cat = Catalog()
        cat.load(beside_server())
        save_render(MapDoc.load(argv[2], cat), argv[3])
        return 0
    if len(argv) == 4 and argv[1] == "--export":
        from mapedit import export
        from mapedit.model import Catalog, MapDoc
        cat = Catalog()
        cat.load(argv[3])
        for line in export.export_to_server(MapDoc.load(argv[2], cat), argv[3]):
            print(line)
        return 0
    if len(argv) > 2 or (len(argv) == 2 and argv[1].startswith("-")):
        print(__doc__)
        return 2
    from mapedit.gui import run
    run(argv[1] if len(argv) == 2 else None)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
