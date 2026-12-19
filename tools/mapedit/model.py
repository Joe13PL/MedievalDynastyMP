"""The map editor's data, without any window: a map's terrain (heights and the ground painted on it), its objects in
layers, the game's catalogs the objects come from, the project file and what is checked before export.

Units are the game's: centimetres, X and Y on the ground, Z up, yaw in degrees from +X towards +Y.
"""
import copy
import json
import math
import os
import re
import struct
import zipfile
from array import array

from . import pngio

GAME_MAPS = ("valley", "oxbow", "backwood")
# the ground's kinds that can be painted, as baked into the terrain's picture: name, colour
GROUNDS = (("Trawa", (86, 118, 52)), ("Ziemia", (116, 92, 62)), ("Skała", (122, 120, 114)), ("Piasek", (194, 178, 128)))
NONE = -32768  # a cell of a scanned grid without ground

# How big a map can be (docs/mapy-duze.md):
MAX_VERTICES = 4097 * 4097   # of the terrain's grid: 8 km at 2 m, 16 km at 4 m; its export is about 0.9 GB
GRID_LIMIT = 32767           # cm: the server's grid keeps heights as int16, so -327.67..327.67 m
RESOURCE_LIMIT = 1 << 30     # bytes of the client files of all resources a server takes (shared/assets.h kMaxTotal)
CHUNK = 64                   # cells of a terrain piece's side (export.py)
TEXTURE = 256                # pixels of a piece's picture side (export.py)
MOST_PIECES = 1024           # more pieces than this: pieces of 128 cells (a server sends at most 4096 files)


def chunk_for(w, h, texture=TEXTURE):
    """(cells of a piece's side, pixels of its picture's side) for a grid of w x h vertices: pieces of 64 cells, and of
    128 for a big map, the picture as fine on the ground either way"""
    if math.ceil((w - 1) / CHUNK) * math.ceil((h - 1) / CHUNK) <= MOST_PIECES:
        return CHUNK, texture
    return 2 * CHUNK, 2 * texture

# Object types: what they are called, which fields they have (with defaults) and what places them.
#   game  - works with the released client (the server places the game's own things)
#   client - needs the client that shows the server's own terrain and models (docs/mapy.md)
TYPES = {
    "building": {"name": "Budynek gry", "needs": "game", "fields": {"row": "House1", "yaw": 0.0, "built": "all",
                                                                   "hx": 300.0, "hy": 300.0, "clear": True}},
    "furniture": {"name": "Mebel gry", "needs": "game", "fields": {"row": "SimpleChest", "yaw": 0.0}},
    "model": {"name": "Własny model", "needs": "client", "fields": {"file": "", "yaw": 0.0, "pitch": 0.0, "roll": 0.0,
                                                                    "scale": 1.0, "collision": True}},
    "clear": {"name": "Wycinka", "needs": "game", "fields": {"hx": 1000.0, "hy": 1000.0, "yaw": 0.0}},
    "remove": {"name": "Usuń rzecz gry", "needs": "game", "fields": {"radius": 60.0}},
    "spawn": {"name": "Start", "needs": "game", "fields": {"yaw": 0.0}},
    "place": {"name": "Nazwane miejsce", "needs": "game", "fields": {"name": "Okolica", "radius": 2500.0}},
    "protect": {"name": "Zakaz budowy", "needs": "game", "fields": {"radius": 1500.0}},
    "marker": {"name": "Znacznik [E]", "needs": "game", "fields": {"label": "Tablica", "prompt": "Czytaj",
                                                                   "text": "", "range": 250.0}},
}
SIZED = {"clear": ("hx", "hy"), "building": ("hx", "hy"), "place": ("radius",), "protect": ("radius",),
         "remove": ("radius",)}


# ---------------------------------------------------------------- noise
def _hash(ix, iy, seed):
    n = (ix * 374761393 + iy * 668265263 + seed * 2246822519) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFF) / 65535.0


def value_noise(x, y, seed=0):
    ix, iy = math.floor(x), math.floor(y)
    fx, fy = x - ix, y - iy
    sx, sy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a, b = _hash(ix, iy, seed), _hash(ix + 1, iy, seed)
    c, d = _hash(ix, iy + 1, seed), _hash(ix + 1, iy + 1, seed)
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy


def fbm(x, y, seed=0, octaves=5):
    total, amp, freq, norm = 0.0, 1.0, 1.0, 0.0
    for o in range(octaves):
        total += value_noise(x * freq, y * freq, seed + o * 101) * amp
        norm += amp
        amp *= 0.5
        freq *= 2.0
    return total / norm


