"""The map editor's window (tkinter, nothing else needed). See docs/mapy.md for how to use it."""
import json
import math
import os
import threading
import time
import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog, ttk

from . import export, render, view3d
from .model import (GAME_MAPS, GROUNDS, RESOURCE_LIMIT, SIZED, TYPES, Catalog, MapDoc, Terrain, check_size, export_estimate,
                    duration, export_minutes, megabytes, new_object)

ZOOMS = [1 / 16, 1 / 12, 1 / 8, 1 / 6, 1 / 4, 1 / 3, 1 / 2, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32]  # pixels a vertex
MARGIN = 40
SNAPS = [("wył.", 0), ("10 cm", 10), ("50 cm", 50), ("1 m", 100), ("2,5 m", 250), ("5 m", 500), ("10 m", 1000)]
ANGLES = [("wył.", 0), ("1°", 1), ("5°", 5), ("15°", 15), ("45°", 45), ("90°", 90)]
GRIDS = [("5 m", 500), ("10 m", 1000), ("25 m", 2500), ("50 m", 5000), ("100 m", 10000)]
TOOLS = [("select", "Zaznacz i przesuń", "V"), ("place", "Wstaw z palety", "P"), ("raise", "Teren: podnieś", "1"),
         ("lower", "Teren: obniż", "2"), ("smooth", "Teren: wygładź", "3"), ("flatten", "Teren: spłaszcz", "4"),
         ("noise", "Teren: nierówności", "5"), ("paint", "Maluj podłoże", "6"), ("measure", "Pomiar", "L")]
SCULPT = {"raise", "lower", "smooth", "flatten", "noise", "paint"}
CONFIG = os.path.join(os.path.expanduser("~"), ".mdmp", "map_editor.json")
THING_COLOURS = {"fell": "#1f5a24", "mine": "#8a8a8a", "pick": "#8fcf5f"}


def is_server(folder):
    return os.path.isdir(os.path.join(folder, "resources")) and any(
        os.path.isfile(os.path.join(folder, exe)) for exe in ("mdmp_server.exe", "mdmp_server"))


def beside_server(tools=None):
    """the server folder beside the editor's, so that it knows the catalogs right after unpacking: server/ of an install
    (dist/tools/ beside dist/server/), dist/server/ of a build in the repository, or any folder beside tools/ that holds
    a server (the packages unpack as MDMP-tools/ and MDMP-server/ or MDMP-server-linux/)"""
    tools = tools or os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    root = os.path.dirname(tools)
    for folder in (os.path.join(root, "server"), os.path.join(root, "dist", "server")):
        if is_server(folder):
            return folder
    try:
        beside = sorted(e.path for e in os.scandir(root) if e.is_dir() and os.path.normcase(e.path) != os.path.normcase(tools))
    except OSError:
        return None
    servers = [f for f in beside if is_server(f)]
    # a Windows package first on Windows, then whatever there is
    servers.sort(key=lambda f: ("linux" in os.path.basename(f).lower()) == (os.name == "nt"))
    return servers[0] if servers else None


def fmt(v):
    return f"{v:.2f}".rstrip("0").rstrip(".") if isinstance(v, float) else str(v)


