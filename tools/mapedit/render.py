"""The map seen from above, as pixels: the terrain shaded by its slopes, coloured by what is painted on it (a map of its
own) or by height and the scan's flags (a game map), water, contour lines; and, for pictures made without the window
(map_editor.py --render), the objects drawn on top. One pixel a vertex; row 0 is the map's north (largest y)."""
import math

from .model import GROUNDS, TYPES

LIGHT = (-0.5, 0.5, 0.707)  # from the north-west, as maps are drawn
WATER = (40, 82, 120)
TYPE_COLOURS = {"building": (230, 200, 120), "furniture": (240, 150, 70), "model": (200, 120, 230),
                "clear": (230, 70, 60), "remove": (230, 70, 60), "spawn": (80, 220, 255), "place": (255, 255, 255),
                "protect": (255, 90, 160), "marker": (255, 230, 60)}


def _height_colour(t):
    """a game map's terrain by height: green lowlands, brown hills, grey tops"""
    stops = ((0.0, (70, 110, 60)), (0.35, (100, 130, 70)), (0.65, (140, 125, 90)), (1.0, (175, 172, 165)))
    for (a, ca), (b, cb) in zip(stops, stops[1:]):
        if t <= b:
            k = (t - a) / (b - a)
            return tuple(ca[i] + (cb[i] - ca[i]) * k for i in range(3))
    return stops[-1][1]


def terrain_rgb(doc, ix0=0, iy0=0, ix1=None, iy1=None, contours=True, things=None, xs=None, ys=None):
    """-> (width, height, bytes RGB) of the vertices ix0..ix1, iy0..iy1 (inclusive), or of the columns xs and rows ys
    (each rising), north up"""
    t = doc.terrain
    ix1 = t.w - 1 if ix1 is None else ix1
    iy1 = t.h - 1 if iy1 is None else iy1
    w, hs, flags, paint = t.w, t.heights, t.flags, t.paint
    lo, hi = getattr(doc, "_range", None) or t.range()
    span = max(1.0, hi - lo)
    cell2 = 2.0 * t.cell
    lx, ly, lz = LIGHT
    step = 500.0 if span < 6000 else 1000.0  # contour lines every 5 m, or 10 m on a high map
    water = doc.water
    cols = [c for _, c in GROUNDS]
    custom = flags is None
    xs = range(ix0, ix1 + 1) if xs is None else xs
    ys = range(iy0, iy1 + 1) if ys is None else ys
    out_w, out_h = len(xs), len(ys)
    out = bytearray(3 * out_w * out_h)
    o = 0
    for iy in reversed(ys):
        up, down = min(t.h - 1, iy + 1), max(0, iy - 1)
        for ix in xs:
            i = iy * w + ix
            if flags is not None and not flags[i] & 1:
                out[o:o + 3] = b"\x10\x10\x14"
                o += 3
                continue
            z = hs[i]
            left, right = hs[iy * w + max(0, ix - 1)], hs[iy * w + min(w - 1, ix + 1)]
            dx = (right - left) / cell2 * 2.0
            dy = (hs[up * w + ix] - hs[down * w + ix]) / cell2 * 2.0
            n = math.sqrt(dx * dx + dy * dy + 1.0)
            shade = 0.35 + 0.85 * max(0.0, (-dx * lx - dy * ly + lz) / n)
            if custom:
                p = 4 * i
                a, b, c, d = paint[p], paint[p + 1], paint[p + 2], paint[p + 3]
                r = (a * cols[0][0] + b * cols[1][0] + c * cols[2][0] + d * cols[3][0]) / 255
                g = (a * cols[0][1] + b * cols[1][1] + c * cols[2][1] + d * cols[3][1]) / 255
                bl = (a * cols[0][2] + b * cols[1][2] + c * cols[2][2] + d * cols[3][2]) / 255
            else:
                r, g, bl = _height_colour((z - lo) / span)
                f = flags[i]
                if f & 8:
                    r, g, bl = 150, 128, 92
                elif f & 2:
                    r, g, bl = r * 0.55, g * 0.75, bl * 0.5
            r, g, bl = r * shade, g * shade, bl * shade
            if water is not None and z < water:
                k = min(1.0, 0.45 + (water - z) / 600.0)
                r, g, bl = r + (WATER[0] - r) * k, g + (WATER[1] - g) * k, bl + (WATER[2] - bl) * k
            if contours and int((z - lo) // step) != int((left - lo) // step) or \
                    contours and int((z - lo) // step) != int((hs[down * w + ix] - lo) // step):
                r, g, bl = r * 0.72, g * 0.72, bl * 0.72
            out[o] = 255 if r > 255 else int(r)
            out[o + 1] = 255 if g > 255 else int(g)
            out[o + 2] = 255 if bl > 255 else int(bl)
            o += 3
    return out_w, out_h, out


# ---- drawing into a picture (for --render)
def _put(img, w, h, x, y, colour):
    if 0 <= x < w and 0 <= y < h:
        o = 3 * (y * w + x)
        img[o:o + 3] = bytes(colour)


def _line(img, w, h, x0, y0, x1, y1, colour):
    n = int(max(abs(x1 - x0), abs(y1 - y0))) + 1
    for k in range(n + 1):
        t = k / n
        _put(img, w, h, int(round(x0 + (x1 - x0) * t)), int(round(y0 + (y1 - y0) * t)), colour)


def draw_objects(doc, img, w, h, scale=1):
    """the objects as outlines on a picture of the whole map (terrain_rgb of all of it, scaled by `scale`)"""
    t = doc.terrain

    def px(x, y):
        fx, fy = t.to_cell(x, y)
        return fx * scale, (t.h - 1 - fy) * scale

    for obj in doc.objects:
        colour = TYPE_COLOURS.get(obj["type"], (255, 255, 255))
        cx, cy = px(obj["x"], obj["y"])
        if "hx" in obj and "hy" in obj:
            c, s = math.cos(math.radians(obj.get("yaw", 0))), math.sin(math.radians(obj.get("yaw", 0)))
            pts = []
            for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                x = obj["x"] + a * obj["hx"] * c - b * obj["hy"] * s
                y = obj["y"] + a * obj["hx"] * s + b * obj["hy"] * c
                pts.append(px(x, y))
            for k in range(4):
                _line(img, w, h, *pts[k], *pts[(k + 1) % 4], colour)
        elif "radius" in obj:
            r = obj["radius"] / t.cell * scale
            for k in range(64):
                a0, a1 = 2 * math.pi * k / 64, 2 * math.pi * (k + 1) / 64
                _line(img, w, h, cx + r * math.cos(a0), cy + r * math.sin(a0), cx + r * math.cos(a1),
                      cy + r * math.sin(a1), colour)
        else:
            for dx in range(-2, 3):
                for dy in range(-2, 3):
                    _put(img, w, h, int(cx) + dx, int(cy) + dy, colour)
        if "yaw" in obj and obj["type"] in ("spawn", "furniture", "model", "building"):
            yaw = math.radians(obj["yaw"])
            _line(img, w, h, cx, cy, cx + 6 * math.cos(yaw), cy - 6 * math.sin(yaw), (255, 255, 255))


def type_name(kind):
    return TYPES.get(kind, {}).get("name", kind)