# ---------------------------------------------------------------- how big
def check_size(w, h, cell_cm):
    """ValueError (in Polish, for the window) when a grid of w x h vertices is too small or too big"""
    if w < 3 or h < 3:
        raise ValueError("Mapa musi mieć co najmniej 3 × 3 punkty siatki.")
    if w * h > MAX_VERTICES:
        side_m = math.sqrt((w - 1) * (h - 1)) * cell_cm / 100
        least = math.ceil(side_m * 100 / (math.sqrt(MAX_VERTICES) - 1) / 50) * 0.5
        raise ValueError(f"Za duża siatka: {w} × {h} = {w * h / 1e6:.1f} mln punktów, najwięcej {MAX_VERTICES / 1e6:.1f} mln "
                         f"(około 4097 × 4097). Przy tym rozmiarze ustaw odstęp siatki co najmniej {least:g} m "
                         "albo zmniejsz mapę.")


def export_estimate(w, h, chunk=None, texture=TEXTURE):
    """(pieces, bytes) the terrain's export makes for a grid of w x h vertices: what players download"""
    if chunk is None:
        chunk, texture = chunk_for(w, h, texture)
    total, pieces = 0, 0
    for cy in range(math.ceil((h - 1) / chunk)):
        ch = min(chunk, h - 1 - cy * chunk)
        for cx in range(math.ceil((w - 1) / chunk)):
            cw = min(chunk, w - 1 - cx * chunk)
            vertices, triangles = (cw + 1) * (ch + 1), cw * ch * 2
            index = 2 if vertices < 65536 else 4
            # positions, normals and texture places; the triangles; the glTF's text; the picture (PNG, about 0.64 B a pixel)
            total += vertices * 32 + triangles * 3 * index + 1400 + int(texture * texture * 0.64)
            pieces += 1
    return pieces, total


def megabytes(n):
    if n >= 1 << 30:
        return f"{n / (1 << 30):.2f} GB"
    return f"{n / 1048576:.0f} MB" if n >= 10 * 1048576 else f"{n / 1048576:.1f} MB"


def export_minutes(w, h):
    """about how long the export takes on an ordinary computer (98 s for 2049 x 2049, measured)"""
    return w * h * 23e-6 / 60


def duration(minutes):
    """a time for people: około 40 s, około 7 min"""
    return f"około {max(1, round(minutes * 60))} s" if minutes < 1 else f"około {round(minutes)} min"


