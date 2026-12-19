"""The MDMP map editor: maps for a server, with a terrain of their own or on one of the game's maps (docs/mapy.md).

    python tools/map_editor.py [map.mdmap]               the window
    python tools/map_editor.py --render map.mdmap out.png   a picture of the map from above, with its objects
    python tools/map_editor.py --render3d map.mdmap out.png the map as the 3D view shows it (Windows)
    python tools/map_editor.py --export map.mdmap SERVER    what the window's "Eksportuj na serwer" writes
    python tools/map_editor.py --info map.mdmap             size, heights, what the export makes, the checks
    python tools/map_editor.py --new map.mdmap [options]    a new map with a terrain of its own, without the window:
        --size 2048x2048   metres (default 1024x1024)     --cell 2      metres between the grid's points
        --hills 60         hills this high (m), or         --png h.png --low -10 --high 150 (black, white in m)
        --feature 300      the hills' size (m)             --seed 1
        --name name        --map valley|oxbow|backwood     --water 0     the water's level (m)
    python tools/map_editor.py --selftest                 checks of the editor's files without a window (ctest)

A big map (docs/mapy-duze.md): at most 4097 x 4097 points of the grid (8 km at 2 m, 16 km at 4 m), about 0.9 GB
of export (a server takes 1 GB of its players' files).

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
        # the border ring: its inner edge is the map's edge, it faces up as the pieces do
        js, binary = export.read_glb(os.path.join(res, "terrain", "border.glb"))
        idx = struct.unpack_from("<3H", binary, js["bufferViews"][3]["byteOffset"])
        p = [struct.unpack_from("<3f", binary, js["bufferViews"][0]["byteOffset"] + 12 * k) for k in idx]
        cross_y = (p[1][2] - p[0][2]) * (p[2][0] - p[0][0]) - (p[1][0] - p[0][0]) * (p[2][2] - p[0][2])
        x, y, z = struct.unpack_from("<3f", binary, js["bufferViews"][0]["byteOffset"])
        check(cross_y > 0 and abs(x + 128) < 1e-4 and abs(z + 64) < 1e-4 and abs(y - t.heights[0] / 100) < 1e-4,
              "the border starts at the map's corner and faces up")
        meta = open(os.path.join(res, "meta.xml"), encoding="utf-8").read()
        check(meta.count("<file ") == 4 and "terrain/water.glb" in meta and "terrain/border.glb" in meta,
              "the resource lists its files")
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
        # ground at the water's level is moved off it (no stripes in the game), the rest stays
        flat = Terrain.flat(64, 64, 200)
        flat.heights[0], flat.heights[1], flat.heights[2] = 0.0, -10.0, 40.0
        moved = export.shored(flat, 0.0)
        check(moved.heights[0] == 15.0 and moved.heights[1] == -15.0 and moved.heights[2] == 40.0 and
              flat.heights[0] == 0.0 and export.shored(flat, None) is flat, "ground is kept off the water's level")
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
        # a big map: the limits, the estimate of the export, the description
        from mapedit.model import RESOURCE_LIMIT, check_size, chunk_for, export_estimate
        check_size(4097, 4097, 200)
        try:
            check_size(4098, 4097, 200)
            check(False, "a grid over the limit is refused")
        except ValueError as e:
            check("co najmniej" in str(e), "a grid over the limit says what to do")
        pieces, size = export_estimate(t.w, t.h, texture=32)
        check(pieces == 2, "the estimate's pieces")
        made = sum(os.path.getsize(os.path.join(res, "terrain", n)) for n in os.listdir(os.path.join(res, "terrain"))
                   if n.startswith("c_"))
        check(0.5 < size / made < 2, f"the estimate of the export is near what it made ({size} for {made})")
        check(export_estimate(4097, 4097)[1] < RESOURCE_LIMIT < export_estimate(4097, 4097, texture=512)[1],
              "8 km at 2 m fits the 1 GB of a server's files")
        check(chunk_for(2049, 2049) == (64, 256) and chunk_for(2113, 2049) == (128, 512),
              "pieces of 128 cells only past 1024 pieces of 64")
        check(export_estimate(4097, 4097)[0] == 1024, "8 km at 2 m: 1024 pieces, far from the 4096 files a server sends")
        check(any("Rozmiar: 256 × 128 m" in line for line in doc.describe()), "the map's description")
        high = Terrain.flat(64, 64, 200)
        high.heights[0] = 40000.0
        check(any("-327" in text for _, text in MapDoc("w", "valley", "custom", high).problems()),
              "heights over the server grid's range are found")
        # the server beside the tools of unpacked packages
        from mapedit.gui import beside_server
        for folder in ("MDMP-tools", "MDMP-server/resources"):
            os.makedirs(os.path.join(tmp, "pk", folder))
        open(os.path.join(tmp, "pk", "MDMP-server", "mdmp_server.exe"), "w").close()
        check(beside_server(os.path.join(tmp, "pk", "MDMP-tools")) == os.path.join(tmp, "pk", "MDMP-server"),
              "the editor finds the server unpacked beside it")
    # the 3D view without a window: the camera, the picking and the pieces of the mesh
    import ctypes

    from mapedit import view3d
    check(ctypes.sizeof(view3d.Pfd) == 40 and view3d.Pfd.depth.offset == 23, "3D: Windows' pixel format as it is laid out")
    t = Terrain.flat(512, 256, 200)
    t.sculpt("raise", 8000, 0, 3000, 1500)
    cam = view3d.Camera(0, 0, 0, yaw=90, pitch=40, dist=20000)
    for place in ((0, 0, 0), (4000, -2000, 0), (8000, 0, t.height_at(8000, 0))):
        px, py = cam.project(*place, 1000, 700)
        hit = view3d.pick(t, cam.eye(), cam.ray(px, py, 1000, 700))
        check(hit is not None and math.dist(hit, place) < 30, f"3D: a click finds the ground where it is seen {place}")
    low = view3d.Camera(0, 0, 0, pitch=10, dist=20000)  # the top of its picture is sky
    check(view3d.pick(t, low.eye(), low.ray(500, 0, 1000, 700)) is None, "3D: a click into the sky finds nothing")
    check(view3d.pick(t, (0, 0, 5000), (0, 0, 1)) is None, "3D: a ray upwards finds nothing")
    doc = MapDoc("trzy", "valley", "custom", t)
    pos, col, idx = view3d.chunk_mesh(doc, 0, 0, 1)
    check(len(pos) == len(col) == 3 * 65 * 65 and len(idx) == 6 * 64 * 64 and max(idx) == 65 * 65 - 1, "3D: a whole piece")
    check(view3d.chunk_count(t, 1) == (4, 2) and view3d.chunk_count(t, 3) == (2, 1), "3D: how many pieces")
    pos, col, idx = view3d.chunk_mesh(doc, 1, 0, 3)
    check(pos[0] == t.x0 + 192 * 200 and pos[-3] == t.x0 + 256 * 200 and len(idx) == 6 * 22 * 43,
          "3D: a coarse piece reaches the map's edge")
    check(view3d.chunks_touched(t, (60, 10, 70, 20), 1) == [(0, 0), (1, 0)], "3D: a brush on a seam touches both pieces")
    check(view3d.mesh_step(Terrain(4097, 4097, 200, 0, 0)) == 5, "3D: a big map is drawn coarser")
    doc.add(new_object("building", 1000, 1000, row="House1", yaw=45))
    doc.add(new_object("clear", 1000, 1000, hx=3000, hy=3000))
    check(view3d.object_at(doc.objects, 1100, 1100)["type"] == "building"
          and view3d.object_at(doc.objects, 3500, 1000)["type"] == "clear"
          and view3d.object_at(doc.objects, -9000, 0) is None, "3D: the object under a click")
    cells = view3d.cells_of([("pine", 100, 100, 0), ("pine", -100, 100, 5), ("rock", 200, 4000, 0)])
    check(sorted(cells) == [(-1, 0), (0, 0)] and len(cells[(0, 0)]) == 2, "3D: the game's things by squares")
    check(not view3d.cells_near(view3d.Camera(dist=200000)) and (0, 0) in view3d.cells_near(view3d.Camera(dist=5000)),
          "3D: the game's things show from near only")

    print(f"map editor self-test: {'OK' if not failures else str(len(failures)) + ' failed'}")
    return 1 if failures else 0


def new_map(argv):
    """--new: a map made from options, saved; -> the exit code"""
    from mapedit.model import GAME_MAPS, MapDoc, Terrain, new_object
    options = {"--size": "1024x1024", "--cell": "2", "--hills": None, "--feature": "300", "--seed": "1", "--png": None,
               "--low": "-10", "--high": "150", "--name": None, "--map": "valley", "--water": None}
    path, rest = argv[0], argv[1:]
    if not path.endswith(".mdmap") or len(rest) % 2:
        print("--new map.mdmap [--size WxH] [--cell M] [--hills M | --png FILE] ... (python map_editor.py --help)")
        return 2
    for key, value in zip(rest[::2], rest[1::2]):
        if key not in options:
            print(f"Nie znam opcji {key}.")
            return 2
        options[key] = value
    try:
        if options["--map"] not in GAME_MAPS:
            raise ValueError(f"--map: jedna z {', '.join(GAME_MAPS)}")
        cell = float(options["--cell"]) * 100
        if options["--png"]:
            t = Terrain.from_png(options["--png"], cell, float(options["--low"]) * 100, float(options["--high"]) * 100)
        else:
            sx, sy = (float(v) for v in options["--size"].lower().split("x"))
            t = Terrain.flat(sx, sy, cell)
            if options["--hills"]:
                t.generate_hills(float(options["--hills"]) * 100, float(options["--feature"]), int(options["--seed"]))
        name = options["--name"] or os.path.splitext(os.path.basename(path))[0]
        doc = MapDoc(name, options["--map"], "custom", t)
        if options["--water"] is not None:
            doc.water = float(options["--water"]) * 100
        doc.add(new_object("spawn", *dry_middle(t, doc.water)))
        doc.save(path)
    except (ValueError, OSError) as e:
        print(f"Nie zrobiono mapy: {e}")
        return 1
    print(f"Zapisano {path}")
    return info(doc)


def dry_middle(t, water):
    """the place nearest the map's middle with ground over the water (the start of a new map)"""
    cx, cy = t.x0 + t.width_cm / 2, t.y0 + t.height_cm / 2
    if water is None:
        return cx, cy
    step = max(t.cell, min(t.width_cm, t.height_cm) / 200)
    best = None
    for iy in range(int(t.height_cm // step) + 1):
        for ix in range(int(t.width_cm // step) + 1):
            x, y = t.x0 + ix * step, t.y0 + iy * step
            far = (x - cx) ** 2 + (y - cy) ** 2
            if (best is None or far < best[0]) and t.height_at(x, y) > water + 100:
                best = (far, x, y)
    return (best[1], best[2]) if best else (cx, cy)


def info(doc, catalog=None):
    for line in doc.describe():
        print(line)
    for _, text in doc.problems(catalog):
        print("Uwaga:", text)
    return 0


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
    if len(argv) == 4 and argv[1] == "--render3d":
        from mapedit import view3d
        from mapedit.gui import beside_server
        from mapedit.model import Catalog, MapDoc
        cat = Catalog()
        cat.load(beside_server())
        doc = MapDoc.load(argv[2], cat)
        things = cat.things_of(doc.game_map) if doc.mode == "game" else None
        view3d.save_picture(doc, argv[3], things=things)
        return 0
    if len(argv) == 4 and argv[1] == "--export":
        from mapedit import export
        from mapedit.model import Catalog, MapDoc
        cat = Catalog()
        cat.load(argv[3])
        for line in export.export_to_server(MapDoc.load(argv[2], cat), argv[3]):
            print(line)
        return 0
    if len(argv) >= 3 and argv[1] == "--new":
        return new_map(argv[2:])
    if len(argv) == 3 and argv[1] == "--info":
        from mapedit.gui import beside_server
        from mapedit.model import Catalog, MapDoc
        cat = Catalog()
        cat.load(beside_server())
        return info(MapDoc.load(argv[2], cat), cat)
    if len(argv) > 2 or (len(argv) == 2 and argv[1].startswith("-")):
        print(__doc__)
        return 2
    from mapedit.gui import run
    run(argv[1] if len(argv) == 2 else None)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
