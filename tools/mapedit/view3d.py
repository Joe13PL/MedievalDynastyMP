"""The map in three dimensions (F3): a second window onto the editor's map, with its tools. Windows' own OpenGL through
ctypes, nothing to install; on a computer without it the editor shows its plain preview instead. The camera, the
picking and the meshes are plain Python, so map_editor.py --selftest checks them without a window."""
import ctypes
import math
import sys
import time
import tkinter as tk
from array import array
from tkinter import ttk

from . import render

CHUNK = 64            # quads along a side of one piece of the mesh
TRIANGLES = 2000000   # the whole map at most: a bigger one is drawn from every second, third... vertex
FOV = 55.0            # degrees, from top to bottom
THINGS_FROM = 60000.0  # cm: the game's trees and stones show when the camera is nearer than this (else they hide the ground)
CELL = 5000.0          # cm: they are kept by squares of this side
HEIGHTS = {"building": 450.0, "furniture": 90.0, "spawn": 250.0, "marker": 300.0}


# ---------------------------------------------------------------- the camera
class Camera:
    """looks at (x, y, z) from `dist` cm away; yaw in degrees from the east towards the north, pitch downwards"""

    def __init__(self, x=0.0, y=0.0, z=0.0, yaw=90.0, pitch=45.0, dist=10000.0):
        self.x, self.y, self.z, self.yaw, self.pitch, self.dist = x, y, z, yaw, pitch, dist

    def basis(self):
        """-> forward, right, up (unit vectors)"""
        yw, p = math.radians(self.yaw), math.radians(self.pitch)
        cy, sy, cp, sp = math.cos(yw), math.sin(yw), math.cos(p), math.sin(p)
        return (cp * cy, cp * sy, -sp), (sy, -cy, 0.0), (sp * cy, sp * sy, cp)

    def eye(self):
        d = self.basis()[0]
        return self.x - d[0] * self.dist, self.y - d[1] * self.dist, self.z - d[2] * self.dist

    def ray(self, px, py, w, h):
        """the direction from the eye through a pixel of a w x h picture (not of length 1)"""
        d, r, u = self.basis()
        t = math.tan(math.radians(FOV) / 2)
        nx, ny = (2.0 * px / w - 1.0) * t * w / h, (1.0 - 2.0 * py / h) * t
        return tuple(d[i] + r[i] * nx + u[i] * ny for i in range(3))

    def project(self, x, y, z, w, h):
        """-> the pixel of a place, or None when it is behind the eye"""
        d, r, u = self.basis()
        e = self.eye()
        v = (x - e[0], y - e[1], z - e[2])
        depth = sum(v[i] * d[i] for i in range(3))
        if depth <= 1.0:
            return None
        t = math.tan(math.radians(FOV) / 2)
        nx = sum(v[i] * r[i] for i in range(3)) / depth / (t * w / h)
        ny = sum(v[i] * u[i] for i in range(3)) / depth / t
        return (nx + 1.0) * w / 2, (1.0 - ny) * h / 2

    def matrix(self):
        """the view matrix as OpenGL takes it (by columns)"""
        d, r, u = self.basis()
        e = self.eye()
        dot = lambda a: a[0] * e[0] + a[1] * e[1] + a[2] * e[2]
        return [r[0], u[0], -d[0], 0.0, r[1], u[1], -d[1], 0.0, r[2], u[2], -d[2], 0.0,
                -dot(r), -dot(u), dot(d), 1.0]

    def move(self, ahead, side):
        """over the ground, in the direction looked at"""
        yw = math.radians(self.yaw)
        self.x += math.cos(yw) * ahead + math.sin(yw) * side
        self.y += math.sin(yw) * ahead - math.cos(yw) * side