# ---------------------------------------------------------------- terrain
class Terrain:
    """Heights on a regular grid of vertices: w x h, `cell` cm apart, vertex (0, 0) at world (x0, y0).
    paint: four weights (0..255, adding up to 255) a vertex, of GROUNDS. flags: of a scanned game map (read only)."""

    def __init__(self, w, h, cell, x0, y0, heights=None, paint=None, flags=None, readonly=False):
        self.w, self.h, self.cell, self.x0, self.y0 = int(w), int(h), float(cell), float(x0), float(y0)
        n = self.w * self.h
        self.heights = heights if heights is not None else array("f", bytes(4 * n))
        if len(self.heights) != n:
            raise ValueError("heights of the wrong size")
        if paint is None:
            paint = bytearray(4 * n)
            paint[0::4] = b"\xff" * n
        self.paint = paint
        self.flags = flags
        self.readonly = readonly

    # ---- places
    @property
    def width_cm(self):
        return (self.w - 1) * self.cell

    @property
    def height_cm(self):
        return (self.h - 1) * self.cell

    def to_cell(self, x, y):
        return (x - self.x0) / self.cell, (y - self.y0) / self.cell

    def to_world(self, ix, iy):
        return self.x0 + ix * self.cell, self.y0 + iy * self.cell

    def inside(self, x, y):
        fx, fy = self.to_cell(x, y)
        return 0 <= fx <= self.w - 1 and 0 <= fy <= self.h - 1

    def has_ground(self, i):
        return not (self.flags and not self.flags[i] & 1)

    def height_at(self, x, y):
        """bilinear; None outside or where a scanned map has no ground"""
        fx, fy = self.to_cell(x, y)
        if not (0 <= fx <= self.w - 1 and 0 <= fy <= self.h - 1):
            return None
        ix, iy = min(int(fx), self.w - 2), min(int(fy), self.h - 2)
        tx, ty = fx - ix, fy - iy
        i = iy * self.w + ix
        idx = (i, i + 1, i + self.w, i + self.w + 1)
        if self.flags and not all(self.flags[j] & 1 for j in idx):
            j = idx[(1 if tx > 0.5 else 0) + (2 if ty > 0.5 else 0)]
            return self.heights[j] if self.flags[j] & 1 else None
        hs = self.heights
        a = hs[idx[0]] + (hs[idx[1]] - hs[idx[0]]) * tx
        b = hs[idx[2]] + (hs[idx[3]] - hs[idx[2]]) * tx
        return a + (b - a) * ty

    def slope_at(self, x, y):
        """degrees"""
        d = self.cell
        hs = [self.height_at(x + dx, y + dy) for dx, dy in ((-d, 0), (d, 0), (0, -d), (0, d))]
        if None in hs:
            return None
        gx, gy = (hs[1] - hs[0]) / (2 * d), (hs[3] - hs[2]) / (2 * d)
        return math.degrees(math.atan(math.hypot(gx, gy)))

    def range(self):
        values = [h for i, h in enumerate(self.heights) if self.has_ground(i)] if self.flags else self.heights
        return (min(values), max(values)) if len(values) else (0.0, 0.0)

    def copy_state(self):
        return array("f", self.heights), bytearray(self.paint)

    def set_state(self, state):
        self.heights, self.paint = array("f", state[0]), bytearray(state[1])

    # ---- making
    @classmethod
    def flat(cls, size_x_m, size_y_m, cell_cm=200.0, height=0.0):
        w, h = int(round(size_x_m * 100 / cell_cm)) + 1, int(round(size_y_m * 100 / cell_cm)) + 1
        check_size(w, h, cell_cm)
        t = cls(w, h, cell_cm, -(w - 1) * cell_cm / 2, -(h - 1) * cell_cm / 2)
        if height:
            t.heights = array("f", [float(height)]) * (w * h)
        return t

    def generate_hills(self, amplitude_cm=4000.0, feature_m=300.0, seed=1, base=0.0):
        """fBm hills over the whole map, the edges brought down a little to make an island-like valley"""
        scale = self.cell / (feature_m * 100.0)
        hs = self.heights
        for iy in range(self.h):
            ey = min(iy, self.h - 1 - iy) / max(1, self.h / 8)
            row = iy * self.w
            for ix in range(self.w):
                ex = min(ix, self.w - 1 - ix) / max(1, self.w / 8)
                edge = min(1.0, ex, ey)
                v = fbm(ix * scale, iy * scale, seed)
                hs[row + ix] = base + (v - 0.35) * amplitude_cm * (0.4 + 0.6 * edge)

    @classmethod
    def from_grid(cls, path):
        """a scanned game map (gamedata/grid_<map>.bin or <server>/data/terrain/<map>.bin): read only"""
        with open(path, "rb") as f:
            head = json.loads(f.readline())
            w, h = head["width"], head["height"]
            raw = array("h")
            raw.frombytes(f.read(2 * w * h))
            flags = bytearray(f.read(w * h))
        if len(raw) != w * h or len(flags) != w * h:
            raise ValueError("a grid file cut short")
        if struct.pack("=h", 1) != struct.pack("<h", 1):
            raw.byteswap()
        heights = array("f", raw)
        t = cls(w, h, head["step"], head["x0"], head["y0"], heights, flags=flags, readonly=True)
        t.game_map = head.get("map")
        return t

    def unlocked_copy(self):
        """the scanned terrain as a map of its own (to be edited; the game's world is then hidden)"""
        heights = array("f", self.heights)
        lo = min((hv for i, hv in enumerate(heights) if self.has_ground(i)), default=0.0)
        for i in range(len(heights)):
            if not self.has_ground(i):
                heights[i] = lo - 500.0
        t = Terrain(self.w, self.h, self.cell, self.x0, self.y0, heights)
        for i in range(self.w * self.h):
            f = self.flags[i] if self.flags else 1
            if f & 8:
                t.paint[4 * i:4 * i + 4] = b"\x00\xff\x00\x00"
            elif f & 4:
                t.paint[4 * i:4 * i + 4] = b"\x00\x00\xff\x00"
        return t

    @classmethod
    def from_png(cls, path, cell_cm, low_cm, high_cm):
        w, h, channels, depth, samples = pngio.read(path)
        check_size(w, h, cell_cm)
        top = 65535.0 if depth == 16 else 255.0
        heights = array("f", bytes(4 * w * h))
        for y in range(h):
            # a picture's first row is the north (top): the map's largest y
            src = (h - 1 - y) * w * channels
            row = y * w
            for x in range(w):
                heights[row + x] = low_cm + (high_cm - low_cm) * samples[src + x * channels] / top
        return cls(w, h, cell_cm, -(w - 1) * cell_cm / 2, -(h - 1) * cell_cm / 2, heights)

    def to_png16(self, path):
        lo, hi = self.range()
        span = max(1.0, hi - lo)
        out = array("H", bytes(2 * self.w * self.h))
        for y in range(self.h):
            src = (self.h - 1 - y) * self.w
            for x in range(self.w):
                out[y * self.w + x] = max(0, min(65535, int(round((self.heights[src + x] - lo) / span * 65535))))
        pngio.write(path, self.w, self.h, out, channels=1, depth=16)
        return lo, hi

    # ---- brushes; each returns the touched rectangle of vertices (ix0, iy0, ix1, iy1) or None
    def _window(self, x, y, radius):
        fx, fy = self.to_cell(x, y)
        r = radius / self.cell
        ix0, iy0 = max(0, int(math.floor(fx - r))), max(0, int(math.floor(fy - r)))
        ix1, iy1 = min(self.w - 1, int(math.ceil(fx + r))), min(self.h - 1, int(math.ceil(fy + r)))
        if ix0 > ix1 or iy0 > iy1:
            return None
        return fx, fy, r, ix0, iy0, ix1, iy1

    @staticmethod
    def falloff(d, r, hardness=0.0):
        if d >= r:
            return 0.0
        t = d / r
        if t <= hardness:
            return 1.0
        t = (t - hardness) / max(1e-6, 1.0 - hardness)
        return 0.5 * (1.0 + math.cos(math.pi * t))

    def sculpt(self, mode, x, y, radius, strength, target=0.0, hardness=0.0, seed=7):
        """mode: raise, lower (strength: cm a dab), smooth, flatten (strength 0..1), noise (cm)"""
        if self.readonly:
            return None
        win = self._window(x, y, radius)
        if not win:
            return None
        fx, fy, r, ix0, iy0, ix1, iy1 = win
        hs, w = self.heights, self.w
        if mode == "smooth":
            before = array("f", hs)
        for iy in range(iy0, iy1 + 1):
            for ix in range(ix0, ix1 + 1):
                k = self.falloff(math.hypot(ix - fx, iy - fy), r, hardness)
                if k <= 0:
                    continue
                i = iy * w + ix
                if mode == "raise":
                    hs[i] += strength * k
                elif mode == "lower":
                    hs[i] -= strength * k
                elif mode == "flatten":
                    hs[i] += (target - hs[i]) * min(1.0, strength) * k
                elif mode == "smooth":
                    total, n = 0.0, 0
                    for jy in (iy - 1, iy, iy + 1):
                        if 0 <= jy < self.h:
                            for jx in (ix - 1, ix, ix + 1):
                                if 0 <= jx < w:
                                    total += before[jy * w + jx]
                                    n += 1
                    hs[i] += (total / n - hs[i]) * min(1.0, strength) * k
                elif mode == "noise":
                    hs[i] += (value_noise(ix * 0.35, iy * 0.35, seed) - 0.5) * 2 * strength * k
        return ix0, iy0, ix1, iy1

    def paint_ground(self, layer, x, y, radius, strength, hardness=0.0):
        """strength 0..1 a dab"""
        if self.readonly:
            return None
        win = self._window(x, y, radius)
        if not win:
            return None
        fx, fy, r, ix0, iy0, ix1, iy1 = win
        p = self.paint
        for iy in range(iy0, iy1 + 1):
            for ix in range(ix0, ix1 + 1):
                k = self.falloff(math.hypot(ix - fx, iy - fy), r, hardness) * min(1.0, strength)
                if k <= 0:
                    continue
                at = 4 * (iy * self.w + ix)
                weights = [p[at + j] * (1 - k) for j in range(4)]
                weights[layer] += 255 * k
                total = sum(weights) or 1.0
                ints = [int(round(v * 255 / total)) for v in weights]
                ints[layer] += 255 - sum(ints)
                p[at:at + 4] = bytes(max(0, min(255, v)) for v in ints)
        return ix0, iy0, ix1, iy1

    def flatten_rect(self, x, y, hx, hy, yaw, height, margin=300.0):
        """levels a turned rectangle (a building's ground) to `height`, blending out over `margin`"""
        if self.readonly:
            return None
        reach = math.hypot(hx, hy) + margin
        win = self._window(x, y, reach)
        if not win:
            return None
        _, _, _, ix0, iy0, ix1, iy1 = win
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        for iy in range(iy0, iy1 + 1):
            for ix in range(ix0, ix1 + 1):
                wx, wy = self.to_world(ix, iy)
                a, b = (wx - x) * c + (wy - y) * s, -(wx - x) * s + (wy - y) * c
                out = math.hypot(max(0.0, abs(a) - hx), max(0.0, abs(b) - hy))
                k = 1.0 if out <= 0 else self.falloff(out, margin)
                if k > 0:
                    i = iy * self.w + ix
                    self.heights[i] += (height - self.heights[i]) * k
        return ix0, iy0, ix1, iy1


