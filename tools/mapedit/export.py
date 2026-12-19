"""What the editor writes for a server and its players:

- the terrain of a map of its own cut into square pieces, each a glTF binary (.glb) with its baked ground picture,
  which a client downloads like any file of a resource and shows with collision (docs/mapy.md);
- a flat plane of water, if the map has a water level (no collision);
- the server's ground grid (data/terrain/<name>.bin, the format of tools/make_terrain_grid.py), so the server can know
  the heights (getGroundZ, NPC paths) of the new terrain; today's server reads only data/terrain/<game map>.bin, so
  this one waits for the map client (docs/mapy.md);
- data/rp_mapa/<map>.json, the objects that rp_mapa places.

glTF is right handed, Y up, in metres; the game is left handed, Z up, in centimetres: a point (x, y, z) of the game is
(x, z, y) / 100 in the file, as client/game/glb.h reads it back.
"""
import copy
import json
import math
import os
import shutil
import struct
from array import array

from . import pngio
from .model import GROUNDS, RESOURCE_LIMIT, TEXTURE, chunk_for, megabytes, value_noise
GROUND, BLOCKED, STEEP, ROAD, EDGE = 1, 2, 4, 8, 16


# ---------------------------------------------------------------- glb
def _pad(data, byte):
    return data + byte * ((4 - len(data) % 4) % 4)