def pick(terrain, origin, direction, far=4e6):
    """the first place where a ray meets the terrain -> (x, y, z), or None"""
    length = math.sqrt(sum(v * v for v in direction)) or 1.0
    d = [v / length for v in direction]

    def over(t):
        x, y = origin[0] + d[0] * t, origin[1] + d[1] * t
        z = terrain.height_at(x, y)
        return None if z is None else origin[2] + d[2] * t - z

    t, before = 0.0, None
    while t <= far:
        gap = over(t)
        if gap is not None and gap <= 0:
            if before is None:
                return None  # from under the ground
            lo, hi = before, t
            for _ in range(30):
                mid = (lo + hi) / 2
                g = over(mid)
                if g is not None and g <= 0:
                    hi = mid
                else:
                    lo = mid
            x, y = origin[0] + d[0] * hi, origin[1] + d[1] * hi
            return x, y, terrain.height_at(x, y)
        before = t
        # outside the map: long steps; over it: shorter the closer the ground is
        t += terrain.cell * 2 if gap is None else max(terrain.cell * 0.5, min(gap * 0.5, terrain.cell * 20))
    return None


# ---------------------------------------------------------------- the meshes
def mesh_step(terrain, triangles=TRIANGLES):
    return max(1, int(math.ceil(math.sqrt(2.0 * (terrain.w - 1) * (terrain.h - 1) / triangles))))


def chunk_count(terrain, step):
    span = CHUNK * step
    return (terrain.w - 2) // span + 1, (terrain.h - 2) // span + 1


def chunk_mesh(doc, cx, cy, step):
    """one piece of the terrain -> (positions 'f' xyz, colours 'B' rgb, indices 'I'); holes where the scan has no ground"""
    t = doc.terrain
    span = CHUNK * step
    ix0, iy0 = cx * span, cy * span
    ix1, iy1 = min(t.w - 1, ix0 + span), min(t.h - 1, iy0 + span)
    xs = list(range(ix0, ix1, step)) + [ix1]
    ys = list(range(iy0, iy1, step)) + [iy1]
    _, _, rgb = render.terrain_rgb(doc, contours=False, xs=xs, ys=ys)
    pos, col = array("f"), array("B")
    across = len(xs)
    for j, iy in enumerate(ys):
        y = t.y0 + iy * t.cell
        row = iy * t.w
        for ix in xs:
            pos.extend((t.x0 + ix * t.cell, y, t.heights[row + ix]))
        start = 3 * across * (len(ys) - 1 - j)  # the picture's first row is the north
        col.extend(rgb[start:start + 3 * across])
    idx = array("I")
    for j in range(len(ys) - 1):
        for i in range(across - 1):
            if t.flags is not None and not (t.has_ground(ys[j] * t.w + xs[i]) and t.has_ground(ys[j] * t.w + xs[i + 1])
                                            and t.has_ground(ys[j + 1] * t.w + xs[i])
                                            and t.has_ground(ys[j + 1] * t.w + xs[i + 1])):
                continue
            a = j * across + i
            idx.extend((a, a + 1, a + across + 1, a, a + across + 1, a + across))
    return pos, col, idx