# ---------------------------------------------------------------- catalogs of the game
class Catalog:
    """What the map can hold of the game: buildings (with their half sizes where known), furniture, the game's
    gatherable things of a map (trees, plants, stones) with their places. Read from the repository's gamedata/ (the
    owner's export) and from a server's data/ folder (made by tools/make_items.py); neither is needed to start."""

    def __init__(self):
        self.buildings = {}   # row -> {"name", "half": (hx, hy) or None}
        self.furniture = {}   # row -> {"name", "group"}
        self.layers = {}      # layer -> {"label", "use"}
        self.things = {}      # map -> list of (layer, x, y, z)
        self.sources = []

    @staticmethod
    def repo_root():
        return os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))

    def _json(self, path):
        try:
            with open(path, encoding="utf-8") as f:
                return json.load(f)
        except (OSError, ValueError):
            return None

    def load(self, server=None):
        root = self.repo_root()
        gamedata = os.path.join(root, "gamedata")
        names = {}
        for lua in (os.path.join(root, "server", "resources", "rp_building", "names.lua"),
                    os.path.join(server or "", "resources", "rp_building", "names.lua")):
            if os.path.isfile(lua):
                with open(lua, encoding="utf-8") as f:
                    text = f.read()
                block = text[text.find("NAMES"):text.find("}", text.find("NAMES"))]
                names.update(dict(re.findall(r'(\w+)\s*=\s*"([^"]*)"', block)))
        table = self._json(os.path.join(gamedata, "DT_ListOfBuildings.json"))
        if isinstance(table, dict):
            self.sources.append("gamedata/DT_ListOfBuildings.json")
            for row in table:
                self.buildings[row] = {"name": names.get(row, row), "half": None}
        table = self._json(os.path.join(gamedata, "DT_ListOfFurniture.json"))
        fnames = self._json(os.path.join(gamedata, "furniture_names.json")) or {}
        if isinstance(table, dict):
            self.sources.append("gamedata/DT_ListOfFurniture.json")
            for row in table:
                if row != "Empty":
                    self.furniture[row] = {"name": fnames.get(row) or row, "group": "Gra"}
        if server:
            data = self._json(os.path.join(server, "data", "rp_building", "buildings.json"))
            if isinstance(data, dict):
                self.sources.append("data/rp_building/buildings.json")
                for b in data.get("buildings", []):
                    half = b.get("half")
                    self.buildings[b["row"]] = {"name": names.get(b["row"], b["row"]),
                                                "half": tuple(half) if half else None}
            data = self._json(os.path.join(server, "data", "rp_furniture", "furniture.json"))
            if isinstance(data, dict):
                self.sources.append("data/rp_furniture/furniture.json")
                for p in data.get("furniture", []):
                    self.furniture[p["row"]] = {"name": p.get("name") or p["row"], "group": p.get("group", "")}
        for row in ("House1", "Well", "Barn"):
            self.buildings.setdefault(row, {"name": names.get(row, row), "half": None})
        for row in ("SimpleChest", "Lantern", "WoodenBench"):
            self.furniture.setdefault(row, {"name": row, "group": ""})
        self.server = server

    def things_of(self, game_map):
        """the game's gatherable things of a map: [(layer, x, y, z)], from gamedata/world_<map>.json or the server's
        data/rp_gathering/<map>/"""
        if game_map in self.things:
            return self.things[game_map]
        found = []
        world = self._json(os.path.join(self.repo_root(), "gamedata", f"world_{game_map}.json"))
        if isinstance(world, dict):
            for layer in world.get("layers", []):
                self.layers[layer["layer"]] = {"label": layer.get("label") or layer["layer"], "use": layer.get("use")}
            for layer, places in world.get("objects", {}).items():
                found.extend((layer, p[0], p[1], p[2]) for p in places)
        elif self.server:
            folder = os.path.join(self.server, "data", "rp_gathering", game_map)
            layers = self._json(os.path.join(folder, "layers.json"))
            if isinstance(layers, dict) and os.path.isdir(folder):
                numbered = {}
                for n, layer in enumerate(layers.get("layers", [])):
                    numbered[str(n)] = layer["layer"]
                    self.layers[layer["layer"]] = {"label": layer.get("label") or layer["layer"], "use": layer.get("use")}
                for name in os.listdir(folder):
                    if name.startswith("cell_"):
                        cell = self._json(os.path.join(folder, name)) or {}
                        for number, flat in cell.get("objects", {}).items():
                            layer = numbered.get(number)
                            for i in range(0, len(flat) - 2, 3):
                                found.append((layer, flat[i], flat[i + 1], flat[i + 2]))
        self.things[game_map] = found
        return found

    def grid_path(self, game_map):
        for path in (os.path.join(self.repo_root(), "gamedata", f"grid_{game_map}.bin"),
                     os.path.join(self.server or "", "data", "terrain", f"{game_map}.bin")):
            if os.path.isfile(path):
                return path
        return None