def write_glb(path, meshes, picture=None, name="mdmp"):
    """meshes: [(positions [x,y,z,...] in the game's cm, normals in the game's axes, uv, indices)] -> one node each.
    picture: PNG bytes, the base colour of one material all the meshes share."""
    buffers, views, accessors, gltf_meshes, nodes = bytearray(), [], [], [], []

    def view(data, target=None):
        nonlocal buffers
        buffers = bytearray(_pad(bytes(buffers), b"\x00"))
        entry = {"buffer": 0, "byteOffset": len(buffers), "byteLength": len(data)}
        if target:
            entry["target"] = target
        views.append(entry)
        buffers += data
        return len(views) - 1

    for n, (pos, nor, uv, idx) in enumerate(meshes):
        count = len(pos) // 3
        gpos = array("f")
        for i in range(count):
            gpos.extend((pos[3 * i] / 100.0, pos[3 * i + 2] / 100.0, pos[3 * i + 1] / 100.0))
        gnor = array("f")
        for i in range(count):
            gnor.extend((nor[3 * i], nor[3 * i + 2], nor[3 * i + 1]))
        guv = array("f", uv)
        big = count > 65535
        gidx = array("I" if big else "H", idx)
        if gidx.itemsize != (4 if big else 2):
            gidx = array("L" if big else "H", idx)
        for a in (gpos, gnor, guv, gidx):
            if struct.pack("=H", 1) != struct.pack("<H", 1):
                a.byteswap()
        lo = [min(gpos[k::3]) for k in range(3)]
        hi = [max(gpos[k::3]) for k in range(3)]
        base = len(accessors)
        accessors.append({"bufferView": view(gpos.tobytes(), 34962), "componentType": 5126, "count": count,
                          "type": "VEC3", "min": lo, "max": hi})
        accessors.append({"bufferView": view(gnor.tobytes(), 34962), "componentType": 5126, "count": count,
                          "type": "VEC3"})
        accessors.append({"bufferView": view(guv.tobytes(), 34962), "componentType": 5126, "count": count,
                          "type": "VEC2"})
        accessors.append({"bufferView": view(gidx.tobytes(), 34963), "componentType": 5125 if big else 5123,
                          "count": len(idx), "type": "SCALAR"})
        primitive = {"attributes": {"POSITION": base, "NORMAL": base + 1, "TEXCOORD_0": base + 2},
                     "indices": base + 3, "mode": 4}
        if picture:
            primitive["material"] = 0
        gltf_meshes.append({"name": f"{name}_{n}", "primitives": [primitive]})
        nodes.append({"mesh": n, "name": f"{name}_{n}"})
    doc = {"asset": {"version": "2.0", "generator": "MDMP map editor"}, "scene": 0,
           "scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": gltf_meshes,
           "accessors": accessors, "bufferViews": views}
    if picture:
        doc["images"] = [{"bufferView": view(picture), "mimeType": "image/png"}]
        doc["textures"] = [{"source": 0, "sampler": 0}]
        doc["samplers"] = [{"magFilter": 9729, "minFilter": 9987, "wrapS": 33071, "wrapT": 33071}]
        doc["materials"] = [{"name": name, "pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                                                     "metallicFactor": 0.0, "roughnessFactor": 1.0}}]
    doc["buffers"] = [{"byteLength": len(_pad(bytes(buffers), b"\x00"))}]
    js = _pad(json.dumps(doc, separators=(",", ":")).encode(), b" ")
    binary = _pad(bytes(buffers), b"\x00")
    total = 12 + 8 + len(js) + 8 + len(binary)
    out = struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js + \
        struct.pack("<II", len(binary), 0x004E4942) + binary
    with open(path, "wb") as f:
        f.write(out)
    return len(out)


def read_glb(path):
    """the JSON part of a .glb and its binary chunk (for checks)"""
    with open(path, "rb") as f:
        data = f.read()
    magic, version, total = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67 or version != 2 or total != len(data):
        raise ValueError("not a glb file")
    jlen, _ = struct.unpack_from("<II", data, 12)
    js = json.loads(data[20:20 + jlen])
    blen, _ = struct.unpack_from("<II", data, 20 + jlen)
    return js, data[28 + jlen:28 + jlen + blen]


# ---------------------------------------------------------------- the terrain's colour
def vertex_colours(terrain):
    """the albedo of every vertex from its painted grounds: three bytes each"""
    n = terrain.w * terrain.h
    out = bytearray(3 * n)
    p = terrain.paint
    cols = [c for _, c in GROUNDS]
    for i in range(n):
        a, b, c, d = p[4 * i], p[4 * i + 1], p[4 * i + 2], p[4 * i + 3]
        for k in range(3):
            out[3 * i + k] = (a * cols[0][k] + b * cols[1][k] + c * cols[2][k] + d * cols[3][k]) // 255
    return out


_DETAIL = {}


def _detail(size):
    """a tileable picture of small changes of brightness (0.85..1.15), the grain of the ground"""
    if size not in _DETAIL:
        out = array("f")
        for y in range(size):
            for x in range(size):
                v = 0.0
                for f, a in ((8, 0.5), (32, 0.3), (96, 0.2)):
                    # tileable: noise on a torus of f cells
                    u, w = x * f / size, y * f / size
                    v += a * (_tile(u, w, f))
                out.append(0.85 + 0.3 * v)
        _DETAIL[size] = out
    return _DETAIL[size]


def _tile(x, y, period):
    ix, iy = math.floor(x), math.floor(y)
    fx, fy = x - ix, y - iy
    sx, sy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)

    def h(a, b):
        return value_noise(a % period, b % period, 11)
    a, b, c, d = h(ix, iy), h(ix + 1, iy), h(ix, iy + 1), h(ix + 1, iy + 1)
    top = a + (b - a) * sx
    return top + ((c + (d - c) * sx) - top) * sy


def bake_picture(terrain, colours, ix0, iy0, cells, size):
    """the PNG of a piece: its row 0 is the piece's north (largest y), as its texture places say"""
    w, h = terrain.w, terrain.h
    detail = _detail(size)
    raw = bytearray(3 * size * size)
    step = cells / size
    for r in range(size):
        fy = iy0 + (size - 1 - r + 0.5) * step
        jy = min(int(fy), h - 2)
        ty = min(1.0, max(0.0, fy - jy))
        for col in range(size):
            fx = ix0 + (col + 0.5) * step
            jx = min(int(fx), w - 2)
            tx = min(1.0, max(0.0, fx - jx))
            i = jy * w + jx
            k = detail[r * size + col]
            o = 3 * (r * size + col)
            for ch in range(3):
                a = colours[3 * i + ch] + (colours[3 * (i + 1) + ch] - colours[3 * i + ch]) * tx
                b = colours[3 * (i + w) + ch] + (colours[3 * (i + w + 1) + ch] - colours[3 * (i + w) + ch]) * tx
                raw[o + ch] = max(0, min(255, int((a + (b - a) * ty) * k)))
    return pngio.encode(size, size, raw, 3, 8)


# ---------------------------------------------------------------- the pieces
def normal_at(terrain, ix, iy):
    hs, w, h = terrain.heights, terrain.w, terrain.h
    l, r = hs[iy * w + max(0, ix - 1)], hs[iy * w + min(w - 1, ix + 1)]
    d, u = hs[max(0, iy - 1) * w + ix], hs[min(h - 1, iy + 1) * w + ix]
    dx = (r - l) / ((min(w - 1, ix + 1) - max(0, ix - 1)) * terrain.cell)
    dy = (u - d) / ((min(h - 1, iy + 1) - max(0, iy - 1)) * terrain.cell)
    n = math.sqrt(dx * dx + dy * dy + 1)
    return -dx / n, -dy / n, 1 / n


SHORE = 15.0  # cm: no ground this near the water's level, or the two fight for the same pixels (stripes in the game)


def shored(terrain, water):
    """the terrain with every point nearer than SHORE to the water moved away from it: one at or over the level up
    (dry, as the editor draws it), one under it down; the terrain itself when nothing is that near"""
    if water is None:
        return terrain
    lo, hi = water - SHORE, water + SHORE
    heights = terrain.heights
    if not any(lo < z < hi for z in heights):
        return terrain
    out = copy.copy(terrain)
    out.heights = array("f", (z if not lo < z < hi else (hi if z >= water else lo) for z in heights))
    return out


def piece_mesh(terrain, ix0, iy0, ix1, iy1):
    pos, nor, uv, idx = array("f"), array("f"), array("f"), []
    cw, ch = ix1 - ix0, iy1 - iy0
    for iy in range(iy0, iy1 + 1):
        for ix in range(ix0, ix1 + 1):
            x, y = terrain.to_world(ix, iy)
            pos.extend((x, y, terrain.heights[iy * terrain.w + ix]))
            nor.extend(normal_at(terrain, ix, iy))
            uv.extend(((ix - ix0) / cw, 1.0 - (iy - iy0) / ch))
    row = cw + 1
    for j in range(ch):
        for i in range(cw):
            a = j * row + i
            b, c, d = a + 1, a + row, a + row + 1
            # front up: as glTF counts it (counter-clockwise seen from above)
            idx.extend((a, c, b, b, c, d))
    return pos, nor, uv, idx


def border_mesh(terrain, water):
    """a ring of ground around the map, so that past its edge there is neither nothing to see nor nothing to stand on:
    with water a sea floor that sinks away under it, without water a ring of hills that ends in a cliff too steep to
    climb. Its inner edge is the map's edge, vertex for vertex. -> (positions, normals, uv, indices)"""
    t = terrain
    w, h = t.w, t.h
    loop = [(ix, 0) for ix in range(w)] + [(w - 1, iy) for iy in range(1, h)] + \
           [(ix, h - 1) for ix in range(w - 2, -1, -1)] + [(0, iy) for iy in range(h - 2, 0, -1)]
    if water is None:  # out (cm), how much higher than the edge (cm): 11 degrees, 28, and a cliff
        rings = [(0, 0), (20000, 4000), (60000, 25000), (66000, 60000)]
    else:  # under the water, down to 40 m below it
        rings = [(0, None), (30000, -1500), (250000, -4000), (300000, -4000)]
    pos, nor, uv, idx = array("f"), array("f"), array("f"), []
    for ix, iy in loop:
        ox = (-1 if ix == 0 else 1 if ix == w - 1 else 0)
        oy = (-1 if iy == 0 else 1 if iy == h - 1 else 0)
        n = math.hypot(ox, oy)
        ox, oy = ox / n, oy / n
        x, y = t.to_world(ix, iy)
        edge = t.heights[iy * w + ix]
        for out, rise in rings:
            if rise is None:
                z = edge
            elif water is None:
                z = edge + rise
            else:
                z = min(edge, water + rise)
            px, py = x + ox * out, y + oy * out
            pos.extend((px, py, z))
            nor.extend((0.0, 0.0, 1.0))
            uv.extend((px / 5000, py / 5000))
    r, count = len(rings), len(loop)
    for i in range(count):
        j = (i + 1) % count
        for k in range(r - 1):
            a, b = i * r + k, j * r + k  # this ring, the next place along the edge
            c, d = a + 1, b + 1          # the ring further out
            # front up as piece_mesh has it
            idx.extend((a, b, c, b, d, c))
    return pos, nor, uv, idx


def export_terrain(doc, folder, progress=None, chunk=None, texture=TEXTURE):
    """the pieces of the terrain into folder/terrain/, and terrain.json, which lists them; -> the manifest. Pieces of 64
    cells, of 128 on a big map (model.chunk_for), the picture then twice as big"""
    t = shored(doc.terrain, doc.water)
    if chunk is None:
        chunk, texture = chunk_for(t.w, t.h, texture)
    out = os.path.join(folder, "terrain")
    os.makedirs(out, exist_ok=True)
    for old in os.listdir(out):
        if old.endswith(".glb"):
            os.remove(os.path.join(out, old))
    colours = vertex_colours(t)
    pieces = []
    nx, ny = math.ceil((t.w - 1) / chunk), math.ceil((t.h - 1) / chunk)
    done = 0
    for cy in range(ny):
        for cx in range(nx):
            ix0, iy0 = cx * chunk, cy * chunk
            ix1, iy1 = min(t.w - 1, ix0 + chunk), min(t.h - 1, iy0 + chunk)
            mesh = piece_mesh(t, ix0, iy0, ix1, iy1)
            picture = bake_picture(t, colours, ix0, iy0, max(ix1 - ix0, iy1 - iy0), texture)
            name = f"c_{cx}_{cy}.glb"
            size = write_glb(os.path.join(out, name), [mesh], picture, name=f"teren_{cx}_{cy}")
            lo, hi = min(mesh[0][2::3]), max(mesh[0][2::3])
            x0, y0 = t.to_world(ix0, iy0)
            x1, y1 = t.to_world(ix1, iy1)
            pieces.append({"file": "terrain/" + name, "x0": x0, "y0": y0, "x1": x1, "y1": y1, "z0": lo, "z1": hi,
                           "bytes": size})
            done += 1
            if progress:
                progress(done, nx * ny)
    manifest = {"format": 1, "name": doc.name, "map": doc.game_map, "cell": t.cell, "chunk": chunk, "chunks": pieces,
                "bounds": [t.x0, t.y0, t.x0 + t.width_cm, t.y0 + t.height_cm], "hideGameWorld": True}
    ring = border_mesh(t, doc.water)
    ground = (96, 112, 70) if doc.water is None else (88, 82, 64)  # grass of the hills, the sea's floor
    write_glb(os.path.join(out, "border.glb"), [ring], pngio.encode(4, 4, bytes(ground) * 16, 3, 8), name="brzeg")
    manifest["border"] = {"file": "terrain/border.glb"}
    if doc.water is not None:
        # to the horizon: 30 km past the edges
        manifest["water"] = {"file": "terrain/water.glb", "z": doc.water}
        far = 3000000
        x0, y0 = t.x0 - far, t.y0 - far
        x1, y1 = t.x0 + t.width_cm + far, t.y0 + t.height_cm + far
        z = doc.water
        quad = (array("f", [x0, y0, z, x1, y0, z, x0, y1, z, x1, y1, z]), array("f", [0, 0, 1] * 4),
                array("f", [x0 / 5000, -y0 / 5000, x1 / 5000, -y0 / 5000, x0 / 5000, -y1 / 5000, x1 / 5000, -y1 / 5000]),
                [0, 2, 1, 1, 2, 3])
        blue = pngio.encode(4, 4, bytes((38, 72, 98)) * 16, 3, 8)
        write_glb(os.path.join(out, "water.glb"), [quad], blue, name="woda")
    with open(os.path.join(out, "terrain.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=1)
    return manifest


# ---------------------------------------------------------------- the server's grid
def write_server_grid(doc, path):
    """heights (int16 cm) and flags of every vertex, the format of tools/make_terrain_grid.py"""
    t = shored(doc.terrain, doc.water)
    w, h = t.w, t.h
    heights = array("h", bytes(2 * w * h))
    flags = bytearray(w * h)
    steep = 0.84 * t.cell
    for iy in range(h):
        for ix in range(w):
            i = iy * w + ix
            z = t.heights[i]
            heights[i] = max(-32767, min(32767, int(round(z))))
            f = GROUND
            if ix in (0, w - 1) or iy in (0, h - 1):
                f |= EDGE
            else:
                around = (t.heights[i - 1], t.heights[i + 1], t.heights[i - w], t.heights[i + w])
                if max(abs(a - z) for a in around) > steep:
                    f |= STEEP
            if t.paint[4 * i + 1] > 160:
                f |= ROAD  # earth paths: NPCs keep to them
            if doc.water is not None and z < doc.water - 60:
                f |= BLOCKED
            flags[i] = f
    if struct.pack("=h", 1) != struct.pack("<h", 1):
        heights.byteswap()
    head = {"map": doc.name, "x0": t.x0, "y0": t.y0, "step": t.cell, "width": w, "height": h,
            "flags": {"ground": GROUND, "blocked": BLOCKED, "steep": STEEP, "road": ROAD, "edge": EDGE}}
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write((json.dumps(head) + "\n").encode())
        f.write(heights.tobytes())
        f.write(bytes(flags))


# ---------------------------------------------------------------- all of it, into a server's folder
def resource_name(doc):
    plain = doc.name.lower().translate(str.maketrans("ąćęłńóśźż", "acelnoszz"))
    clean = "".join(ch if ch.isalnum() else "_" for ch in plain)
    clean = "".join(ch for ch in clean if ch in "abcdefghijklmnopqrstuvwxyz0123456789_") or "mapa"
    return "mapa_" + clean[:40]


def export_to_server(doc, server, progress=None, texture=TEXTURE):
    """-> a list of lines saying what was written"""
    said = []
    data = os.path.join(server, "data", "rp_mapa")
    os.makedirs(data, exist_ok=True)
    resource = None
    if doc.mode == "custom" and doc.terrain:
        resource = resource_name(doc)
        folder = os.path.join(server, "resources", resource)
        os.makedirs(folder, exist_ok=True)
        manifest = export_terrain(doc, folder, progress, texture=texture)
        models = os.path.join(folder, "models")
        if os.path.isdir(models):
            shutil.rmtree(models)
        files = [p["file"] for p in manifest["chunks"]] + [manifest[k]["file"] for k in ("border", "water") if k in manifest]
        for name, src in doc.models.items():
            os.makedirs(models, exist_ok=True)
            shutil.copyfile(src, os.path.join(models, name))
            files.append("models/" + name)
        with open(os.path.join(folder, "meta.xml"), "w", encoding="utf-8") as f:
            f.write("<!-- Made by the map editor (tools/map_editor.py) for the map \"" + doc.name.replace("--", "-") +
                    "\": the terrain's pieces and the map's own models, which players download. rp_mapa shows them "
                    "(data/rp_mapa/" + doc.game_map + ".json names this resource). Made again at every export. -->\n")
            f.write('<meta autostart="false">\n')
            for name in files:
                f.write(f'    <file src="{name}" />\n')
            f.write("</meta>\n")
        total = sum(os.path.getsize(os.path.join(folder, p)) for p in files)
        said.append(f"resources/{resource}/: {len(manifest['chunks'])} kawałków terenu, {len(doc.models)} modeli, "
                    f"{megabytes(total)} do pobrania przez graczy")
        if total > RESOURCE_LIMIT:
            said.append(f"UWAGA: ponad {megabytes(RESOURCE_LIMIT)}, serwer nie przyjmie zasobu; zmniejsz mapę albo ustaw "
                        "większy odstęp siatki")
        grid = os.path.join(server, "data", "terrain", resource + ".bin")
        write_server_grid(doc, grid)
        said.append(f"data/terrain/{resource}.bin: wysokości terenu dla serwera (getGroundZ, drogi NPC); serwer użyje "
                    "ich, gdy rp_mapa włączy ten teren (serwer i klient nowsze niż 0.20.0-alpha, docs/mapy.md)")
    content = doc.server_file(resource)
    if resource:
        with open(os.path.join(server, "resources", resource, "terrain", "terrain.json"), encoding="utf-8") as f:
            content["terrain"]["manifest"] = json.load(f)
    target = os.path.join(data, doc.game_map + ".json")
    with open(target + ".new", "w", encoding="utf-8") as f:
        json.dump(content, f, ensure_ascii=False, indent=1)
    os.replace(target + ".new", target)
    said.append(f"data/rp_mapa/{doc.game_map}.json: {len(doc.objects)} obiektów")
    return said