def chunks_touched(terrain, rect, step):
    """the pieces a changed rectangle of vertices (ix0, iy0, ix1, iy1) shows in"""
    nx, ny = chunk_count(terrain, step)
    span = CHUNK * step
    ix0, iy0, ix1, iy1 = rect
    return [(cx, cy)
            for cy in range(max(0, (iy0 - step) // span), min(ny - 1, (iy1 + step) // span) + 1)
            for cx in range(max(0, (ix0 - step) // span), min(nx - 1, (ix1 + step) // span) + 1)]


def footprint(o):
    """an object's half sizes on the ground, cm"""
    kind = o["type"]
    if kind == "building":
        return o.get("hx", 300.0), o.get("hy", 300.0)
    if kind == "model":
        s = 150.0 * o.get("scale", 1)
        return s, s
    return (60.0, 60.0) if kind == "furniture" else (50.0, 50.0)


def cells_of(things):
    """[(layer, x, y, z)] by squares -> {(cx, cy): [(x, y, z)]}"""
    cells = {}
    for _, x, y, z in things:
        cells.setdefault((int(x // CELL), int(y // CELL)), []).append((x, y, z))
    return cells


def cells_near(camera):
    """the squares whose things are drawn: none from far away"""
    if camera.dist > THINGS_FROM:
        return []
    reach = max(10000.0, camera.dist * 1.5)
    return [(cx, cy)
            for cx in range(int((camera.x - reach) // CELL), int((camera.x + reach) // CELL) + 1)
            for cy in range(int((camera.y - reach) // CELL), int((camera.y + reach) // CELL) + 1)]


def object_at(objects, x, y, reach=150.0):
    """the object under a place of the ground, the smallest first, or None"""
    best = None
    for o in objects:
        if o["type"] in ("clear", "protect", "place"):
            hx = o.get("hx", o.get("radius", 100.0))
            hy = o.get("hy", o.get("radius", 100.0))
        else:
            hx, hy = footprint(o)
        a = math.radians(o.get("yaw", 0))
        dx, dy = x - o["x"], y - o["y"]
        u, v = dx * math.cos(a) + dy * math.sin(a), -dx * math.sin(a) + dy * math.cos(a)
        if abs(u) <= max(hx, reach) and abs(v) <= max(hy, reach):
            size = hx * hy
            if best is None or size < best[0]:
                best = (size, o)
    return best[1] if best else None


def over(terrain, yaw=90.0, pitch=45.0, zoom=0.9):
    """a camera that sees the whole map"""
    lo, hi = terrain.range()
    return Camera(terrain.x0 + terrain.width_cm / 2, terrain.y0 + terrain.height_cm / 2, (lo + hi) / 2, yaw, pitch,
                  max(terrain.width_cm, terrain.height_cm) * zoom)


# ---------------------------------------------------------------- OpenGL
POINTS, LINES, LINE_LOOP, TRIANGLE_LIST, QUADS = 0x0000, 0x0001, 0x0002, 0x0004, 0x0007
FLOAT, UBYTE, UINT = 0x1406, 0x1401, 0x1405
DEPTH_TEST, BLEND, CULL = 0x0B71, 0x0BE2, 0x0B44


class Pfd(ctypes.Structure):
    """Windows' PIXELFORMATDESCRIPTOR, 40 bytes"""
    _fields_ = [("size", ctypes.c_uint16), ("version", ctypes.c_uint16), ("flags", ctypes.c_uint32)] + \
               [(name, ctypes.c_uint8) for name in
                ("type", "colour", "red", "red_shift", "green", "green_shift", "blue", "blue_shift", "alpha",
                 "alpha_shift", "accum", "accum_red", "accum_green", "accum_blue", "accum_alpha", "depth", "stencil",
                 "aux", "layer", "reserved")] + \
               [("layer_mask", ctypes.c_uint32), ("visible_mask", ctypes.c_uint32), ("damage_mask", ctypes.c_uint32)]


class Gl:
    """an OpenGL context in a window of the system (its handle), Windows only"""

    def __init__(self, hwnd):
        if not sys.platform.startswith("win"):
            raise OSError("OpenGL through ctypes is set up for Windows only")
        self.gl = gl = ctypes.WinDLL("opengl32")
        self.gdi, self.user = gdi, user = ctypes.WinDLL("gdi32"), ctypes.WinDLL("user32")
        v, i, f, d = ctypes.c_void_p, ctypes.c_int, ctypes.c_float, ctypes.c_double
        for fn, res, args in (
                (user.GetDC, v, [v]), (user.ReleaseDC, i, [v, v]), (gdi.ChoosePixelFormat, i, [v, v]),
                (gdi.SetPixelFormat, i, [v, i, v]), (gdi.SwapBuffers, i, [v]), (gl.wglCreateContext, v, [v]),
                (gl.wglMakeCurrent, i, [v, v]), (gl.wglDeleteContext, i, [v]), (gl.glClearColor, None, [f] * 4),
                (gl.glVertex3f, None, [f] * 3), (gl.glColor3f, None, [f] * 3), (gl.glColor4f, None, [f] * 4),
                (gl.glFrustum, None, [d] * 6), (gl.glLineWidth, None, [f]), (gl.glPointSize, None, [f]),
                (gl.glVertexPointer, None, [i, i, i, v]), (gl.glColorPointer, None, [i, i, i, v]),
                (gl.glDrawElements, None, [i, i, i, v]), (gl.glReadPixels, None, [i, i, i, i, i, i, v]),
                (gl.glLoadMatrixf, None, [v]), (gl.glGenLists, ctypes.c_uint, [i])):
            fn.restype, fn.argtypes = res, args
        self.hwnd = hwnd
        self.dc = user.GetDC(hwnd)
        pfd = Pfd(ctypes.sizeof(Pfd), 1, 0x25)  # draws to a window, with OpenGL, two buffers
        pfd.colour = 32
        pfd.depth = 24
        number = gdi.ChoosePixelFormat(self.dc, ctypes.byref(pfd))
        if not number or not gdi.SetPixelFormat(self.dc, number, ctypes.byref(pfd)):
            raise OSError("no pixel format for OpenGL")
        self.context = gl.wglCreateContext(self.dc)
        if not self.context or not gl.wglMakeCurrent(self.dc, self.context):
            raise OSError("no OpenGL context")
        bits = ctypes.c_int(0)
        gl.glGetIntegerv(0x0D56, ctypes.byref(bits))
        if not bits.value:  # hills would be drawn through each other
            self.close()
            raise OSError("no depth buffer")

    def current(self):
        self.gl.wglMakeCurrent(self.dc, self.context)

    def show(self):
        self.gdi.SwapBuffers(self.dc)

    def close(self):
        if self.context:
            self.gl.wglMakeCurrent(None, None)
            self.gl.wglDeleteContext(self.context)
            self.user.ReleaseDC(self.hwnd, self.dc)
            self.context = None


def address(a):
    return ctypes.c_void_p(a.buffer_info()[0])


class Scene:
    """what of one map stands in the context: the terrain's pieces, the objects, the water"""

    def __init__(self, gl):
        self.g = gl
        self.doc = self.terrain = None
        self.step = 1
        self.lists = {}           # (cx, cy) -> display list of a piece
        self.stale = set()        # pieces to make again
        self.things = None        # the game's things by squares, grouped when first shown
        self.thing_lists = {}     # (cx, cy) -> display list
        self.objects_list = 0
        self.objects_stale = True

    def forget(self):
        gl = self.g.gl
        for name in list(self.lists.values()) + list(self.thing_lists.values()) + [self.objects_list]:
            if name:
                gl.glDeleteLists(name, 1)
        self.lists, self.thing_lists, self.things, self.objects_list = {}, {}, None, 0
        self.objects_stale = True

    def use(self, doc):
        if doc is self.doc and doc.terrain is self.terrain:
            return False
        self.forget()
        self.doc, self.terrain = doc, doc.terrain
        self.step = mesh_step(doc.terrain)
        nx, ny = chunk_count(doc.terrain, self.step)
        self.stale = {(x, y) for y in range(ny) for x in range(nx)}
        return True

    def changed(self, rect):
        if self.terrain is None:
            return
        if rect is None:
            nx, ny = chunk_count(self.terrain, self.step)
            self.stale = {(x, y) for y in range(ny) for x in range(nx)}
        else:
            self.stale.update(chunks_touched(self.terrain, rect, self.step))
        self.objects_stale = True

    def build(self):
        gl = self.g.gl
        gl.glEnableClientState(0x8074)  # vertices
        gl.glEnableClientState(0x8076)  # colours
        for key in self.stale:
            pos, col, idx = chunk_mesh(self.doc, key[0], key[1], self.step)
            name = self.lists.get(key) or gl.glGenLists(1)
            gl.glPixelStorei(0x0CF5, 1)
            gl.glVertexPointer(3, FLOAT, 0, address(pos))
            gl.glColorPointer(3, UBYTE, 0, address(col))
            gl.glNewList(name, 0x1300)
            if len(idx):
                gl.glDrawElements(TRIANGLE_LIST, len(idx), UINT, address(idx))
            gl.glEndList()
            self.lists[key] = name
        self.stale = set()
        gl.glDisableClientState(0x8074)
        gl.glDisableClientState(0x8076)

    def ground(self, x, y):
        z = self.terrain.height_at(x, y)
        return 0.0 if z is None else z

    def line_on_ground(self, points, lift=20.0, mode=LINE_LOOP):
        gl = self.g.gl
        gl.glBegin(mode)
        for x, y in points:
            gl.glVertex3f(x, y, self.ground(x, y) + lift)
        gl.glEnd()

    def ring(self, x, y, radius, parts=72):
        self.line_on_ground([(x + radius * math.cos(2 * math.pi * k / parts), y + radius * math.sin(2 * math.pi * k / parts))
                             for k in range(parts)])

    def box(self, o, selected):
        gl = self.g.gl
        hx, hy = footprint(o)
        kind = o["type"]
        a = math.radians(o.get("yaw", 0))
        c, s = math.cos(a), math.sin(a)
        corners = [(o["x"] + u * hx * c - v * hy * s, o["y"] + u * hx * s + v * hy * c)
                   for u, v in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        z0 = o["z"] if "z" in o else self.ground(o["x"], o["y"])
        z1 = z0 + HEIGHTS.get(kind, 2 * hx)
        r, g, b = (v / 255.0 for v in render.TYPE_COLOURS.get(kind, (255, 255, 255)))
        gl.glBegin(QUADS)
        for k in range(4):
            (ax, ay), (bx, by) = corners[k], corners[(k + 1) % 4]
            shade = (0.62, 0.8, 0.9, 0.72)[k]
            gl.glColor3f(r * shade, g * shade, b * shade)
            gl.glVertex3f(ax, ay, z0), gl.glVertex3f(bx, by, z0), gl.glVertex3f(bx, by, z1), gl.glVertex3f(ax, ay, z1)
        gl.glColor3f(r, g, b)
        for x, y in corners:
            gl.glVertex3f(x, y, z1)
        gl.glEnd()
        gl.glColor3f(*((1.0, 1.0, 0.0) if selected else (0.1, 0.1, 0.1)))
        for z in (z0, z1):
            gl.glBegin(LINE_LOOP)
            for x, y in corners:
                gl.glVertex3f(x, y, z)
            gl.glEnd()
        gl.glBegin(LINES)
        for x, y in corners:
            gl.glVertex3f(x, y, z0), gl.glVertex3f(x, y, z1)
        if "yaw" in o:  # which way it faces
            gl.glVertex3f(o["x"], o["y"], z1 + 5)
            gl.glVertex3f(o["x"] + c * (hx + 100), o["y"] + s * (hx + 100), z1 + 5)
        gl.glEnd()
        if kind in ("spawn", "marker"):  # a mast: small things are seen from afar
            gl.glColor3f(r, g, b)
            gl.glBegin(LINES)
            gl.glVertex3f(o["x"], o["y"], z1), gl.glVertex3f(o["x"], o["y"], z1 + 900)
            gl.glEnd()

    def build_objects(self, objects, selection):
        gl = self.g.gl
        self.objects_list = self.objects_list or gl.glGenLists(1)
        gl.glNewList(self.objects_list, 0x1300)
        gl.glLineWidth(2.0)
        for o in objects:
            kind, selected = o["type"], o["id"] in selection
            colour = (1.0, 1.0, 0.0) if selected else tuple(v / 255.0 for v in render.TYPE_COLOURS.get(kind, (255, 255, 255)))
            if kind == "clear":
                gl.glColor3f(*colour)
                hx, hy, x, y = o.get("hx", 100.0), o.get("hy", 100.0), o["x"], o["y"]
                edge = [(x - hx + 2 * hx * k / 16, y - hy) for k in range(16)] + \
                       [(x + hx, y - hy + 2 * hy * k / 16) for k in range(16)] + \
                       [(x + hx - 2 * hx * k / 16, y + hy) for k in range(16)] + \
                       [(x - hx, y + hy - 2 * hy * k / 16) for k in range(16)]
                self.line_on_ground(edge)
            elif kind in ("place", "protect", "remove"):
                gl.glColor3f(*colour)
                self.ring(o["x"], o["y"], o.get("radius", 100.0))
            else:
                self.box(o, selected)
        gl.glEndList()
        self.objects_stale = False

    def draw_things(self, things, camera):
        """the game's own trees, stones and plants of a game map near the camera: points"""
        gl = self.g.gl
        near = cells_near(camera)
        if not near:
            return
        if self.things is None:
            self.things = cells_of(things)
        gl.glPointSize(4.0)
        for key in near:
            if key not in self.things:
                continue
            name = self.thing_lists.get(key)
            if not name:
                name = self.thing_lists[key] = gl.glGenLists(1)
                gl.glNewList(name, 0x1300)
                gl.glColor3f(0.10, 0.28, 0.11)
                gl.glBegin(POINTS)
                for x, y, z in self.things[key]:
                    gl.glVertex3f(x, y, z + 40)
                gl.glEnd()
                gl.glEndList()
            gl.glCallList(name)

    def draw(self, camera, w, h, objects, selection, things, brush):
        gl = self.g.gl
        self.build()
        if self.objects_stale:
            self.build_objects(objects, selection)
        gl.glViewport(0, 0, w, h)
        gl.glClearColor(0.53, 0.66, 0.78, 1.0)
        gl.glClear(0x4100)
        t = self.terrain
        near = max(20.0, camera.dist * 0.01)
        far = camera.dist * 4 + math.hypot(t.width_cm, t.height_cm) * 2
        top = near * math.tan(math.radians(FOV) / 2)
        gl.glMatrixMode(0x1701)
        gl.glLoadIdentity()
        gl.glFrustum(-top * w / h, top * w / h, -top, top, near, far)
        gl.glMatrixMode(0x1700)
        matrix = (ctypes.c_float * 16)(*camera.matrix())
        gl.glLoadMatrixf(matrix)
        gl.glEnable(DEPTH_TEST)
        for name in self.lists.values():
            gl.glCallList(name)
        if things:
            self.draw_things(things, camera)
        gl.glCallList(self.objects_list)
        if self.doc.water is not None:
            z = self.doc.water - 6.0  # ground at the water's level is dry, not flickering through it
            gl.glEnable(BLEND)
            gl.glBlendFunc(0x0302, 0x0303)
            gl.glDepthMask(0)
            gl.glColor4f(render.WATER[0] / 255.0, render.WATER[1] / 255.0, render.WATER[2] / 255.0, 0.55)
            gl.glBegin(QUADS)
            for x, y in ((t.x0, t.y0), (t.x0 + t.width_cm, t.y0), (t.x0 + t.width_cm, t.y0 + t.height_cm),
                         (t.x0, t.y0 + t.height_cm)):
                gl.glVertex3f(x, y, z)
            gl.glEnd()
            gl.glDepthMask(1)
            gl.glDisable(BLEND)
        if brush:
            gl.glDisable(DEPTH_TEST)  # the brush's ring shows through hills
            gl.glLineWidth(2.0)
            gl.glColor3f(1.0, 1.0, 1.0)
            self.ring(*brush)
        gl.glFinish()

    def picture(self, w, h):
        """the drawn frame -> RGB bytes, the top row first"""
        buf = (ctypes.c_ubyte * (w * h * 3))()
        self.g.gl.glPixelStorei(0x0D05, 1)
        self.g.gl.glReadPixels(0, 0, w, h, 0x1907, UBYTE, buf)
        raw = bytes(buf)
        return b"".join(raw[y * w * 3:(y + 1) * w * 3] for y in range(h - 1, -1, -1))


# ---------------------------------------------------------------- the window
HELP = ("Lewy: narzędzie (pędzel, wstawianie, zaznaczanie i przesuwanie)  ·  prawy: obrót  ·  środkowy albo W A S D: "
        "przesuwanie  ·  kółko: bliżej/dalej  ·  1–6, V, P: narzędzia  ·  Home: cała mapa  ·  Q/E: obrót obiektu  ·  Del  ·  Ctrl+Z/Y")


class View3D:
    def __init__(self, ed, geometry="1100x750"):
        self.ed = ed
        self.win = win = tk.Toplevel(ed.root)
        win.title("Widok 3D")
        win.geometry(geometry)
        ttk.Label(win, text=HELP, padding=4).pack(fill="x", side="bottom")
        self.area = tk.Frame(win, background="")
        self.area.pack(fill="both", expand=True)
        win.update()
        try:
            self.scene = Scene(Gl(self.area.winfo_id()))
        except (OSError, AttributeError):
            win.destroy()
            raise OSError("OpenGL")
        self.camera = Camera()
        self.home()
        self.mouse = None         # the last place of the pointer over the view
        self.turn = self.pan = None
        self.waiting = False
        a = self.area
        a.bind("<Configure>", lambda e: self.request())
        a.bind("<Expose>", lambda e: self.request())
        a.bind("<ButtonPress-1>", self.press)
        a.bind("<B1-Motion>", self.drag)
        a.bind("<ButtonRelease-1>", self.release)
        a.bind("<ButtonPress-3>", lambda e: setattr(self, "turn", (e.x, e.y, self.camera.yaw, self.camera.pitch)))
        a.bind("<B3-Motion>", self.rotate)
        a.bind("<ButtonPress-2>", lambda e: setattr(self, "pan", (e.x, e.y)))
        a.bind("<B2-Motion>", self.slide)
        a.bind("<Motion>", self.hover)
        a.bind("<Leave>", self.leave)
        win.bind("<MouseWheel>", self.wheel)
        win.bind("<KeyPress>", self.key)
        win.protocol("WM_DELETE_WINDOW", self.close)
        ed.views.append(self)
        self.request()

    def home(self):
        """the camera over the whole map"""
        self.camera = over(self.ed.doc.terrain)

    def close(self):
        if self in self.ed.views:
            self.ed.views.remove(self)
        self.scene.g.close()
        self.win.destroy()

    # ---- told by the editor
    def terrain_changed(self, rect):
        self.scene.changed(rect)
        self.request()

    def request(self):
        self.scene.objects_stale = True
        self.refresh()

    def refresh(self):
        if not self.waiting:
            self.waiting = True
            self.win.after_idle(self.draw)

    def draw(self):
        self.waiting = False
        ed = self.ed
        if not ed.doc or not ed.doc.terrain or not self.scene.g.context:
            return
        self.scene.g.current()
        if self.scene.use(ed.doc):
            self.home()
        w, h = max(1, self.area.winfo_width()), max(1, self.area.winfo_height())
        brush = None
        at = self.ground_at(*self.mouse) if self.mouse else None
        if at and ed.tool.get() not in ("select", "place", "measure"):
            brush = (at[0], at[1], ed.brush_radius.get() * 100)
        things = ed.things if ed.things and ed.show_things.get() else None
        self.scene.draw(self.camera, w, h, [o for o in ed.doc.objects if ed.visible(o)], ed.selection, things, brush)
        self.scene.g.show()

    # ---- the camera
    def rotate(self, e):
        if self.turn:
            x, y, yaw, pitch = self.turn
            self.camera.yaw = yaw - (e.x - x) * 0.4
            self.camera.pitch = max(5.0, min(89.0, pitch + (e.y - y) * 0.3))
            self.refresh()

    def slide(self, e):
        if self.pan:
            k = self.camera.dist / max(1, self.area.winfo_height())
            self.camera.move((e.y - self.pan[1]) * k * 1.5, -(e.x - self.pan[0]) * k)
            self.pan = (e.x, e.y)
            self.follow()

    def follow(self):
        z = self.ed.doc.terrain.height_at(self.camera.x, self.camera.y)
        if z is not None:
            self.camera.z = z
        self.refresh()

    def wheel(self, e):
        t = self.ed.doc.terrain
        widest = max(t.width_cm, t.height_cm) * 3
        self.camera.dist = max(300.0, min(widest, self.camera.dist * (0.85 if e.delta > 0 else 1 / 0.85)))
        self.refresh()

    def key(self, e):
        ed, key = self.ed, e.keysym.lower()
        step = self.camera.dist * 0.08
        moves = {"w": (step, 0), "s": (-step, 0), "a": (0, -step), "d": (0, step)}
        tools = {"1": "raise", "2": "lower", "3": "smooth", "4": "flatten", "5": "noise", "6": "paint", "v": "select",
                 "p": "place"}
        ctrl = e.state & 4
        if ctrl and key == "z":
            ed.do_undo()
        elif ctrl and key == "y":
            ed.do_redo()
        elif ctrl:
            return
        elif key in moves:
            self.camera.move(*moves[key])
            return self.follow()
        elif key in tools:
            ed.set_tool(tools[key])
        elif key == "delete":
            ed.delete()
        elif key == "home":
            self.home()
        elif key in ("q", "e"):
            ed.rotate(1 if key == "q" else -1, e.state & 1)
        self.request()

    # ---- the tools
    def ground_at(self, px, py):
        t = self.ed.doc.terrain
        w, h = max(1, self.area.winfo_width()), max(1, self.area.winfo_height())
        return pick(t, self.camera.eye(), self.camera.ray(px, py, w, h))

    def hover(self, e):
        self.mouse = (e.x, e.y)
        if self.ed.tool.get() not in ("select", "place", "measure"):
            self.refresh()

    def leave(self, e):
        self.mouse = None
        self.refresh()

    def press(self, e):
        self.area.focus_set()
        ed = self.ed
        self.mouse = (e.x, e.y)
        at = self.ground_at(e.x, e.y)
        if not at:
            return
        x, y, z = at
        tool = ed.tool.get()
        if tool == "select":
            o = object_at([o for o in ed.doc.objects if ed.visible(o)], x, y)
            if not o:
                if not e.state & 1:
                    ed.selection = set()
            elif e.state & 1:
                ed.selection ^= {o["id"]}
            else:
                if o["id"] not in ed.selection:
                    ed.selection = {o["id"]}
                if not (ed.doc.layer(o.get("layer")) or {}).get("locked"):
                    ids = [i for i in ed.selection if not (ed.doc.layer(ed.doc.find(i).get("layer")) or {}).get("locked")]
                    ed.drag = {"kind": "move3d", "start": (x, y), "lead": o["id"], "pushed": False,
                               "orig": {i: (ed.doc.find(i)["x"], ed.doc.find(i)["y"]) for i in ids}}
            ed.show_props()
            ed.redraw()
        elif tool == "place":
            ed.place_at(x, y)
        elif tool == "measure":
            return
        elif ed.doc.terrain.readonly:
            ed.status.set("Teren mapy gry jest tylko do podglądu (Mapa > Zrób z terenu mapy gry teren własny).")
        elif tool == "flatten" and e.state & 4:
            ed.flat_target.set(f"{z / 100:.2f}")
        else:
            ed.push_undo(terrain=True)
            ed.drag = {"kind": "sculpt"}
            ed.dab(x, y)

    def drag(self, e):
        ed, d = self.ed, self.ed.drag
        self.mouse = (e.x, e.y)
        if not d:
            return
        at = self.ground_at(e.x, e.y)
        if not at:
            return
        x, y = at[0], at[1]
        if d["kind"] == "sculpt":
            if time.monotonic() - ed.last_dab > 0.03:
                ed.last_dab = time.monotonic()
                ed.dab(x, y)
        elif d["kind"] == "move3d":
            if not d["pushed"]:
                ed.push_undo()
                d["pushed"] = True
            ox, oy = d["orig"].get(d["lead"], d["start"])
            nx, ny = ed.snapped(ox + x - d["start"][0], oy + y - d["start"][1])
            for i, (px, py) in d["orig"].items():
                o = ed.doc.find(i)
                o["x"], o["y"] = px + nx - ox, py + ny - oy
                o.pop("z", None)
            ed.redraw()

    def release(self, e):
        d = self.ed.drag
        if d and d["kind"] == "move3d":
            self.ed.drag = None
            if d["pushed"]:
                self.ed.show_props()
                self.ed.redraw()
        elif d and d["kind"] == "sculpt":
            self.ed.release(e)


def save_picture(doc, path, size=(1280, 800), yaw=60.0, pitch=38.0, zoom=0.75, things=None):
    """the 3D view of a map as a PNG (map_editor.py --render3d): a window out of sight, drawn once"""
    from . import pngio
    root = tk.Tk()
    try:
        root.withdraw()
        win = tk.Toplevel(root)
        win.overrideredirect(True)
        w, h = size
        win.geometry(f"{w}x{h}-{w + 3000}+0")
        area = tk.Frame(win, background="")
        area.pack(fill="both", expand=True)
        win.update()
        scene = Scene(Gl(area.winfo_id()))
        scene.use(doc)
        scene.draw(over(doc.terrain, yaw, pitch, zoom), w, h, doc.objects, set(), things, None)
        pngio.write(path, w, h, scene.picture(w, h))
        scene.g.close()
    finally:
        root.destroy()