# ---------------------------------------------------------------- the map
def new_object(kind, x, y, z=None, layer="base", **fields):
    obj = {"type": kind, "layer": layer, "x": float(x), "y": float(y)}
    if z is not None:
        obj["z"] = float(z)
    obj.update(copy.deepcopy(TYPES[kind]["fields"]))
    obj.update(fields)
    return obj


class MapDoc:
    """A map: the game map the server runs (valley, oxbow, backwood), and either that map's own terrain (mode "game":
    only objects on it) or a terrain of its own (mode "custom": the game's world is hidden and this one is shown)."""

    def __init__(self, name="nowa", game_map="valley", mode="custom", terrain=None):
        self.name = name
        self.game_map = game_map
        self.mode = mode
        self.terrain = terrain
        self.water = None  # the level of the water (cm) over the whole map, or None
        self.layers = [{"id": "base", "name": "Podstawa", "visible": True, "locked": False, "server": True}]
        self.objects = []
        self.next_id = 1
        self.models = {}  # a model's file name (as objects name it) -> its path on this computer
        self.path = None
        self.dirty = False

    # ---- objects
    def add(self, obj):
        obj = dict(obj)
        obj["id"] = self.next_id
        self.next_id += 1
        if obj.get("layer") not in {l["id"] for l in self.layers}:
            obj["layer"] = self.layers[0]["id"]
        self.objects.append(obj)
        self.dirty = True
        return obj

    def find(self, oid):
        for obj in self.objects:
            if obj["id"] == oid:
                return obj
        return None

    def remove(self, oids):
        gone = set(oids)
        self.objects = [o for o in self.objects if o["id"] not in gone]
        self.dirty = True

    def layer(self, lid):
        for layer in self.layers:
            if layer["id"] == lid:
                return layer
        return None

    def ground(self, x, y):
        return self.terrain.height_at(x, y) if self.terrain else None

    def snapshot(self):
        return {"objects": copy.deepcopy(self.objects), "layers": copy.deepcopy(self.layers), "next": self.next_id,
                "water": self.water}

    def restore(self, snap):
        self.objects = copy.deepcopy(snap["objects"])
        self.layers = copy.deepcopy(snap["layers"])
        self.next_id = snap["next"]
        self.water = snap["water"]

    # ---- the file
    def meta(self):
        t = self.terrain
        return {"format": 2, "name": self.name, "map": self.game_map, "mode": self.mode, "water": self.water,
                "terrain": None if not t else {"width": t.w, "height": t.h, "cell": t.cell, "x0": t.x0, "y0": t.y0},
                "layers": self.layers, "objects": self.objects, "next": self.next_id,
                "models": {k: os.path.basename(v) for k, v in self.models.items()}}

    def save(self, path):
        """one file (.mdmap, a zip): map.json, and for a terrain of its own heights.bin (float32) and paint.bin"""
        tmp = path + ".new"
        with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("map.json", json.dumps(self.meta(), ensure_ascii=False, indent=1))
            if self.terrain and self.mode == "custom":
                heights = array("f", self.terrain.heights)
                if struct.pack("=f", 1) != struct.pack("<f", 1):
                    heights.byteswap()
                z.writestr("heights.bin", heights.tobytes())
                z.writestr("paint.bin", bytes(self.terrain.paint))
            for name, src in self.models.items():
                if os.path.isfile(src):
                    z.write(src, "models/" + name)
        os.replace(tmp, path)
        self.path = path
        self.dirty = False

    @classmethod
    def load(cls, path, catalog=None):
        with zipfile.ZipFile(path) as z:
            meta = json.loads(z.read("map.json").decode("utf-8"))
            if meta.get("format") != 2:
                raise ValueError("not a map of this editor (format 2)")
            doc = cls(meta.get("name", "mapa"), meta.get("map", "valley"), meta.get("mode", "custom"))
            info = meta.get("terrain")
            if doc.mode == "custom" and info:
                heights = array("f")
                heights.frombytes(z.read("heights.bin"))
                if struct.pack("=f", 1) != struct.pack("<f", 1):
                    heights.byteswap()
                doc.terrain = Terrain(info["width"], info["height"], info["cell"], info["x0"], info["y0"], heights,
                                      bytearray(z.read("paint.bin")))
            elif doc.mode == "game" and catalog:
                grid = catalog.grid_path(doc.game_map)
                doc.terrain = Terrain.from_grid(grid) if grid else None
            # the models inside the project go beside it, where they can be read
            folder = os.path.splitext(path)[0] + "_modele"
            for name in z.namelist():
                if name.startswith("models/") and not name.endswith("/"):
                    os.makedirs(folder, exist_ok=True)
                    target = os.path.join(folder, os.path.basename(name))
                    with open(target, "wb") as f:
                        f.write(z.read(name))
                    doc.models[os.path.basename(name)] = target
        doc.water = meta.get("water")
        doc.layers = meta.get("layers") or doc.layers
        doc.objects = meta.get("objects") or []
        doc.next_id = max([meta.get("next", 1)] + [o.get("id", 0) + 1 for o in doc.objects])
        doc.path = path
        return doc

    # ---- what the server reads (data/rp_mapa/<map>.json)
    def server_file(self, terrain_resource=None):
        out = []
        for obj in self.objects:
            o = {k: v for k, v in obj.items()}
            if o.get("z") is None and self.terrain:
                z = self.ground(o["x"], o["y"])
                if z is not None:
                    o["z"] = round(z, 1)
            for k in ("x", "y", "z", "yaw", "pitch", "roll", "hx", "hy", "radius", "range"):
                if isinstance(o.get(k), float):
                    o[k] = round(o[k], 2)
            out.append(o)
        data = {"format": 1, "map": self.game_map, "name": self.name,
                "layers": [{"id": l["id"], "name": l["name"], "server": l.get("server", True)} for l in self.layers],
                "objects": out}
        if self.mode == "custom" and terrain_resource:
            data["terrain"] = {"resource": terrain_resource, "hideGameWorld": True}
        return data

    # ---- what the map is, in lines for people (the window's "Informacje o mapie" and map_editor.py --info)
    def describe(self):
        t = self.terrain
        lines = [f"Mapa: {self.name}; serwer na mapie gry {self.game_map}; "
                 + ("teren własny" if self.mode == "custom" else "teren mapy gry (tylko obiekty)")]
        if t:
            lines.append(f"Rozmiar: {t.width_cm / 100:.0f} × {t.height_cm / 100:.0f} m, odstęp siatki {t.cell / 100:g} m, "
                         f"{t.w} × {t.h} = {t.w * t.h / 1e6:.2f} mln punktów (najwięcej {MAX_VERTICES / 1e6:.1f} mln)")
            lo, hi = t.range()
            lines.append(f"Wysokości: {lo / 100:.1f} … {hi / 100:.1f} m" +
                         (f"; woda na {self.water / 100:.1f} m" if self.water is not None else ""))
            lines.append(f"Środek: x {t.x0 + t.width_cm / 2:.0f}, y {t.y0 + t.height_cm / 2:.0f} cm; "
                         f"rogi od ({t.x0:.0f}, {t.y0:.0f}) do ({t.x0 + t.width_cm:.0f}, {t.y0 + t.height_cm:.0f}) cm")
            if self.mode == "custom":
                pieces, size = export_estimate(t.w, t.h)
                lines.append(f"Eksport: {pieces} kawałków terenu, około {megabytes(size)} do pobrania przez graczy "
                             f"(najwięcej {megabytes(RESOURCE_LIMIT)} razem z innymi plikami serwera), "
                             f"potrwa {duration(export_minutes(t.w, t.h))}")
        kinds = {}
        for o in self.objects:
            kinds[o["type"]] = kinds.get(o["type"], 0) + 1
        lines.append(f"Obiekty: {len(self.objects)}" + (" (" + ", ".join(
            f"{TYPES.get(k, {'name': k})['name'].lower()} {n}" for k, n in sorted(kinds.items())) + ")" if kinds else "")
                     + f"; warstwy: {len(self.layers)}; własne modele: {len(self.models)}")
        return lines

    # ---- checks before export: a list of (object id or None, text)
    def problems(self, catalog=None):
        found = []
        t = self.terrain
        if t and self.mode == "custom":
            lo, hi = t.range()
            if lo < -GRID_LIMIT or hi > GRID_LIMIT:
                found.append((None, f"Teren sięga od {lo / 100:.0f} do {hi / 100:.0f} m: siatka serwera mieści wysokości "
                                    f"od -327 do 327 m, a reszta zostanie w niej ucięta (gracz zobaczy teren dobrze). "
                                    "Obniż teren albo przesuń całość w dół."))
            pieces, size = export_estimate(t.w, t.h)
            if size > RESOURCE_LIMIT:
                found.append((None, f"Eksport będzie miał około {megabytes(size)} ({pieces} kawałków): serwer przyjmie "
                                    f"najwyżej {megabytes(RESOURCE_LIMIT)}. Zmniejsz mapę albo ustaw większy odstęp siatki."))
        spawns = [o for o in self.objects if o["type"] == "spawn"]
        if len(spawns) > 1:
            found.append((spawns[1]["id"], "Więcej niż jeden start: liczy się pierwszy."))
        if self.mode == "custom" and not spawns:
            found.append((None, "Mapa własna bez startu: postacie zaczną w miejscu startu mapy gry."))
        for o in self.objects:
            kind = o["type"]
            if kind not in TYPES:
                found.append((o["id"], f"Nieznany rodzaj obiektu: {kind}."))
                continue
            if t and not t.inside(o["x"], o["y"]):
                found.append((o["id"], f"{TYPES[kind]['name']} poza mapą."))
                continue
            if t and kind in ("building", "furniture", "spawn", "model", "marker"):
                ground = t.height_at(o["x"], o["y"])
                slope = t.slope_at(o["x"], o["y"])
                if ground is None:
                    found.append((o["id"], f"{TYPES[kind]['name']}: w tym miejscu nie ma gruntu."))
                elif slope is not None and slope > 30 and kind in ("building", "spawn"):
                    found.append((o["id"], f"{TYPES[kind]['name']}: stromo ({slope:.0f}°)."))
                if ground is not None and self.water is not None and ground < self.water and kind != "model":
                    found.append((o["id"], f"{TYPES[kind]['name']}: pod wodą."))
            if kind == "building" and catalog and o.get("row") not in catalog.buildings:
                found.append((o["id"], f"Budynek {o.get('row')} nieznany w katalogu gry."))
            if kind == "furniture" and catalog and o.get("row") not in catalog.furniture:
                found.append((o["id"], f"Mebel {o.get('row')} nieznany w katalogu gry."))
            if kind == "model" and o.get("file") not in self.models:
                found.append((o["id"], f"Model {o.get('file') or '(brak)'} nie jest dodany do mapy."))
            if kind in ("place", "marker") and len((o.get("name") or o.get("label") or "").encode()) > 64:
                found.append((o["id"], "Nazwa dłuższa niż 64 bajty."))
            if kind in ("model", "remove", "clear") and self.mode == "custom" and kind != "model":
                found.append((o["id"], "Na mapie własnej nie ma rzeczy gry do usuwania."))
        buildings = [o for o in self.objects if o["type"] == "building"]
        for i, a in enumerate(buildings):
            for b in buildings[i + 1:]:
                if math.hypot(a["x"] - b["x"], a["y"] - b["y"]) < (min(a["hx"], a["hy"]) + min(b["hx"], b["hy"])):
                    found.append((b["id"], f"Budynek nachodzi na budynek {a['id']}."))
        if len(self.objects) > 4000:
            found.append((None, "Więcej niż 4000 obiektów: serwer wczyta pierwsze 4000."))
        return found