class Editor:
    def __init__(self, root, path=None):
        self.root = root
        self.config = self._read_config()
        if not self.config.get("server") or not os.path.isdir(self.config["server"]):
            found = beside_server()
            if found:
                self.config["server"] = found
        self.catalog = Catalog()
        self.catalog.load(self.config.get("server"))
        self.doc = None
        self.selection = set()
        self.undo, self.redo = [], []
        self.base = None          # the terrain's picture, one pixel a vertex
        self.view = None          # what the canvas shows of it
        self.zoom = 7
        self.vx = self.vy = 0.0   # the world's point at the canvas's top left (cm)
        self.drag = None
        self.clipboard = []
        self.things = []          # the game's gatherable things of the map
        self.thing_cells = {}
        self.palette_item = ("building", "House1")
        self.space = False
        self.last_dab = 0
        self.views = []  # the 3D windows: told when the terrain or the objects change
        self._build()
        if path:
            self.open_path(path)
        else:
            self.new_doc(MapDoc("nowa", "valley", "custom", Terrain.flat(512, 512, 200)), fit=True)
        self.root.protocol("WM_DELETE_WINDOW", self.quit)

    # ------------------------------------------------------------ config
    def _read_config(self):
        try:
            with open(CONFIG, encoding="utf-8") as f:
                return json.load(f)
        except (OSError, ValueError):
            return {}

    def _write_config(self):
        try:
            os.makedirs(os.path.dirname(CONFIG), exist_ok=True)
            with open(CONFIG, "w", encoding="utf-8") as f:
                json.dump(self.config, f, ensure_ascii=False, indent=1)
        except OSError:
            pass

    # ------------------------------------------------------------ the window
    def _build(self):
        r = self.root
        r.title("Edytor map MDMP")
        r.geometry("1500x900")
        style = ttk.Style()
        if "vista" in style.theme_names():
            style.theme_use("vista")
        menu = tk.Menu(r)
        m = tk.Menu(menu, tearoff=0)
        m.add_command(label="Nowa mapa…", command=self.new_dialog, accelerator="Ctrl+N")
        m.add_command(label="Otwórz…", command=self.open_dialog, accelerator="Ctrl+O")
        m.add_command(label="Zapisz", command=self.save, accelerator="Ctrl+S")
        m.add_command(label="Zapisz jako…", command=self.save_as)
        m.add_separator()
        m.add_command(label="Wczytaj mapę wysokości (PNG)…", command=self.import_png)
        m.add_command(label="Zapisz mapę wysokości (PNG 16 bit)…", command=self.export_png)
        m.add_command(label="Zapisz podgląd (PNG)…", command=self.export_preview)
        m.add_separator()
        m.add_command(label="Folder serwera…", command=self.choose_server)
        m.add_command(label="Eksportuj na serwer", command=self.export_server, accelerator="F5")
        m.add_separator()
        m.add_command(label="Zamknij", command=self.quit)
        menu.add_cascade(label="Plik", menu=m)
        m = tk.Menu(menu, tearoff=0)
        m.add_command(label="Cofnij", command=self.do_undo, accelerator="Ctrl+Z")
        m.add_command(label="Ponów", command=self.do_redo, accelerator="Ctrl+Y")
        m.add_separator()
        m.add_command(label="Kopiuj", command=self.copy, accelerator="Ctrl+C")
        m.add_command(label="Wklej w miejscu kursora", command=self.paste, accelerator="Ctrl+V")
        m.add_command(label="Powiel", command=self.duplicate, accelerator="Ctrl+D")
        m.add_command(label="Usuń", command=self.delete, accelerator="Del")
        m.add_command(label="Zaznacz wszystko (widoczne)", command=self.select_all, accelerator="Ctrl+A")
        m.add_separator()
        m.add_command(label="Postaw na terenie (z = grunt)", command=self.drop_to_ground)
        m.add_command(label="Spłaszcz teren pod zaznaczonymi budynkami", command=self.flatten_under)
        menu.add_cascade(label="Edycja", menu=m)
        m = tk.Menu(menu, tearoff=0)
        self.show_grid = tk.BooleanVar(value=True)
        self.show_things = tk.BooleanVar(value=True)
        self.show_contours = tk.BooleanVar(value=True)
        self.show_labels = tk.BooleanVar(value=True)
        m.add_checkbutton(label="Siatka", variable=self.show_grid, command=self.redraw)
        m.add_checkbutton(label="Poziomice", variable=self.show_contours, command=self.rebuild_base)
        m.add_checkbutton(label="Rzeczy gry (drzewa, skały, rośliny)", variable=self.show_things, command=self.redraw)
        m.add_checkbutton(label="Podpisy", variable=self.show_labels, command=self.redraw)
        m.add_separator()
        m.add_command(label="Cała mapa", command=self.fit, accelerator="Home")
        m.add_command(label="Do zaznaczenia", command=self.frame_selection, accelerator="F")
        m.add_command(label="Widok 3D…", command=self.preview_3d, accelerator="F3")
        menu.add_cascade(label="Widok", menu=m)
        m = tk.Menu(menu, tearoff=0)
        m.add_command(label="Sprawdź mapę", command=self.check, accelerator="F7")
        m.add_command(label="Informacje o mapie (rozmiar, eksport)…", command=self.info)
        m.add_command(label="Poziom wody…", command=self.set_water)
        m.add_command(label="Ustawienia mapy…", command=self.map_settings)
        m.add_command(label="Zrób z terenu mapy gry teren własny", command=self.unlock_terrain)
        menu.add_cascade(label="Mapa", menu=m)
        m = tk.Menu(menu, tearoff=0)
        m.add_command(label="Skróty i obsługa", command=self.help)
        menu.add_cascade(label="Pomoc", menu=m)
        r.config(menu=menu)

        main = ttk.PanedWindow(r, orient="horizontal")
        main.pack(fill="both", expand=True)
        left = ttk.Notebook(main, width=290)
        main.add(left, weight=0)
        centre = ttk.Frame(main)
        main.add(centre, weight=1)
        right = ttk.Frame(main, width=300)
        main.add(right, weight=0)

        # ---- tools
        tools = ttk.Frame(left, padding=6)
        left.add(tools, text="Narzędzia")
        self.tool = tk.StringVar(value="select")
        for key, label, hot in TOOLS:
            ttk.Radiobutton(tools, text=f"{label}  ({hot})", value=key, variable=self.tool,
                            command=self.tool_changed).pack(anchor="w")
        box = ttk.LabelFrame(tools, text="Pędzel", padding=6)
        box.pack(fill="x", pady=6)
        self.brush_radius = tk.DoubleVar(value=15.0)
        self.brush_strength = tk.DoubleVar(value=40.0)
        self.brush_hard = tk.DoubleVar(value=0.2)
        self.flat_target = tk.StringVar(value="0")
        self.ground = tk.IntVar(value=1)
        self._scale(box, "Promień (m)", self.brush_radius, 1, 200)
        self._scale(box, "Siła (cm / %)", self.brush_strength, 1, 200)
        self._scale(box, "Twardość", self.brush_hard, 0, 0.95)
        row = ttk.Frame(box)
        row.pack(fill="x")
        ttk.Label(row, text="Spłaszcz do (m):").pack(side="left")
        ttk.Entry(row, textvariable=self.flat_target, width=8).pack(side="left", padx=4)
        ttk.Label(box, text="Ctrl+klik: weź wysokość spod kursora", foreground="#666").pack(anchor="w")
        row = ttk.Frame(box)
        row.pack(fill="x", pady=(4, 0))
        ttk.Label(row, text="Podłoże:").pack(side="left")
        for n, (name, _) in enumerate(GROUNDS):
            ttk.Radiobutton(row, text=name, value=n, variable=self.ground).pack(side="left")
        box = ttk.LabelFrame(tools, text="Przyciąganie i siatka", padding=6)
        box.pack(fill="x")
        self.snap = tk.StringVar(value="1 m")
        self.angle = tk.StringVar(value="15°")
        self.grid_step = tk.StringVar(value="10 m")
        for label, var, values in (("Pozycja", self.snap, SNAPS), ("Obrót", self.angle, ANGLES),
                                   ("Siatka", self.grid_step, GRIDS)):
            row = ttk.Frame(box)
            row.pack(fill="x", pady=1)
            ttk.Label(row, text=label, width=9).pack(side="left")
            c = ttk.Combobox(row, textvariable=var, values=[v[0] for v in values], width=8, state="readonly")
            c.pack(side="left")
            c.bind("<<ComboboxSelected>>", lambda e: self.redraw())
        self.readonly_note = ttk.Label(tools, text="", foreground="#a33", wraplength=260)
        self.readonly_note.pack(anchor="w", pady=6)

        # ---- palette
        pal = ttk.Frame(left, padding=6)
        left.add(pal, text="Paleta")
        self.category = tk.StringVar(value="Budynki gry")
        c = ttk.Combobox(pal, textvariable=self.category, state="readonly",
                         values=["Budynki gry", "Meble gry", "Własne modele", "Punkty i strefy"])
        c.pack(fill="x")
        c.bind("<<ComboboxSelected>>", lambda e: self.fill_palette())
        self.search = tk.StringVar()
        e = ttk.Entry(pal, textvariable=self.search)
        e.pack(fill="x", pady=4)
        self.search.trace_add("write", lambda *a: self.fill_palette())
        self.palette = tk.Listbox(pal, activestyle="none", exportselection=False)
        self.palette.pack(fill="both", expand=True)
        self.palette.bind("<<ListboxSelect>>", self.palette_chosen)
        ttk.Button(pal, text="Dodaj własny model (.glb)…", command=self.add_model).pack(fill="x", pady=4)
        self.palette_note = ttk.Label(pal, text="", foreground="#666", wraplength=260)
        self.palette_note.pack(anchor="w")
        self.palette_rows = []

        # ---- layers and filters
        lay = ttk.Frame(left, padding=6)
        left.add(lay, text="Warstwy")
        self.layer_tree = ttk.Treeview(lay, columns=("vis", "lock", "srv", "n"), height=8, selectmode="browse")
        self.layer_tree.heading("#0", text="Warstwa")
        for col, text, wd in (("vis", "Widać", 44), ("lock", "Blok.", 40), ("srv", "Serwer", 48), ("n", "Ile", 40)):
            self.layer_tree.heading(col, text=text)
            self.layer_tree.column(col, width=wd, anchor="center")
        self.layer_tree.column("#0", width=110)
        self.layer_tree.pack(fill="x")
        self.layer_tree.bind("<Button-1>", self.layer_click)
        row = ttk.Frame(lay)
        row.pack(fill="x", pady=4)
        for text, cmd in (("Dodaj", self.layer_add), ("Nazwa", self.layer_rename), ("Usuń", self.layer_delete),
                          ("↑", lambda: self.layer_move(-1)), ("↓", lambda: self.layer_move(1))):
            ttk.Button(row, text=text, command=cmd, width=6 if len(text) > 1 else 3).pack(side="left", padx=1)
        ttk.Button(lay, text="Przenieś zaznaczone do wybranej warstwy", command=self.layer_take).pack(fill="x")
        ttk.Label(lay, text="Nowe obiekty trafiają do wybranej warstwy. „Serwer”: wył. = szkic, serwer go pomija.",
                  foreground="#666", wraplength=260).pack(anchor="w", pady=4)
        box = ttk.LabelFrame(lay, text="Filtry: pokazuj", padding=6)
        box.pack(fill="x")
        self.filters = {}
        for kind, info in TYPES.items():
            v = tk.BooleanVar(value=True)
            self.filters[kind] = v
            ttk.Checkbutton(box, text=info["name"], variable=v, command=self.redraw).pack(anchor="w")
        self.current_layer = "base"
        left.select(0)

        # ---- the canvas
        self.canvas = tk.Canvas(centre, background="#202024", highlightthickness=0, cursor="crosshair")
        self.canvas.pack(fill="both", expand=True)
        self.status = tk.StringVar(value="")
        ttk.Label(centre, textvariable=self.status, anchor="w", padding=(6, 2)).pack(fill="x")
        c = self.canvas
        c.bind("<Configure>", self.resized)
        c.bind("<Motion>", self.motion)
        c.bind("<ButtonPress-1>", self.press)
        c.bind("<B1-Motion>", self.drag_motion)
        c.bind("<ButtonRelease-1>", self.release)
        for b in ("<ButtonPress-2>", "<ButtonPress-3>"):
            c.bind(b, self.pan_start)
        for b in ("<B2-Motion>", "<B3-Motion>"):
            c.bind(b, self.pan_move)
        c.bind("<MouseWheel>", self.wheel)
        c.bind("<Button-4>", lambda e: self.wheel(e, 120))
        c.bind("<Button-5>", lambda e: self.wheel(e, -120))
        keys = {"<Delete>": self.delete, "<Control-z>": self.do_undo, "<Control-y>": self.do_redo,
                "<Control-d>": self.duplicate, "<Control-c>": self.copy, "<Control-v>": self.paste,
                "<Control-a>": self.select_all, "<Home>": self.fit, "<f>": self.frame_selection,
                "<F3>": self.preview_3d, "<F7>": self.check, "<F5>": self.export_server, "<Control-s>": self.save,
                "<Control-n>": self.new_dialog, "<Control-o>": self.open_dialog, "<q>": lambda: self.rotate(-1),
                "<e>": lambda: self.rotate(1), "<plus>": lambda: self.resize(1.1), "<minus>": lambda: self.resize(1 / 1.1),
                "<equal>": lambda: self.resize(1.1), "<Escape>": self.escape}
        for key, fn in keys.items():
            if key.startswith("<Control-") or key.startswith("<F") and len(key) <= 5:
                # everywhere in the window, but not while a field is being typed into (Ctrl+C/V/A/Z there are its own)
                r.bind(key, lambda e, fn=fn: None if isinstance(e.widget, (tk.Entry, ttk.Entry)) else (fn(), "break")[1])
            else:
                c.bind(key, lambda e, fn=fn: (fn(), "break")[1])
        for key, label, hot in TOOLS:
            c.bind(f"<Key-{hot.lower()}>", lambda e, k=key: self.set_tool(k))
        for name, (dx, dy) in {"Left": (-1, 0), "Right": (1, 0), "Up": (0, 1), "Down": (0, -1)}.items():
            c.bind(f"<{name}>", lambda e, d=(dx, dy): self.nudge(*d, 1))
            c.bind(f"<Shift-{name}>", lambda e, d=(dx, dy): self.nudge(*d, 10))
        c.bind("<KeyPress-space>", lambda e: setattr(self, "space", True))
        c.bind("<KeyRelease-space>", lambda e: setattr(self, "space", False))

        # ---- properties
        ttk.Label(right, text="Właściwości", font=("Segoe UI", 11, "bold"), padding=(6, 6)).pack(anchor="w")
        self.props = ttk.Frame(right, padding=6)
        self.props.pack(fill="both", expand=True)
        self.problems = tk.Listbox(right, height=8)
        ttk.Label(right, text="Uwagi (Mapa > Sprawdź, F7)", padding=(6, 0)).pack(anchor="w")
        self.problems.pack(fill="x", padx=6, pady=(0, 6))
        self.problems.bind("<<ListboxSelect>>", self.problem_chosen)
        self.problem_ids = []

    def _scale(self, parent, label, var, lo, hi):
        row = ttk.Frame(parent)
        row.pack(fill="x")
        ttk.Label(row, text=label, width=13).pack(side="left")
        ttk.Scale(row, from_=lo, to=hi, variable=var, orient="horizontal").pack(side="left", fill="x", expand=True)
        value = ttk.Label(row, width=5)
        value.pack(side="left")
        var.trace_add("write", lambda *a: value.config(text=fmt(round(var.get(), 2))))
        value.config(text=fmt(var.get()))

    # ------------------------------------------------------------ the document
    def new_doc(self, doc, fit=True):
        self.doc = doc
        self.selection.clear()
        self.undo.clear()
        self.redo.clear()
        self.current_layer = doc.layers[0]["id"]
        self.things, self.thing_cells = [], {}
        if doc.mode == "game":
            self.things = self.catalog.things_of(doc.game_map)
            for n, (layer, x, y, z) in enumerate(self.things):
                self.thing_cells.setdefault((int(x // 5000), int(y // 5000)), []).append(n)
        self.rebuild_base()
        self.fill_layers()
        self.fill_palette()
        self.show_props()
        self.tool_changed()
        self.title()
        if fit:
            self._fit_pending = True
            self.fit()

    def resized(self, e=None):
        if getattr(self, "_fit_pending", False) and self.canvas.winfo_width() > 300:
            self.fit()
        else:
            self.redraw()

    def title(self):
        d = self.doc
        mode = "teren własny" if d.mode == "custom" else f"mapa gry {d.game_map}"
        name = os.path.basename(d.path) if d.path else "(niezapisana)"
        self.root.title(f"Edytor map MDMP – {d.name} [{mode}] – {name}{' *' if d.dirty else ''}")

    def push_undo(self, terrain=False):
        snap = self.doc.snapshot()
        if terrain and self.doc.terrain and not self.doc.terrain.readonly:
            snap["terrain"] = self.doc.terrain.copy_state()
        self.undo.append(snap)
        if len(self.undo) > 100:
            # the terrain's copies are big: the oldest ones lose them first
            self.undo.pop(0)
        terrain_kept = [s for s in self.undo if "terrain" in s]
        for s in terrain_kept[:-self.terrain_undo_depth()]:
            del s["terrain"]
        self.redo.clear()
        self.doc.dirty = True
        self.title()

    def terrain_undo_depth(self):
        """how many steps back the terrain keeps: 30, fewer on a big map (about 512 MB of copies at most; a map of
        2049 x 2049 vertices takes 34 MB a copy, of 4097 x 4097 134 MB)"""
        t = self.doc.terrain if self.doc else None
        if not t:
            return 30
        return max(3, min(30, (512 << 20) // (8 * t.w * t.h)))

    def _swap(self, src, dst):
        if not src:
            return
        snap = src.pop()
        mine = self.doc.snapshot()
        if "terrain" in snap:
            mine["terrain"] = self.doc.terrain.copy_state()
            self.doc.terrain.set_state(snap["terrain"])
        dst.append(mine)
        self.doc.restore(snap)
        self.selection &= {o["id"] for o in self.doc.objects}
        if "terrain" in snap:
            self.rebuild_base()
        self.fill_layers()
        self.show_props()
        self.redraw()

    def do_undo(self):
        self._swap(self.undo, self.redo)

    def do_redo(self):
        self._swap(self.redo, self.undo)

    # ------------------------------------------------------------ the terrain's picture
    def rebuild_base(self, rect=None):
        for view in self.views:
            view.terrain_changed(rect)
        d = self.doc
        if not d or not d.terrain:
            self.base = None
            return self.redraw()
        t = d.terrain
        if rect is None:
            d._range = t.range()
            self.base = tk.PhotoImage(width=t.w, height=t.h)
            rect = (0, 0, t.w - 1, t.h - 1)
            self.root.config(cursor="watch")
            self.root.update_idletasks()
        ix0, iy0, ix1, iy1 = rect
        # a band of strips, so a big map does not make one huge picture in memory
        band = max(1, 200000 // (ix1 - ix0 + 1))
        for top in range(iy1, iy0 - 1, -band):
            bottom = max(iy0, top - band + 1)
            w, h, rgb = render.terrain_rgb(d, ix0, bottom, ix1, top, self.show_contours.get())
            ppm = b"P6 %d %d 255\n" % (w, h) + bytes(rgb)
            part = tk.PhotoImage(data=ppm, format="ppm")
            self.base.tk.call(self.base, "copy", part, "-to", ix0, t.h - 1 - top)
        self.root.config(cursor="")
        self.redraw()

    # ------------------------------------------------------------ view
    @property
    def ppv(self):
        return ZOOMS[self.zoom]

    @property
    def s(self):
        """pixels a centimetre"""
        return self.ppv / (self.doc.terrain.cell if self.doc and self.doc.terrain else 200.0)

    def to_screen(self, x, y):
        return (x - self.vx) * self.s, (self.vy - y) * self.s

    def to_world(self, sx, sy):
        return self.vx + sx / self.s, self.vy - sy / self.s

    def fit(self):
        t = self.doc.terrain if self.doc else None
        if not t:
            return
        cw, ch = max(200, self.canvas.winfo_width()), max(200, self.canvas.winfo_height())
        want = min(cw / t.w, ch / t.h)
        self.zoom = max([i for i, z in enumerate(ZOOMS) if z <= want] or [0])
        cx, cy = t.x0 + t.width_cm / 2, t.y0 + t.height_cm / 2
        self.vx, self.vy = cx - cw / 2 / self.s, cy + ch / 2 / self.s
        self.redraw()

    def centre_on(self, x, y):
        self._fit_pending = False
        cw, ch = self.canvas.winfo_width(), self.canvas.winfo_height()
        self.vx, self.vy = x - cw / 2 / self.s, y + ch / 2 / self.s
        self.redraw()

    def frame_selection(self):
        objs = [o for o in self.doc.objects if o["id"] in self.selection]
        if objs:
            self.centre_on(sum(o["x"] for o in objs) / len(objs), sum(o["y"] for o in objs) / len(objs))

    def redraw(self):
        for view in self.views:
            view.request()
        c = self.canvas
        c.delete("all")
        if not self.doc or not self.doc.terrain:
            return
        t = self.doc.terrain
        cw, ch = c.winfo_width(), c.winfo_height()
        if cw < 2:
            return
        z = self.ppv
        if self.view is None or self.view.width() != cw + 2 * MARGIN or self.view.height() != ch + 2 * MARGIN:
            self.view = tk.PhotoImage(width=cw + 2 * MARGIN, height=ch + 2 * MARGIN)
        self.view.blank()
        # the picture's column of vertex ix, row of vertex iy: ix, t.h - 1 - iy
        left_x, top_y = self.to_world(0, 0)
        right_x, bottom_y = self.to_world(cw, ch)
        fx0, fy_top = t.to_cell(left_x, top_y)
        fx1, fy_bottom = t.to_cell(right_x, bottom_y)
        if z >= 1:
            zi = int(z)
            px0 = max(0, int(math.floor(fx0 + 0.5)) - 1)
            px1 = min(t.w - 1, int(math.ceil(fx1 + 0.5)) + 1)
            py0 = max(0, int(math.floor(t.h - 1 - fy_top + 0.5)) - 1)
            py1 = min(t.h - 1, int(math.ceil(t.h - 1 - fy_bottom + 0.5)) + 1)
            if px0 <= px1 and py0 <= py1:
                sx, sy = self.to_screen(*t.to_world(px0, t.h - 1 - py0))
                to_x, to_y = int(round(sx - zi / 2)) + MARGIN, int(round(sy - zi / 2)) + MARGIN
                cut_x, cut_y = max(0, (-to_x + zi - 1) // zi), max(0, (-to_y + zi - 1) // zi)
                px0, py0, to_x, to_y = px0 + cut_x, py0 + cut_y, to_x + cut_x * zi, to_y + cut_y * zi
                if px0 <= px1 and py0 <= py1:
                    self.view.tk.call(self.view, "copy", self.base, "-from", px0, py0, px1 + 1, py1 + 1,
                                      "-to", to_x, to_y, "-zoom", zi, zi)
        else:
            si = int(round(1 / z))
            px0 = max(0, int(math.floor(fx0)) // si * si)
            py0 = max(0, int(math.floor(t.h - 1 - fy_top)) // si * si)
            px1, py1 = min(t.w, int(fx1) + si), min(t.h, int(t.h - 1 - fy_bottom) + si)
            if px0 < px1 and py0 < py1:
                sx, sy = self.to_screen(*t.to_world(px0, t.h - 1 - py0))
                self.view.tk.call(self.view, "copy", self.base, "-from", px0, py0, px1, py1,
                                  "-to", max(0, int(round(sx)) + MARGIN), max(0, int(round(sy)) + MARGIN),
                                  "-subsample", si, si)
        c.create_image(-MARGIN, -MARGIN, image=self.view, anchor="nw")
        self.draw_grid(cw, ch)
        self.draw_things(cw, ch)
        self.draw_objects(cw, ch)
        self.draw_overlay()

    def draw_grid(self, cw, ch):
        if not self.show_grid.get():
            return
        step = dict(GRIDS)[self.grid_step.get()]
        while step * self.s < 24:
            step *= 2
        x0, y1 = self.to_world(0, 0)
        x1, y0 = self.to_world(cw, ch)
        x = math.floor(x0 / step) * step
        while x <= x1:
            sx = self.to_screen(x, 0)[0]
            major = abs(x) < 1 or (x / step) % 10 == 0
            self.canvas.create_line(sx, 0, sx, ch, fill="#ffffff" if major else "#c8c8c8",
                                    stipple="" if major else "gray25")
            x += step
        y = math.floor(y0 / step) * step
        while y <= y1:
            sy = self.to_screen(0, y)[1]
            major = abs(y) < 1 or (y / step) % 10 == 0
            self.canvas.create_line(0, sy, cw, sy, fill="#ffffff" if major else "#c8c8c8",
                                    stipple="" if major else "gray25")
            y += step

    def draw_things(self, cw, ch):
        if not self.things or not self.show_things.get() or self.s * 100 < 1.5:
            return
        x0, y1 = self.to_world(0, 0)
        x1, y0 = self.to_world(cw, ch)
        cleared = [o for o in self.doc.objects if o["type"] in ("clear", "remove", "building")
                   and self.visible(o)]
        drawn = 0
        r = max(1.5, min(5, 150 * self.s))
        for cx in range(int(x0 // 5000), int(x1 // 5000) + 1):
            for cy in range(int(y0 // 5000), int(y1 // 5000) + 1):
                for n in self.thing_cells.get((cx, cy), ()):
                    layer, x, y, z = self.things[n]
                    if not (x0 <= x <= x1 and y0 <= y <= y1):
                        continue
                    drawn += 1
                    if drawn > 8000:
                        return
                    sx, sy = self.to_screen(x, y)
                    use = self.catalog.layers.get(layer, {}).get("use")
                    gone = any(self.covers(o, x, y) for o in cleared)
                    colour = "#d04030" if gone else THING_COLOURS.get(use, "#6fa04f")
                    self.canvas.create_oval(sx - r, sy - r, sx + r, sy + r, fill=colour, outline="")

    @staticmethod
    def covers(o, x, y):
        if o["type"] == "remove":
            return math.hypot(x - o["x"], y - o["y"]) <= o.get("radius", 60)
        hx, hy = o.get("hx", 0), o.get("hy", 0)
        if o["type"] == "building":
            if not o.get("clear", True):
                return False
            hx, hy = hx + 100, hy + 100
        a = math.radians(o.get("yaw", 0))
        dx, dy = x - o["x"], y - o["y"]
        return abs(dx * math.cos(a) + dy * math.sin(a)) <= hx and abs(-dx * math.sin(a) + dy * math.cos(a)) <= hy

    def visible(self, o):
        layer = self.doc.layer(o.get("layer"))
        return (layer is None or layer.get("visible", True)) and self.filters.get(o["type"], tk.BooleanVar(value=True)).get()

    def shape_points(self, o, hx, hy):
        a = math.radians(o.get("yaw", 0))
        c, s = math.cos(a), math.sin(a)
        pts = []
        for u, v in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            pts.extend(self.to_screen(o["x"] + u * hx * c - v * hy * s, o["y"] + u * hx * s + v * hy * c))
        return pts

    def draw_objects(self, cw, ch):
        c = self.canvas
        labels = self.show_labels.get() and self.s * 100 > 0.4
        for o in self.doc.objects:
            if not self.visible(o):
                continue
            sx, sy = self.to_screen(o["x"], o["y"])
            reach = max(o.get("hx", 0), o.get("hy", 0), o.get("radius", 0), 300) * 1.5 * self.s
            if sx < -reach or sy < -reach or sx > cw + reach or sy > ch + reach:
                continue
            kind = o["type"]
            colour = "#%02x%02x%02x" % render.TYPE_COLOURS.get(kind, (255, 255, 255))
            selected = o["id"] in self.selection
            outline = "#ffff00" if selected else colour
            width = 3 if selected else 2
            tag = f"o{o['id']}"
            if kind in ("building", "clear"):
                pts = self.shape_points(o, o["hx"], o["hy"])
                c.create_polygon(*pts, outline=outline, width=width, tags=tag,
                                 fill="" if kind == "clear" else colour, stipple="gray25" if kind == "building" else "",
                                 dash=(6, 3) if kind == "clear" else None)
            elif kind in ("place", "protect", "remove"):
                r = o["radius"] * self.s
                c.create_oval(sx - r, sy - r, sx + r, sy + r, outline=outline, width=width, tags=tag,
                              dash=(4, 4) if kind != "remove" else None)
                c.create_oval(sx - 3, sy - 3, sx + 3, sy + 3, fill=colour, outline="", tags=tag)
            elif kind == "furniture" or kind == "model":
                size = max(5, 60 * self.s) if kind == "furniture" else max(7, 150 * self.s * o.get("scale", 1))
                pts = self.shape_points(o, size / self.s, size / self.s)
                c.create_polygon(*pts, outline=outline, width=width, fill=colour, stipple="gray50", tags=tag)
            elif kind == "spawn":
                c.create_oval(sx - 8, sy - 8, sx + 8, sy + 8, outline=outline, width=width, tags=tag)
                c.create_text(sx, sy, text="S", fill=colour, font=("Segoe UI", 9, "bold"), tags=tag)
            elif kind == "marker":
                c.create_polygon(sx, sy, sx - 7, sy - 14, sx + 7, sy - 14, fill=colour, outline=outline, tags=tag)
            if "yaw" in o and kind in ("building", "furniture", "model", "spawn"):
                a = math.radians(o["yaw"])
                ln = max(14, (o.get("hx", 0) * self.s) + 8)
                c.create_line(sx, sy, sx + ln * math.cos(a), sy - ln * math.sin(a), fill=outline, width=2,
                              arrow="last", tags=tag)
            if labels or selected:
                text = self.label_of(o)
                if text:
                    c.create_text(sx + 10, sy - 10, text=text, anchor="sw", fill="#ffffff",
                                  font=("Segoe UI", 8), tags=tag)

    def label_of(self, o):
        kind = o["type"]
        if kind == "building":
            return self.catalog.buildings.get(o["row"], {}).get("name", o["row"])
        if kind == "furniture":
            return self.catalog.furniture.get(o["row"], {}).get("name", o["row"])
        if kind == "model":
            return o.get("file", "")
        if kind == "place":
            return o.get("name", "")
        if kind == "marker":
            return o.get("label", "")
        if kind == "spawn":
            return "Start"
        return ""

    def draw_overlay(self):
        d = self.drag
        if not d:
            return
        if d["kind"] == "box":
            self.canvas.create_rectangle(*d["from"], *d["to"], outline="#ffff00", dash=(3, 3))
        elif d["kind"] == "measure":
            (x0, y0), (x1, y1) = d["from"], d["to"]
            self.canvas.create_line(x0, y0, x1, y1, fill="#ffff00", width=2, arrow="both")
        elif d["kind"] == "area":
            self.canvas.create_rectangle(*d["from"], *d["to"], outline="#ff5050", dash=(6, 3), width=2)

    # ------------------------------------------------------------ snapping
    def snapped(self, x, y):
        step = dict(SNAPS)[self.snap.get()]
        if step:
            x, y = round(x / step) * step, round(y / step) * step
        return float(x), float(y)

    def snap_angle(self, yaw):
        step = dict(ANGLES)[self.angle.get()]
        if step:
            yaw = round(yaw / step) * step
        return float((yaw + 180) % 360 - 180)

    # ------------------------------------------------------------ the mouse
    def motion(self, e):
        if not self.doc or not self.doc.terrain:
            return
        x, y = self.to_world(e.x, e.y)
        t = self.doc.terrain
        z = t.height_at(x, y)
        slope = t.slope_at(x, y)
        parts = [f"x {x:.0f}  y {y:.0f} cm  ({x / 100:.1f} m, {y / 100:.1f} m)"]
        parts.append(f"wysokość {z / 100:.2f} m" if z is not None else "poza terenem")
        if slope is not None:
            parts.append(f"nachylenie {slope:.0f}°")
        if self.doc.water is not None and z is not None and z < self.doc.water:
            parts.append(f"pod wodą {(self.doc.water - z) / 100:.1f} m")
        parts.append(f"skala {self.ppv:g} px/{t.cell / 100:g} m")
        if self.selection:
            parts.append(f"zaznaczone: {len(self.selection)}")
        self.status.set("   |   ".join(parts))
        if self.tool.get() in SCULPT:
            self.canvas.delete("brush")
            r = self.brush_radius.get() * 100 * self.s
            self.canvas.create_oval(e.x - r, e.y - r, e.x + r, e.y + r, outline="#ffffff", tags="brush")

    def hit(self, sx, sy):
        best = None
        for o in reversed(self.doc.objects):
            if not self.visible(o):
                continue
            ox, oy = self.to_screen(o["x"], o["y"])
            kind = o["type"]
            if kind in ("building", "clear"):
                x, y = self.to_world(sx, sy)
                if self.covers(dict(o, type="clear"), x, y):
                    return o
            elif kind in ("place", "protect", "remove"):
                d = math.hypot(sx - ox, sy - oy)
                if d <= 8 or abs(d - o["radius"] * self.s) <= 5:
                    return o
            elif math.hypot(sx - ox, sy - oy) <= max(9, 60 * self.s):
                best = best or o
        return best

    def press(self, e):
        self.canvas.focus_set()
        if not self.doc or not self.doc.terrain:
            return
        x, y = self.to_world(e.x, e.y)
        tool = self.tool.get()
        if self.space:
            return self.pan_start(e)
        if tool == "select":
            o = self.hit(e.x, e.y)
            if o:
                if e.state & 1:
                    self.selection ^= {o["id"]}
                elif o["id"] not in self.selection:
                    self.selection = {o["id"]}
                layer = self.doc.layer(o.get("layer"))
                movable = [s for s in self.selection if not (self.doc.layer(self.doc.find(s).get("layer")) or {}).get("locked")]
                if not (layer or {}).get("locked") and movable:
                    self.drag = {"kind": "move", "start": (x, y), "ids": movable,
                                 "orig": {i: (self.doc.find(i)["x"], self.doc.find(i)["y"]) for i in movable},
                                 "pushed": False}
                self.show_props()
            else:
                if not e.state & 1:
                    self.selection = set()
                self.drag = {"kind": "box", "from": (e.x, e.y), "to": (e.x, e.y)}
                self.show_props()
            self.redraw()
        elif tool == "place":
            kind, row = self.palette_item
            if kind == "clear":
                self.drag = {"kind": "area", "from": (e.x, e.y), "to": (e.x, e.y)}
            else:
                self.place_at(x, y)
        elif tool == "measure":
            self.drag = {"kind": "measure", "from": (e.x, e.y), "to": (e.x, e.y)}
        elif tool in SCULPT:
            t = self.doc.terrain
            if t.readonly:
                return self.status.set("Teren mapy gry jest tylko do podglądu (Mapa > Zrób z terenu mapy gry teren własny).")
            if e.state & 4 and tool == "flatten":
                z = t.height_at(x, y)
                if z is not None:
                    self.flat_target.set(f"{z / 100:.2f}")
                return
            self.push_undo(terrain=True)
            self.drag = {"kind": "sculpt"}
            self.dab(x, y)

    def drag_motion(self, e):
        d = self.drag
        if not d:
            return
        x, y = self.to_world(e.x, e.y)
        if d["kind"] == "pan":
            return self.pan_move(e)
        if d["kind"] == "move":
            if not d["pushed"]:
                self.push_undo()
                d["pushed"] = True
            dx, dy = x - d["start"][0], y - d["start"][1]
            first = d["ids"][0]
            fx, fy = d["orig"][first]
            nx, ny = self.snapped(fx + dx, fy + dy)
            dx, dy = nx - fx, ny - fy
            for i in d["ids"]:
                o = self.doc.find(i)
                ox, oy = d["orig"][i]
                o["x"], o["y"] = ox + dx, oy + dy
                o.pop("z", None)  # a moved thing stands on the ground where it is now
            self.redraw()
        elif d["kind"] in ("box", "measure", "area"):
            d["to"] = (e.x, e.y)
            self.redraw()
            if d["kind"] == "measure":
                ax, ay = self.to_world(*d["from"])
                t = self.doc.terrain
                za, zb = t.height_at(ax, ay), t.height_at(x, y)
                dist = math.hypot(x - ax, y - ay)
                text = f"odległość {dist / 100:.2f} m"
                if za is not None and zb is not None:
                    text += f", różnica wysokości {(zb - za) / 100:+.2f} m, spadek {math.degrees(math.atan2(abs(zb - za), max(1, dist))):.1f}°"
                self.status.set(text)
        elif d["kind"] == "sculpt":
            now = time.monotonic()
            if now - self.last_dab > 0.03:
                self.last_dab = now
                self.dab(x, y)

    def release(self, e):
        d, self.drag = self.drag, None
        if not d:
            return
        if d["kind"] == "box":
            (x0, y0), (x1, y1) = d["from"], d["to"]
            if abs(x1 - x0) > 3 or abs(y1 - y0) > 3:
                for o in self.doc.objects:
                    sx, sy = self.to_screen(o["x"], o["y"])
                    if self.visible(o) and min(x0, x1) <= sx <= max(x0, x1) and min(y0, y1) <= sy <= max(y0, y1):
                        self.selection.add(o["id"])
            self.show_props()
        elif d["kind"] == "area":
            (ax, ay), (bx, by) = self.to_world(*d["from"]), self.to_world(*d["to"])
            (ax, ay), (bx, by) = self.snapped(ax, ay), self.snapped(bx, by)
            if abs(bx - ax) >= 100 and abs(by - ay) >= 100:
                self.push_undo()
                o = self.doc.add(new_object("clear", (ax + bx) / 2, (ay + by) / 2, layer=self.current_layer,
                                            hx=abs(bx - ax) / 2, hy=abs(by - ay) / 2))
                self.selection = {o["id"]}
                self.fill_layers()
                self.show_props()
        elif d["kind"] == "move" and d["pushed"]:
            self.show_props()
        elif d["kind"] == "sculpt":
            self.doc._range = self.doc.terrain.range()
            self.doc.dirty = True
            self.title()
        self.redraw()

    def dab(self, x, y):
        t = self.doc.terrain
        tool = self.tool.get()
        radius = self.brush_radius.get() * 100
        strength = self.brush_strength.get()
        hard = self.brush_hard.get()
        if tool == "paint":
            rect = t.paint_ground(self.ground.get(), x, y, radius, strength / 200.0, hard)
        elif tool in ("smooth", "flatten"):
            try:
                target = float(self.flat_target.get().replace(",", ".")) * 100
            except ValueError:
                target = 0.0
            rect = t.sculpt(tool, x, y, radius, strength / 200.0, target, hard)
        else:
            rect = t.sculpt(tool, x, y, radius, strength, 0.0, hard)
        if rect:
            ix0, iy0, ix1, iy1 = rect
            # the shading of the edge's neighbours changes too
            self.rebuild_base((max(0, ix0 - 1), max(0, iy0 - 1), min(t.w - 1, ix1 + 1), min(t.h - 1, iy1 + 1)))

    def pan_start(self, e):
        self._fit_pending = False
        self.drag = {"kind": "pan", "at": (e.x, e.y), "view": (self.vx, self.vy)}

    def pan_move(self, e):
        d = self.drag
        if not d or d["kind"] != "pan":
            return
        self.vx = d["view"][0] - (e.x - d["at"][0]) / self.s
        self.vy = d["view"][1] + (e.y - d["at"][1]) / self.s
        self.redraw()

    def wheel(self, e, delta=None):
        delta = delta if delta is not None else e.delta
        up = delta > 0
        if e.state & 4 and self.selection:  # Ctrl: turn
            return self.rotate(1 if up else -1, fine=bool(e.state & 1))
        if e.state & 0x20000 or (e.state & 1 and self.tool.get() == "select" and self.selection):  # Alt / Shift: size
            return self.resize(1.1 if up else 1 / 1.1)
        if e.state & 1 and self.tool.get() in SCULPT:
            self.brush_radius.set(max(1, min(200, self.brush_radius.get() * (1.15 if up else 1 / 1.15))))
            return self.motion(e)
        self._fit_pending = False
        x, y = self.to_world(e.x, e.y)
        self.zoom = max(0, min(len(ZOOMS) - 1, self.zoom + (1 if up else -1)))
        self.vx, self.vy = x - e.x / self.s, y + e.y / self.s
        self.redraw()

    # ------------------------------------------------------------ objects
    def place_at(self, x, y):
        kind, row = self.palette_item
        x, y = self.snapped(x, y)
        if not self.doc.terrain.inside(x, y):
            return self.status.set("Poza mapą.")
        layer = self.current_layer
        if (self.doc.layer(layer) or {}).get("locked"):
            return self.status.set("Wybrana warstwa jest zablokowana.")
        fields = {}
        if kind == "building":
            fields["row"] = row
            half = self.catalog.buildings.get(row, {}).get("half")
            if half:
                fields["hx"], fields["hy"] = float(half[0]), float(half[1])
        elif kind == "furniture":
            fields["row"] = row
        elif kind == "model":
            fields["file"] = row
        elif kind == "remove" and self.things:
            # onto the nearest of the game's things within 3 m
            best, at = 300.0, None
            for n in self.thing_cells.get((int(x // 5000), int(y // 5000)), ()):
                _, tx, ty, _ = self.things[n]
                d = math.hypot(tx - x, ty - y)
                if d < best:
                    best, at = d, (tx, ty)
            if at:
                x, y = float(at[0]), float(at[1])
        if kind == "spawn" and any(o["type"] == "spawn" for o in self.doc.objects):
            self.status.set("Uwaga: mapa ma już start; liczy się pierwszy.")
        self.push_undo()
        o = self.doc.add(new_object(kind, x, y, layer=layer, **fields))
        self.selection = {o["id"]}
        self.fill_layers()
        self.show_props()
        self.redraw()

    def selected(self):
        return [o for o in self.doc.objects if o["id"] in self.selection]

    def editable(self):
        return [o for o in self.selected() if not (self.doc.layer(o.get("layer")) or {}).get("locked")]

    def delete(self):
        objs = self.editable()
        if not objs:
            return
        self.push_undo()
        self.doc.remove([o["id"] for o in objs])
        self.selection.clear()
        self.fill_layers()
        self.show_props()
        self.redraw()

    def copy(self):
        self.clipboard = [dict(o) for o in self.selected()]

    def paste(self, at=None):
        if not self.clipboard:
            return
        px = self.canvas.winfo_pointerx() - self.canvas.winfo_rootx()
        py = self.canvas.winfo_pointery() - self.canvas.winfo_rooty()
        x, y = at or self.snapped(*self.to_world(px, py))
        cx = sum(o["x"] for o in self.clipboard) / len(self.clipboard)
        cy = sum(o["y"] for o in self.clipboard) / len(self.clipboard)
        self.push_undo()
        new = set()
        for o in self.clipboard:
            o = dict(o)
            o["x"], o["y"] = o["x"] - cx + x, o["y"] - cy + y
            o.pop("z", None)
            o["layer"] = self.current_layer
            new.add(self.doc.add(o)["id"])
        self.selection = new
        self.fill_layers()
        self.show_props()
        self.redraw()

    def duplicate(self):
        objs = self.selected()
        if not objs:
            return
        self.copy()
        step = max(100.0, dict(SNAPS)[self.snap.get()])
        cx = sum(o["x"] for o in objs) / len(objs)
        cy = sum(o["y"] for o in objs) / len(objs)
        self.paste((cx + step * 3, cy - step * 3))

    def select_all(self):
        self.selection = {o["id"] for o in self.doc.objects if self.visible(o)}
        self.show_props()
        self.redraw()

    def escape(self):
        self.selection.clear()
        self.drag = None
        self.set_tool("select")
        self.show_props()
        self.redraw()

    def nudge(self, dx, dy, times):
        objs = self.editable()
        if not objs:
            return
        step = (dict(SNAPS)[self.snap.get()] or 10) * times
        self.push_undo()
        for o in objs:
            o["x"] += dx * step
            o["y"] += dy * step
        self.show_props()
        self.redraw()

    def rotate(self, direction, fine=False):
        objs = [o for o in self.editable() if "yaw" in o]
        if not objs:
            return
        step = 1 if fine else (dict(ANGLES)[self.angle.get()] or 15)
        self.push_undo()
        if len(objs) > 1:  # a group turns about its middle
            cx = sum(o["x"] for o in objs) / len(objs)
            cy = sum(o["y"] for o in objs) / len(objs)
            a = math.radians(direction * step)
            for o in objs:
                dx, dy = o["x"] - cx, o["y"] - cy
                o["x"], o["y"] = cx + dx * math.cos(a) - dy * math.sin(a), cy + dx * math.sin(a) + dy * math.cos(a)
        for o in objs:
            o["yaw"] = self.snap_angle(o["yaw"] + direction * step) if not fine else float(
                (o["yaw"] + direction + 180) % 360 - 180)
        self.show_props()
        self.redraw()

    def resize(self, factor):
        objs = self.editable()
        if not objs:
            return
        self.push_undo()
        for o in objs:
            for key in SIZED.get(o["type"], ()):
                o[key] = max(10.0, round(o[key] * factor, 1))
            if o["type"] == "model":
                o["scale"] = round(max(0.05, min(50.0, o.get("scale", 1.0) * factor)), 3)
        self.show_props()
        self.redraw()

    def drop_to_ground(self):
        objs = self.editable()
        if objs:
            self.push_undo()
            for o in objs:
                o.pop("z", None)
            self.show_props()

    def flatten_under(self):
        t = self.doc.terrain
        objs = [o for o in self.editable() if o["type"] in ("building", "model", "furniture")]
        if not objs or t.readonly:
            return messagebox.showinfo("Spłaszcz", "Zaznacz budynki na terenie własnym mapy.")
        self.push_undo(terrain=True)
        for o in objs:
            z = t.height_at(o["x"], o["y"])
            hx, hy = (o.get("hx", 150), o.get("hy", 150)) if o["type"] == "building" else (150, 150)
            if z is not None:
                t.flatten_rect(o["x"], o["y"], hx + 50, hy + 50, o.get("yaw", 0), z)
        self.rebuild_base()

    # ------------------------------------------------------------ the properties panel
    def show_props(self):
        for w in self.props.winfo_children():
            w.destroy()
        objs = self.selected()
        p = self.props
        if not objs:
            d = self.doc
            if not d:
                return
            t = d.terrain
            lines = [f"Mapa: {d.name}", f"Mapa gry na serwerze: {d.game_map}",
                     "Teren: własny" if d.mode == "custom" else "Teren: mapy gry (tylko obiekty)"]
            if t:
                lo, hi = getattr(d, "_range", None) or t.range()
                lines += [f"Rozmiar: {t.width_cm / 100:.0f} × {t.height_cm / 100:.0f} m, co {t.cell / 100:g} m",
                          f"Wysokości: {lo / 100:.1f} … {hi / 100:.1f} m",
                          f"Woda: {d.water / 100:.1f} m" if d.water is not None else "Woda: brak"]
            lines.append(f"Obiektów: {len(d.objects)}")
            for line in lines:
                ttk.Label(p, text=line).pack(anchor="w")
            ttk.Label(p, text="\nKliknij obiekt, by go edytować. Kółko: przybliż; prawy lub środkowy przycisk: przesuń "
                              "widok; Ctrl+kółko: obróć; Shift+kółko: rozmiar.", wraplength=270,
                      foreground="#666").pack(anchor="w")
            return
        if len(objs) > 1:
            ttk.Label(p, text=f"Zaznaczone: {len(objs)} obiektów").pack(anchor="w")
            kinds = {}
            for o in objs:
                kinds[o["type"]] = kinds.get(o["type"], 0) + 1
            for k, n in kinds.items():
                ttk.Label(p, text=f"  {TYPES[k]['name']}: {n}").pack(anchor="w")
            ttk.Label(p, text="\nQ/E obraca grupę, strzałki przesuwają, Del usuwa, Ctrl+D powiela.",
                      wraplength=270, foreground="#666").pack(anchor="w")
            return
        o = objs[0]
        self.prop_vars = {}
        locked = (self.doc.layer(o.get("layer")) or {}).get("locked")
        ttk.Label(p, text=f"{TYPES[o['type']]['name']}  #{o['id']}", font=("Segoe UI", 10, "bold")).pack(anchor="w")
        if TYPES[o["type"]]["needs"] == "client":
            ttk.Label(p, text="Wymaga klienta z terenem i modelami serwera.", foreground="#a60").pack(anchor="w")
        grid = ttk.Frame(p)
        grid.pack(fill="x", pady=4)
        rows = [("layer", "Warstwa"), ("x", "X (cm)"), ("y", "Y (cm)"), ("z", "Z (cm, puste = grunt)")]
        names = {"row": "Wiersz gry", "yaw": "Obrót (°)", "pitch": "Pochylenie (°)", "roll": "Przechył (°)",
                 "scale": "Skala", "hx": "Pół szer. X (cm)", "hy": "Pół szer. Y (cm)", "radius": "Promień (cm)",
                 "name": "Nazwa", "label": "Podpis", "prompt": "Podpowiedź [E]", "text": "Tekst po [E]",
                 "range": "Zasięg [E] (cm)", "built": "Zbudowane", "clear": "Usuń rzeczy gry pod nim",
                 "collision": "Kolizja", "file": "Plik modelu"}
        rows += [(k, names.get(k, k)) for k in TYPES[o["type"]]["fields"]]
        for n, (key, label) in enumerate(rows):
            ttk.Label(grid, text=label).grid(row=n, column=0, sticky="w", pady=1)
            value = o.get(key)
            if isinstance(TYPES[o["type"]]["fields"].get(key), bool):
                var = tk.BooleanVar(value=bool(value))
                w = ttk.Checkbutton(grid, variable=var, command=self.apply_props)
            else:
                var = tk.StringVar(value="" if value is None else fmt(value))
                if key == "layer":
                    w = ttk.Combobox(grid, textvariable=var, values=[l["id"] for l in self.doc.layers], width=18,
                                     state="readonly")
                    w.bind("<<ComboboxSelected>>", lambda e: self.apply_props())
                elif key == "row":
                    rows_of = sorted(self.catalog.buildings if o["type"] == "building" else self.catalog.furniture)
                    w = ttk.Combobox(grid, textvariable=var, values=rows_of, width=18)
                    w.bind("<<ComboboxSelected>>", lambda e: self.apply_props())
                elif key == "built":
                    w = ttk.Combobox(grid, textvariable=var, values=["all", "frame", "none"], width=18)
                    w.bind("<<ComboboxSelected>>", lambda e: self.apply_props())
                elif key == "file":
                    w = ttk.Combobox(grid, textvariable=var, values=sorted(self.doc.models), width=18)
                    w.bind("<<ComboboxSelected>>", lambda e: self.apply_props())
                else:
                    w = ttk.Entry(grid, textvariable=var, width=20)
                w.bind("<Return>", lambda e: self.apply_props())
                w.bind("<FocusOut>", lambda e: self.apply_props())
            if locked:
                w.state(["disabled"])
            w.grid(row=n, column=1, sticky="we", padx=4)
            self.prop_vars[key] = var
        t = self.doc.terrain
        z = t.height_at(o["x"], o["y"]) if t else None
        slope = t.slope_at(o["x"], o["y"]) if t else None
        info = []
        if z is not None:
            info.append(f"Grunt: {z / 100:.2f} m" + (f", nachylenie {slope:.0f}°" if slope is not None else ""))
        if o["type"] == "building":
            half = self.catalog.buildings.get(o["row"], {}).get("half")
            info.append(f"Wymiary z katalogu: {half[0] * 2 / 100:.1f} × {half[1] * 2 / 100:.1f} m" if half
                        else "Wymiarów nie ma w katalogu serwera: podaj je.")
        if o["type"] in ("building", "furniture") and o.get("scale", 1) != 1:
            info.append("Gra nie skaluje swoich budynków ani mebli.")
        for line in info:
            ttk.Label(p, text=line, foreground="#555", wraplength=270).pack(anchor="w")
        row = ttk.Frame(p)
        row.pack(fill="x", pady=6)
        ttk.Button(row, text="Zastosuj", command=self.apply_props).pack(side="left")
        ttk.Button(row, text="Pokaż", command=self.frame_selection).pack(side="left", padx=4)
        ttk.Button(row, text="Usuń", command=self.delete).pack(side="left")

    def apply_props(self):
        objs = self.selected()
        if len(objs) != 1 or not hasattr(self, "prop_vars"):
            return
        o = objs[0]
        if (self.doc.layer(o.get("layer")) or {}).get("locked"):
            return
        new = dict(o)
        for key, var in self.prop_vars.items():
            value = var.get()
            default = TYPES[o["type"]]["fields"].get(key)
            if isinstance(default, bool):
                new[key] = bool(value)
                continue
            text = str(value).strip().replace(",", ".")
            if key == "z":
                if text == "":
                    new.pop("z", None)
                    continue
            if key in ("x", "y", "z") or isinstance(default, float):
                try:
                    v = float(text)
                except ValueError:
                    return self.status.set(f"„{value}” to nie liczba ({key}).")
                if not math.isfinite(v):
                    return
                if key in ("yaw", "pitch", "roll"):
                    v = (v + 180) % 360 - 180
                if key in ("hx", "hy", "radius") and v <= 0:
                    return self.status.set("Rozmiar musi być większy od zera.")
                new[key] = v
            elif key == "built":
                new[key] = text if text in ("all", "frame", "none") else (int(text) if text.isdigit() else "all")
            else:
                new[key] = str(value)
        if new != o:
            self.push_undo()
            o.clear()
            o.update(new)
            self.fill_layers()
            self.redraw()
            self.show_props()

    # ------------------------------------------------------------ palette
    def fill_palette(self):
        lb = self.palette
        lb.delete(0, "end")
        cat = self.category.get()
        text = self.search.get().lower()
        rows = []
        if cat == "Budynki gry":
            rows = [("building", r, f"{i['name']}  ({r})" + ("" if i["half"] else "  *")) for r, i in
                    sorted(self.catalog.buildings.items(), key=lambda p: p[1]["name"])]
            note = "Budynki samej gry. * – bez wymiarów w katalogu serwera (podaj je). Obrót tylko w poziomie."
        elif cat == "Meble gry":
            rows = [("furniture", r, f"{i['name']}  ({r})") for r, i in
                    sorted(self.catalog.furniture.items(), key=lambda p: p[1]["name"])]
            note = "Meble i ozdoby gry (latarnie, donice, stosy, płoty…). Obrót tylko w poziomie."
        elif cat == "Własne modele":
            rows = [("model", n, n) for n in sorted(self.doc.models)] if self.doc else []
            note = "Twoje modele .glb (np. z Blendera): pełny obrót i skala, z kolizją. Wymagają nowego klienta."
        else:
            rows = [(k, "", TYPES[k]["name"]) for k in ("spawn", "place", "protect", "marker", "clear", "remove")]
            note = ("Wycinka: przeciągnij prostokąt. Usuń rzecz gry: kliknij drzewo lub skałę (mapa gry). "
                    "Start, miejsca, zakaz budowy i znaczniki działają na każdej mapie.")
        self.palette_rows = [r for r in rows if text in r[2].lower()]
        for _, _, label in self.palette_rows:
            lb.insert("end", label)
        self.palette_note.config(text=note + (f"\nKatalogi: {', '.join(self.catalog.sources) or 'wbudowane minimum'}"
                                              if cat in ("Budynki gry", "Meble gry") else ""))

    def palette_chosen(self, e=None):
        sel = self.palette.curselection()
        if not sel:
            return
        kind, row, _ = self.palette_rows[sel[0]]
        self.palette_item = (kind, row)
        self.set_tool("place")

    def add_model(self):
        path = filedialog.askopenfilename(title="Model .glb", filetypes=[("glTF binarny", "*.glb")])
        if not path:
            return
        if os.path.getsize(path) > 16 << 20:
            return messagebox.showerror("Model", "Plik ma ponad 16 MB: serwer go nie wyśle.")
        name = "".join(ch if ch.isalnum() or ch in "_-." else "_" for ch in os.path.basename(path).lower())
        self.doc.models[name] = path
        self.doc.dirty = True
        self.category.set("Własne modele")
        self.fill_palette()
        self.title()

    def set_tool(self, tool):
        self.tool.set(tool)
        self.tool_changed()

    def tool_changed(self):
        t = self.doc.terrain if self.doc else None
        if self.tool.get() in SCULPT and t is not None and t.readonly:
            self.readonly_note.config(text="Teren mapy gry jest tylko do podglądu: gra nie zmienia swojego terenu. "
                                           "Mapa > „Zrób z terenu mapy gry teren własny” robi edytowalną kopię "
                                           "(wtedy świat gry jest ukrywany).")
        else:
            self.readonly_note.config(text="")
        self.canvas.delete("brush")
        if self.tool.get() == "place":
            kind, row = self.palette_item
            self.status.set(f"Wstawianie: {TYPES[kind]['name']} {row}  (Esc kończy)")

    # ------------------------------------------------------------ layers
    def fill_layers(self):
        tree = self.layer_tree
        tree.delete(*tree.get_children())
        counts = {}
        for o in self.doc.objects:
            counts[o.get("layer")] = counts.get(o.get("layer"), 0) + 1
        for layer in self.doc.layers:
            name = layer["name"] + ("  ◀" if layer["id"] == self.current_layer else "")
            tree.insert("", "end", iid=layer["id"], text=name,
                        values=("✓" if layer.get("visible", True) else "", "🔒" if layer.get("locked") else "",
                                "✓" if layer.get("server", True) else "szkic", counts.get(layer["id"], 0)))

    def layer_click(self, e):
        tree = self.layer_tree
        iid = tree.identify_row(e.y)
        if not iid:
            return
        col = tree.identify_column(e.x)
        layer = self.doc.layer(iid)
        key = {"#1": "visible", "#2": "locked", "#3": "server"}.get(col)
        self.push_undo()
        if key:
            default = key in ("visible", "server")
            layer[key] = not layer.get(key, default)
        else:
            self.current_layer = iid
        self.fill_layers()
        self.redraw()

    def layer_add(self):
        name = simpledialog.askstring("Warstwa", "Nazwa nowej warstwy:", parent=self.root)
        if not name:
            return
        self.push_undo()
        n = 1
        while self.doc.layer(f"l{n}"):
            n += 1
        self.doc.layers.append({"id": f"l{n}", "name": name, "visible": True, "locked": False, "server": True})
        self.current_layer = f"l{n}"
        self.fill_layers()

    def layer_rename(self):
        layer = self.doc.layer(self.current_layer)
        name = simpledialog.askstring("Warstwa", "Nowa nazwa:", initialvalue=layer["name"], parent=self.root)
        if name:
            self.push_undo()
            layer["name"] = name
            self.fill_layers()

    def layer_delete(self):
        if len(self.doc.layers) < 2:
            return
        layer = self.doc.layer(self.current_layer)
        n = sum(1 for o in self.doc.objects if o.get("layer") == layer["id"])
        if n and not messagebox.askyesno("Warstwa", f"Usunąć warstwę „{layer['name']}” i jej {n} obiektów?"):
            return
        self.push_undo()
        self.doc.objects = [o for o in self.doc.objects if o.get("layer") != layer["id"]]
        self.doc.layers.remove(layer)
        self.current_layer = self.doc.layers[0]["id"]
        self.selection &= {o["id"] for o in self.doc.objects}
        self.fill_layers()
        self.redraw()

    def layer_move(self, d):
        layers = self.doc.layers
        i = layers.index(self.doc.layer(self.current_layer))
        j = i + d
        if 0 <= j < len(layers):
            self.push_undo()
            layers[i], layers[j] = layers[j], layers[i]
            self.fill_layers()

    def layer_take(self):
        objs = self.selected()
        if objs:
            self.push_undo()
            for o in objs:
                o["layer"] = self.current_layer
            self.fill_layers()
            self.show_props()

    # ------------------------------------------------------------ checks
    def check(self):
        found = self.doc.problems(self.catalog)
        self.problems.delete(0, "end")
        self.problem_ids = []
        for oid, text in found:
            self.problems.insert("end", (f"#{oid}: " if oid else "") + text)
            self.problem_ids.append(oid)
        if not found:
            self.problems.insert("end", "Brak uwag.")
            self.problem_ids.append(None)
        self.status.set(f"Sprawdzono: {len(found)} uwag.")

    def info(self):
        if not self.doc:
            return
        lines = self.doc.describe()
        if self.doc.terrain:
            lines.append(f"Cofanie zmian terenu: {self.terrain_undo_depth()} kroków")
        lines.append("Serwer: " + (self.config.get("server") or "nie wybrany (Mapa → Folder serwera…)"))
        messagebox.showinfo("Informacje o mapie", "\n\n".join(lines), parent=self.root)

    def problem_chosen(self, e=None):
        sel = self.problems.curselection()
        if sel and self.problem_ids[sel[0]]:
            self.selection = {self.problem_ids[sel[0]]}
            self.frame_selection()
            self.show_props()

    # ------------------------------------------------------------ files
    def ask_save(self):
        if self.doc and self.doc.dirty:
            answer = messagebox.askyesnocancel("Zapisać?", f"Mapa „{self.doc.name}” ma niezapisane zmiany. Zapisać?")
            if answer is None:
                return False
            if answer:
                return self.save()
        return True

    def new_dialog(self):
        if not self.ask_save():
            return
        NewMapDialog(self)

    def open_dialog(self):
        if not self.ask_save():
            return
        path = filedialog.askopenfilename(title="Otwórz mapę", filetypes=[("Mapa MDMP", "*.mdmap")],
                                          initialdir=os.path.dirname(self.config.get("last", "")) or None)
        if path:
            self.open_path(path)

    def open_path(self, path):
        try:
            doc = MapDoc.load(path, self.catalog)
        except (OSError, ValueError, KeyError) as e:
            return messagebox.showerror("Otwórz", f"Nie da się wczytać {path}:\n{e}")
        self.config["last"] = path
        self._write_config()
        self.new_doc(doc)

    def save(self):
        if not self.doc.path:
            return self.save_as()
        try:
            self.doc.save(self.doc.path)
        except OSError as e:
            messagebox.showerror("Zapisz", str(e))
            return False
        self.title()
        self.status.set(f"Zapisano {self.doc.path}")
        return True

    def save_as(self):
        path = filedialog.asksaveasfilename(title="Zapisz mapę", defaultextension=".mdmap",
                                            filetypes=[("Mapa MDMP", "*.mdmap")], initialfile=self.doc.name + ".mdmap")
        if not path:
            return False
        self.doc.path = path
        self.config["last"] = path
        self._write_config()
        return self.save()

    def import_png(self):
        if not self.doc.terrain or self.doc.terrain.readonly:
            return messagebox.showinfo("Mapa wysokości", "Najpierw zrób mapę z terenem własnym (Plik > Nowa mapa).")
        path = filedialog.askopenfilename(title="Mapa wysokości", filetypes=[("PNG", "*.png")])
        if not path:
            return
        lo = simpledialog.askfloat("Mapa wysokości", "Wysokość czerni (m):", initialvalue=-10.0, parent=self.root)
        hi = simpledialog.askfloat("Mapa wysokości", "Wysokość bieli (m):", initialvalue=150.0, parent=self.root)
        if lo is None or hi is None:
            return
        try:
            t = Terrain.from_png(path, self.doc.terrain.cell, lo * 100, hi * 100)
        except (OSError, ValueError) as e:
            return messagebox.showerror("Mapa wysokości", str(e))
        self.push_undo()
        self.doc.terrain = t
        self.undo = [s for s in self.undo if "terrain" not in s]
        self.new_doc(self.doc)

    def export_png(self):
        if not self.doc.terrain:
            return
        path = filedialog.asksaveasfilename(title="Mapa wysokości", defaultextension=".png",
                                            filetypes=[("PNG 16 bit", "*.png")])
        if path:
            lo, hi = self.doc.terrain.to_png16(path)
            messagebox.showinfo("Mapa wysokości", f"Zapisano. Czerń = {lo / 100:.2f} m, biel = {hi / 100:.2f} m.")

    def export_preview(self):
        path = filedialog.asksaveasfilename(title="Podgląd", defaultextension=".png", filetypes=[("PNG", "*.png")])
        if path:
            save_render(self.doc, path, self.show_contours.get())

    def choose_server(self):
        folder = filedialog.askdirectory(title="Folder serwera (z mdmp_server.exe, resources i data)",
                                         initialdir=self.config.get("server") or None)
        if not folder:
            return False
        if not os.path.isdir(os.path.join(folder, "resources")):
            messagebox.showwarning("Folder serwera", "W tym folderze nie ma „resources”: to nie wygląda na serwer.")
        self.config["server"] = folder
        self._write_config()
        self.catalog = Catalog()
        self.catalog.load(folder)
        self.fill_palette()
        return True

    def export_server(self):
        if not self.config.get("server") and not self.choose_server():
            return
        found = self.doc.problems(self.catalog)
        serious = [t for _, t in found if "poza mapą" in t or "nieznany" in t.lower()]
        if serious and not messagebox.askyesno("Eksport", f"Mapa ma {len(found)} uwag (F7), np.:\n{serious[0]}\n\n"
                                                         "Eksportować mimo to?"):
            return
        server = self.config["server"]
        win = tk.Toplevel(self.root)
        win.title("Eksport")
        win.transient(self.root)
        bar = ttk.Progressbar(win, length=360, mode="determinate")
        bar.pack(padx=12, pady=12)
        label = ttk.Label(win, text="Eksport…")
        label.pack(padx=12, pady=(0, 12))
        result = {}

        def work():
            try:
                result["lines"] = export.export_to_server(
                    self.doc, server, lambda d, n: self.root.after(0, lambda: bar.config(value=100 * d / n)))
            except Exception as ex:  # shown to the user, not swallowed
                result["error"] = ex

        th = threading.Thread(target=work, daemon=True)
        th.start()

        def wait():
            if th.is_alive():
                return self.root.after(100, wait)
            win.destroy()
            if "error" in result:
                return messagebox.showerror("Eksport", f"Nie udało się: {result['error']}")
            messagebox.showinfo("Eksport", f"Zapisano w {server}:\n\n" + "\n".join(result["lines"]) +
                                "\n\nNa działającym serwerze: /mapa wczytaj (administracja) albo restart rp_mapa.")
        wait()

    def set_water(self):
        current = "" if self.doc.water is None else f"{self.doc.water / 100:.2f}"
        text = simpledialog.askstring("Woda", "Poziom wody w metrach (puste = bez wody):", initialvalue=current,
                                      parent=self.root)
        if text is None:
            return
        self.push_undo()
        text = text.strip().replace(",", ".")
        try:
            self.doc.water = float(text) * 100 if text else None
        except ValueError:
            return
        self.rebuild_base()
        self.show_props()

    def map_settings(self):
        name = simpledialog.askstring("Mapa", "Nazwa mapy:", initialvalue=self.doc.name, parent=self.root)
        if name:
            self.push_undo()
            self.doc.name = name
        game = simpledialog.askstring("Mapa", "Mapa gry, którą wczytuje serwer (valley, oxbow, backwood):",
                                      initialvalue=self.doc.game_map, parent=self.root)
        if game in GAME_MAPS:
            self.doc.game_map = game
        self.title()
        self.show_props()

    def unlock_terrain(self):
        t = self.doc.terrain
        if not t or not t.readonly:
            return messagebox.showinfo("Teren", "Ta mapa ma już teren własny.")
        if not messagebox.askyesno("Teren", "Zrobić z terenu mapy gry edytowalną kopię?\n\nNa serwerze świat gry "
                                            "(teren, drzewa, wioski) zostanie ukryty, a gracze dostaną ten teren jako "
                                            "model. Rzeczy gry (drzewa, skały) z mapy znikną."):
            return
        self.push_undo()
        self.doc.terrain = t.unlocked_copy()
        self.doc.mode = "custom"
        self.doc.objects = [o for o in self.doc.objects if o["type"] not in ("clear", "remove")]
        self.new_doc(self.doc, fit=False)

    def quit(self):
        if self.ask_save():
            self.root.destroy()

    def help(self):
        messagebox.showinfo("Skróty", HELP)

    def preview_3d(self):
        if not self.doc or not self.doc.terrain:
            return
        if self.views:
            self.views[0].win.lift()
            return self.views[0].win.focus_force()
        try:
            view3d.View3D(self)
        except OSError:  # no OpenGL here: the plain picture of the terrain
            Preview3D(self)


HELP = """Widok: kółko myszy – przybliż; prawy lub środkowy przycisk (albo spacja + lewy) – przesuń; Home – cała mapa; F – do zaznaczenia; F3 – widok 3D (tam też pędzle i obiekty).

Narzędzia: V zaznacz, P wstaw z palety, 1–5 teren (podnieś, obniż, wygładź, spłaszcz, nierówności), 6 maluj podłoże, L pomiar. Esc – wróć do zaznaczania.

Obiekty: przeciągnij, by przesunąć (z przyciąganiem); Shift+klik – dodaj do zaznaczenia; przeciągnij po pustym – zaznacz prostokątem; strzałki – przesuń o krok (Shift: ×10); Q/E albo Ctrl+kółko – obróć (Shift: o 1°); +/- albo Shift+kółko – rozmiar stref i skala modeli; Del – usuń; Ctrl+D – powiel; Ctrl+C/V – kopiuj i wklej w miejscu kursora; Ctrl+Z/Y – cofnij/ponów.

Pędzel: Shift+kółko – promień; Ctrl+klik przy „spłaszcz” – weź wysokość spod kursora.

Mapa: F7 – sprawdź; F5 – eksport na serwer (folder serwera w menu Plik)."""


class NewMapDialog:
    def __init__(self, ed):
        self.ed = ed
        w = self.win = tk.Toplevel(ed.root)
        w.title("Nowa mapa")
        w.transient(ed.root)
        w.grab_set()
        f = ttk.Frame(w, padding=12)
        f.pack(fill="both", expand=True)
        self.name = tk.StringVar(value="nowa_mapa")
        self.game = tk.StringVar(value="valley")
        self.source = tk.StringVar(value="hills")
        self.size_x = tk.StringVar(value="1024")
        self.size_y = tk.StringVar(value="1024")
        self.cell = tk.StringVar(value="2")
        self.height = tk.StringVar(value="60")
        self.feature = tk.StringVar(value="300")
        self.seed = tk.StringVar(value="1")
        self.png = tk.StringVar()
        self.lo = tk.StringVar(value="-10")
        self.hi = tk.StringVar(value="150")
        r = 0
        for label, var in (("Nazwa", self.name),):
            ttk.Label(f, text=label).grid(row=r, column=0, sticky="w")
            ttk.Entry(f, textvariable=var, width=30).grid(row=r, column=1, sticky="we")
            r += 1
        ttk.Label(f, text="Mapa gry na serwerze").grid(row=r, column=0, sticky="w")
        ttk.Combobox(f, textvariable=self.game, values=GAME_MAPS, state="readonly", width=12).grid(row=r, column=1,
                                                                                                   sticky="w")
        r += 1
        ttk.Label(f, text="Teren:").grid(row=r, column=0, sticky="nw", pady=(8, 0))
        box = ttk.Frame(f)
        box.grid(row=r, column=1, sticky="w", pady=(8, 0))
        for value, text in (("game", "teren mapy gry – tylko obiekty (działa z obecnym klientem)"),
                            ("copy", "kopia terenu mapy gry do edycji (nowy klient)"),
                            ("flat", "płaski (nowy klient)"), ("hills", "wzgórza losowe (nowy klient)"),
                            ("png", "z obrazka PNG – mapy wysokości (nowy klient)")):
            ttk.Radiobutton(box, text=text, value=value, variable=self.source).pack(anchor="w")
        r += 1
        rows = (("Rozmiar X × Y (m)", (self.size_x, self.size_y)), ("Co ile wierzchołek (m)", (self.cell,)),
                ("Wysokość wzgórz (m)", (self.height,)), ("Wielkość wzgórz (m)", (self.feature,)),
                ("Ziarno losowania", (self.seed,)), ("PNG: czerń … biel (m)", (self.lo, self.hi)))
        for label, vars_ in rows:
            ttk.Label(f, text=label).grid(row=r, column=0, sticky="w", pady=1)
            box = ttk.Frame(f)
            box.grid(row=r, column=1, sticky="w")
            for v in vars_:
                ttk.Entry(box, textvariable=v, width=9).pack(side="left", padx=(0, 4))
            r += 1
        ttk.Label(f, text="Plik PNG").grid(row=r, column=0, sticky="w")
        box = ttk.Frame(f)
        box.grid(row=r, column=1, sticky="we")
        ttk.Entry(box, textvariable=self.png, width=24).pack(side="left")
        ttk.Button(box, text="…", width=3, command=lambda: self.png.set(
            filedialog.askopenfilename(filetypes=[("PNG", "*.png")]) or self.png.get())).pack(side="left")
        r += 1
        self.estimate = tk.StringVar()
        ttk.Label(f, textvariable=self.estimate, foreground="#666", wraplength=440, justify="left").grid(
            row=r, column=0, columnspan=2, sticky="w", pady=6)
        r += 1
        for v in (self.size_x, self.size_y, self.cell, self.source):
            v.trace_add("write", lambda *_: self.show_estimate())
        self.show_estimate()
        b = ttk.Frame(f)
        b.grid(row=r, column=0, columnspan=2, sticky="e")
        ttk.Button(b, text="Utwórz", command=self.make).pack(side="left", padx=4)
        ttk.Button(b, text="Anuluj", command=w.destroy).pack(side="left")

    def num(self, var, label):
        try:
            return float(var.get().replace(",", "."))
        except ValueError:
            raise ValueError(f"{label}: to nie liczba")

    def show_estimate(self):
        """what a terrain of this size makes: the grid, the export players download, the time it takes"""
        if self.source.get() in ("game", "copy"):
            return self.estimate.set("Teren mapy gry: wymiary i siatka jak w grze (dolina ok. 2,6 × 2,1 km co 2,5 m).")
        if self.source.get() == "png":
            return self.estimate.set("Z PNG: jeden piksel to jeden punkt siatki, więc rozmiar mapy to szerokość obrazka "
                                     "× odstęp siatki (najwięcej 4097 × 4097 pikseli).")
        try:
            cell = self.num(self.cell, "") * 100
            sx, sy = self.num(self.size_x, ""), self.num(self.size_y, "")
            w, h = int(round(sx * 100 / cell)) + 1, int(round(sy * 100 / cell)) + 1
            check_size(w, h, cell)
        except (ValueError, ZeroDivisionError) as e:
            return self.estimate.set(str(e) if str(e) and not str(e).startswith(":") else "Podaj liczby.")
        pieces, size = export_estimate(w, h)
        text = (f"Siatka {w} × {h} ({w * h / 1e6:.2f} mln punktów). Eksport: {pieces} kawałków, około "
                f"{megabytes(size)} do pobrania przez graczy.")
        if size > RESOURCE_LIMIT:
            text += f" To ponad {megabytes(RESOURCE_LIMIT)}: serwer tego nie przyjmie."
        elif w * h > 1_000_000:
            text += (f" Duża mapa: eksport potrwa {duration(export_minutes(w, h))}, wzgórza "
                     f"{duration(export_minutes(w, h) / 3)}, a okno w tym czasie nie odpowiada.")
        self.estimate.set(text)

    def make(self):
        ed = self.ed
        try:
            source, game = self.source.get(), self.game.get()
            name = self.name.get().strip() or "mapa"
            if source in ("game", "copy"):
                grid = ed.catalog.grid_path(game)
                if not grid:
                    raise ValueError(f"Nie ma zeskanowanego terenu mapy {game} (gamedata/grid_{game}.bin albo "
                                     f"data/terrain/{game}.bin serwera; zob. docs/mapy.md).")
                t = Terrain.from_grid(grid)
                doc = MapDoc(name, game, "game", t)
                if source == "copy":
                    doc.terrain, doc.mode = t.unlocked_copy(), "custom"
            else:
                cell = self.num(self.cell, "Co ile") * 100
                sx, sy = self.num(self.size_x, "Rozmiar X"), self.num(self.size_y, "Rozmiar Y")
                if source == "png":
                    t = Terrain.from_png(self.png.get(), cell, self.num(self.lo, "Czerń") * 100,
                                         self.num(self.hi, "Biel") * 100)
                else:
                    t = Terrain.flat(sx, sy, cell)
                    if source == "hills":
                        ed.root.config(cursor="watch")
                        ed.root.update_idletasks()
                        t.generate_hills(self.num(self.height, "Wysokość") * 100, self.num(self.feature, "Wielkość"),
                                         int(self.num(self.seed, "Ziarno")))
                doc = MapDoc(name, game, "custom", t)
                doc.objects.append(new_object("spawn", 0.0, 0.0))
                doc.objects[-1]["id"] = 1
                doc.next_id = 2
        except (ValueError, OSError) as e:
            ed.root.config(cursor="")
            return messagebox.showerror("Nowa mapa", str(e), parent=self.win)
        self.win.destroy()
        ed.new_doc(doc)


class Preview3D:
    """the terrain at a lower resolution as shaded polygons, turned with the mouse"""

    def __init__(self, ed):
        self.ed = ed
        t = ed.doc.terrain
        w = self.win = tk.Toplevel(ed.root)
        w.title("Podgląd 3D")
        w.geometry("900x650")
        self.c = tk.Canvas(w, background="#87a9c8", highlightthickness=0)
        self.c.pack(fill="both", expand=True)
        ttk.Label(w, text="Przeciągnij: obróć; kółko: przybliż; Shift+przeciągnij: wysokość kamery",
                  padding=4).pack(fill="x")
        self.yaw, self.pitch, self.dist = -35.0, 35.0, 1.6
        self.exag = 1.0
        n = 72
        step = max(1, max(t.w, t.h) // n)
        self.n = (t.w - 1) // step + 1, (t.h - 1) // step + 1
        self.pts, self.cols = [], []
        span = max(t.width_cm, t.height_cm)
        lo, hi = t.range()
        cols = [c for _, c in GROUNDS]
        for jy in range(self.n[1]):
            for jx in range(self.n[0]):
                ix, iy = min(t.w - 1, jx * step), min(t.h - 1, jy * step)
                i = iy * t.w + ix
                z = t.heights[i] if t.has_ground(i) else lo
                self.pts.append(((ix * t.cell - t.width_cm / 2) / span, (iy * t.cell - t.height_cm / 2) / span,
                                 (z - (lo + hi) / 2) / span))
                if t.flags is None:
                    p = t.paint[4 * i:4 * i + 4]
                    self.cols.append(tuple(sum(p[k] * cols[k][ch] for k in range(4)) / 255 for ch in range(3)))
                else:
                    self.cols.append(render._height_colour((z - lo) / max(1, hi - lo)))
        self.water = None if ed.doc.water is None else (ed.doc.water - (lo + hi) / 2) / span
        self.c.bind("<Configure>", lambda e: self.draw())
        self.c.bind("<ButtonPress-1>", self.start)
        self.c.bind("<B1-Motion>", self.move)
        self.c.bind("<MouseWheel>", lambda e: self.zoom(e.delta))

    def start(self, e):
        self.at = (e.x, e.y, self.yaw, self.pitch)

    def move(self, e):
        x, y, yaw, pitch = self.at
        self.yaw = yaw + (e.x - x) * 0.4
        self.pitch = max(5, min(89, pitch + (e.y - y) * 0.3))
        self.draw()

    def zoom(self, d):
        self.dist = max(0.4, min(6, self.dist * (0.9 if d > 0 else 1.1)))
        self.draw()

    def draw(self):
        c = self.c
        c.delete("all")
        w, h = c.winfo_width(), c.winfo_height()
        cy_, sy_ = math.cos(math.radians(self.yaw)), math.sin(math.radians(self.yaw))
        cp, sp = math.cos(math.radians(self.pitch)), math.sin(math.radians(self.pitch))
        f = min(w, h) * 0.9
        proj = []
        for x, y, z in self.pts:
            rx, ry = x * cy_ - y * sy_, x * sy_ + y * cy_
            # camera looks along +depth: ry forward
            depth = ry * cp + z * sp + self.dist
            up = z * cp - ry * sp
            depth = max(0.05, depth)
            proj.append((w / 2 + rx * f / depth, h / 2 - up * f / depth, depth))
        nx, ny = self.n
        quads = []
        lx, ly, lz = render.LIGHT
        for j in range(ny - 1):
            for i in range(nx - 1):
                a = j * nx + i
                idx = (a, a + 1, a + nx + 1, a + nx)
                p = [self.pts[k] for k in idx]
                ux, uy, uz = p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]
                vx, vy, vz = p[3][0] - p[0][0], p[3][1] - p[0][1], p[3][2] - p[0][2]
                n_ = (uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx)
                ln = math.sqrt(sum(q * q for q in n_)) or 1
                shade = 0.4 + 0.75 * max(0, (n_[0] * lx + n_[1] * ly + n_[2] * lz) / ln)
                col = self.cols[a]
                zavg = sum(q[2] for q in p) / 4
                if self.water is not None and zavg < self.water:
                    col = render.WATER
                    shade = 1.0
                colour = "#%02x%02x%02x" % tuple(max(0, min(255, int(v * shade))) for v in col)
                quads.append((sum(proj[k][2] for k in idx) / 4, [v for k in idx for v in proj[k][:2]], colour))
        quads.sort(key=lambda q: -q[0])
        for _, pts, colour in quads:
            c.create_polygon(*pts, fill=colour, outline=colour)


def save_render(doc, path, contours=True):
    from . import pngio
    w, h, rgb = render.terrain_rgb(doc, contours=contours)
    render.draw_objects(doc, rgb, w, h)
    pngio.write(path, w, h, bytes(rgb))


def run(path=None):
    root = tk.Tk()
    Editor(root, path)
    root.mainloop()
