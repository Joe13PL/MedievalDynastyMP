# A large map: how to make it step by step

This guide leads from an empty folder to a large map uploaded to a server. The editor, its window, shortcuts and file
formats are described in [mapy.md](mapy.md). Here is what concerns large maps: how much is possible, what to use and in
what order. The editor's interface is in Polish; the labels are given with their meaning.

## First: what is seen in the game today

| What | Seen in the game today? |
|---|---|
| Objects on the game's map (Valley, Oxbow, Backwood): buildings, furniture, clearing, spawn, places, building bans, markers | **yes**, through the `rp_mapa` resource |
| **Your own terrain**, that is a new, bigger map with heights, ground and water | **yes, from versions newer than 0.20.0-alpha** (protocol 24) |

The client downloads the terrain from the server, places it with collision, hides the whole valley of the game and only
then lets the character in. The server takes its ground from the export, so the map's objects, spawn and animals stand on
the new terrain. The 0.20.0-alpha client and server cannot do this: upload a map with its own terrain only to a newer
server, and the players must have the new client.

If a "bigger map" is to work at once, it has to be built on the game's map. The valley (Valley) is about 2.6 × 2.1 km. You
can put villages and building bans on it, clear forests and name places (see [mapy.md](mapy.md)).

## What is needed

| What | From where | What for |
|---|---|---|
| MDMP tools: `edytor_map.bat`, `map_editor.py`, the `mapedit/` folder | the `MDMP-mapy` package (maps only) or `MDMP-tools` (from versions newer than 0.20.0-alpha) | the map editor (window and commands without a window) |
| Python 3.9 or newer with `tkinter` | <https://www.python.org/downloads/>; leave "tcl/tk and IDLE" ticked in the installer | the editor is in Python and needs no other libraries |
| The `MDMP-server` server package unpacked beside the tools | the server package | the editor takes the building and furniture catalogs and the game maps' terrain from it, and the export writes into it |
| An image program that saves a 16-bit grey PNG (for example GIMP or Krita) | any | when the terrain is to be made outside the editor or from an enlarged valley terrain |
| Blender (optional) | <https://www.blender.org/> | your own `.glb` models (houses, rocks, bridges) |

The folder layout after unpacking:

```
MDMP\
  MDMP-server\      mdmp_server.exe, resources\, data\ ...
  MDMP-mapy\        edytor_map.bat, map_editor.py, mapedit\, docs\ (or MDMP-tools\ with the same files)
```

The editor finds the server in a folder beside it (`MDMP-server`, `server` or another that has `mdmp_server.exe` and
`resources\`) by itself. Another server is chosen in the menu **Plik → Folder serwera…** (File → Server folder).

## How large a map can be

The terrain is a grid of points every so many metres as you set in the field „Co ile wierzchołek” (vertex spacing). A
larger spacing allows a bigger map from the same number of points, but the terrain is then less exact: for example roads
and shores come out coarser.

| Limit | How much | What follows |
|---|---|---|
| Grid points | about 16.8 million (4097 × 4097) | 8 × 8 km at 2 m or 16 × 16 km at 4 m |
| Players' files of all the server's resources together | 1 GB | an 8 × 8 km map at 2 m is about 822 MB; the rest stays for the interface, clothes and models |
| One resource file | 16 MB | a terrain piece is 0.2–0.85 MB, so this limit does not matter |
| Number of players' files | 4096 | a map over 4 km at 2 m is split into pieces of 128 meshes instead of 64, so it has at most 1024 pieces |
| Heights in the server's grid | from -327 to 327 m | higher mountains are seen by the player, but the server (NPCs, animals) sees them cut off |

Sizes and times measured on an ordinary computer:

| Map | Grid | Pieces | Players download | Hills | Export |
|---|---|---|---|---|---|
| 512 × 512 m at 2 m | 257 × 257 | 16 | about 3.5 MB | 0.5 s | 2.5 s |
| 1 × 1 km at 2 m | 513 × 513 | 64 | about 14 MB | 2 s | 7 s |
| 2 × 2 km at 2 m | 1025 × 1025 | 256 | about 56 MB | 7 s | 24 s |
| 4 × 4 km at 2 m | 2049 × 2049 | 1024 | about 222 MB | 31 s | 98 s |
| 8 × 8 km at 4 m | 2049 × 2049 | 1024 | about 222 MB | 31 s | 98 s |
| **8 × 8 km at 2 m** (the largest) | 4097 × 4097 | 1024 (of 128 meshes) | about 822 MB | 2 min | 6.5 min |
| 16 × 16 km at 4 m (the largest) | 4097 × 4097 | 1024 (of 128 meshes) | about 822 MB | 2 min | 6.5 min |
| for comparison: the game's valley | 1033 × 833 at 2.5 m | | | | |

Measured in the game on an 8 × 8 km map at 2 m (client and server on one computer, 2026-12-19):

| What | How much |
|---|---|
| First download of 865 MB at the default limit of 4 MB/s per player (`download_kbps` in `server.cfg`) | 3 min 26 s |
| Placing 1026 pieces with collision (the login screen is seen meanwhile) | 76–77 s |
| Hiding the game's valley | about 3 s |
| Entering with the files already downloaded (the second and later times) | about 1 min 30 s |

On a map of this size single frames stall on entry for at most 140 ms (a terrain piece) and 190 ms (hiding the valley). In
the world the game then has about 55 frames per second.

Advice: a map up to 2 × 2 km at 2 m is comfortable to edit and downloads fast. The largest map, 8 × 8 km at 2 m, is about
822 MB. Every player downloads that before first entering the server, and the server keeps these files in memory, so it
needs about 1 GB of RAM more for them. On a VPS with 2 GB of memory it is better to stay with a map up to 4 × 4 km.

The 0.20.0-alpha client accepts at most 256 MB of files from a server and does not show its own terrain. So every map with
its own terrain needs a new client.

The **Nowa mapa** (New map) window shows these numbers before the map is made, and **Mapa → Informacje o mapie** (Map →
Map information) shows them for an open map. From the command line `.\edytor_map.bat --info mapa.mdmap` does it. The
editor does not make a grid that is too big, and suggests at once which spacing to set.

On a large map hills and export take long: on an 8 × 8 km map at 2 m hills 2 minutes, export 6.5 minutes, and just opening
the map 20 seconds. The window does not respond meanwhile, so you have to wait. Then brushes and panning work without
delay. The editor then takes up to 0.8 GB of memory. Undo of terrain changes (Ctrl+Z) remembers 15 steps on a 4 × 4 km
map and 3 steps instead of 30 on 8 × 8 km, so that terrain copies take no more than about 0.5 GB.

## Step 1: the terrain

Choose one of three ways.

### a) Hills from the editor

Start `edytor_map.bat` (double click it in the tools folder), then **Plik → Nowa mapa…** (File → New map). Choose „wzgórza
losowe” (random hills) and set:

- the size, for example 2048 × 2048 m;
- grid spacing: 2 m;
- height of the hills in metres;
- size of the hills: bigger gives gentler, wider hills;
- random seed: another number gives another terrain.

The same without a window (the window then does not freeze during generation):

```powershell
.\edytor_map.bat --new wielka.mdmap --size 2048x2048 --cell 2 --hills 60 --feature 400 --seed 7 --water 0 --name "Wielka dolina"
```

The command saves the project `wielka.mdmap`. It puts the spawn of new characters on the dry land nearest the middle and
prints what was made. You can then open the project in the window: `.\edytor_map.bat wielka.mdmap`.

### b) A height map from another program (PNG)

Terrain and image programs save terrain as a grey picture: the lighter, the higher.

1. Make a grey PNG, preferably 16-bit (8 bits give only 256 height steps, and on a large map you see stairs).
2. One pixel is one grid point. A 4097 × 4097 picture at a 2 m spacing gives an 8 × 8 km map, 2049 × 2049 gives 4 × 4 km,
   and 1025 × 1025 gives 2 × 2 km. The editor does not accept more than 4097 × 4097 pixels.
3. Remember what height in metres black and white should correspond to.
4. In the editor choose **Plik → Nowa mapa… → z obrazka PNG** (from a PNG picture), give the file, the grid spacing and
   the height of black and white. Without a window:

```powershell
.\edytor_map.bat --new wyspy.mdmap --png wyspy.png --cell 2 --low -20 --high 140 --water 0
```

The top of the picture is the north of the map (largest `y`).

### c) The game's valley enlarged

1. **Plik → Nowa mapa… → kopia terenu mapy gry** (a copy of the game map's terrain), map `valley`. The valley's terrain
   from a server package with game data is needed (`data/terrain/valley.bin`).
2. **Plik → Zapisz mapę wysokości (PNG 16 bit)…** (Save height map). The editor says which heights black and white
   correspond to. Write these numbers down.
3. In an image program enlarge the picture's canvas (for example from 1033 × 833 to 1633 × 1433 pixels, that is from about
   2.6 × 2.1 km to 4.1 × 3.6 km) and paint the new land around it. The picture must stay grey and 16-bit (in GIMP:
   **Image → Precision → 16 bit**).
4. **Plik → Nowa mapa… → z obrazka PNG**. Set the grid spacing to 2.5 m (the valley's), and black and white to the numbers
   from point 2.

The middle of the new map is at 0, 0, not where the valley's middle is in the game. That is why objects are placed only
after enlarging the terrain. The ground is also painted after enlarging, because a PNG carries heights only.

## Step 2: refining the terrain

In the editor's window:

- brushes 1–5 raise, lower, smooth and flatten the terrain or add roughness; the radius is changed with +/- or
  Shift+wheel;
- brush 6 paints the ground: grass, earth, rock and sand. Earth (roads) is a road for NPCs in the server's grid;
- **Mapa → Poziom wody…** (Map → Water level) sets one water for the whole map. The bottom more than 60 cm under water is
  blocked in the server's grid;
- **F3** shows the 3D preview.

On a large map work zoomed in: the wheel zooms the view, Home shows the whole map.

## Step 3: objects

The palette on the left has the game's buildings and furniture, and the spawn, places, building bans, markers and your
own `.glb` models. Keep sketches on a separate layer with "for the server" off: they are saved in the project, but the
server does not place them. The server file can have at most 4000 objects.

## Step 4: checking and saving

1. **F7** (Mapa → Sprawdź mapę, Check map) lists objects outside the map, under water or on a steep slope, a missing spawn,
   terrain outside the range of the server's grid and an export larger than 1 GB. Clicking a remark shows the object.
2. **Mapa → Informacje o mapie** shows the size, heights and how much players download.
3. **Ctrl+S** saves the `.mdmap` project. A 4 × 4 km map takes about 15 MB, and 8 × 8 km about 60 MB. The project is the
   only file from which you can edit further, so keep a copy of it.

## Step 5: export to the server

**F5** (Mapa → Eksportuj na serwer, Export to server) writes into the server's folder:

| File | What it is |
|---|---|
| `resources/mapa_<name>/` | the resource with the terrain for players: `.glb` pieces, the edge around the map, water, `terrain.json`, your models |
| `data/rp_mapa/<game map>.json` | the map's objects for `rp_mapa` |
| `data/terrain/mapa_<name>.bin` | the terrain heights for the server |

The same without a window:

```powershell
.\edytor_map.bat --export wielka.mdmap ..\MDMP-server-kopia
```

At the end the export writes how many MB players will download. First export into a copy of the server's folder (here
`MDMP-server-kopia`) and look at the map in the game: step 6 says why.

## Step 6: uploading to the real server

**A map on the game's terrain** ("game map" mode) works at once. If the server is elsewhere, for example on a Linux VPS,
copy the file `data/rp_mapa/<game map>.json` to the same place relative to its server folder. Then type `/mapa wczytaj` in
the game (the `rp.map` permission is needed) or restart the server.

**A map with its own terrain** needs a server and client newer than 0.20.0-alpha (protocol 24). Copy three things from the
export to the server: the folder `resources/mapa_<name>`, the file `data/terrain/mapa_<name>.bin` and the file
`data/rp_mapa/<game map>.json`. Then restart the server or type `/mapa wczytaj` in the game (permission `rp.map`). The
server then writes `[terrain] N piece(s) of mapa_<name>, the game's world hidden`. Players who join download the terrain
before entering; those already in the world get it at once and are moved to the map's spawn (`the map's own terrain is
on: N player(s) to the map's start`). Watch out for these:

- switching your own terrain off (a map file without it and `/mapa wczytaj`) leaves players in the world on the old
  terrain: their client keeps the valley hidden until the game is restarted, so they see the valley only after that;
- one cannot swim in the water of a map with its own terrain: a character that walks in up to the chest returns to the
  last dry place;
- the export replaces the file `data/rp_mapa/<game map>.json`, that is the objects already standing on the game's map;
- the spawn of new characters from an own map is forgotten by `rp_mapa` when you go back to a map without its own terrain
  (then the game's spawn or the map file's applies again);
- a 0.20.0-alpha server does not show such a map: `/mapa` then says „Mapa niewczytana: …” (Map not loaded), and the map's
  objects are not placed.

## When something does not work

| Symptom | What to do |
|---|---|
| `.\edytor_map.bat` says there is no Python or tkinter | install Python from python.org; if it is there already, run its installer, choose **Modify** and tick "tcl/tk and IDLE" |
| „Za duża siatka” (grid too big) | increase the grid spacing (the editor says to what) or make the map smaller |
| „Eksport będzie miał około …” (export will be about …) over 1 GB | the same: a larger spacing or a smaller map |
| „Teren sięga od … do … m” (terrain reaches from … to … m) | lower the mountains or move the whole terrain down: load the PNG again with smaller black and white heights |
| The window does not respond | on a large map hills take up to 2 minutes and export up to 7; you can also generate the terrain without the window (`--new`) |
| The palette has no game buildings | the editor did not find the server: **Plik → Folder serwera…** and point at the folder with `mdmp_server.exe` |
| There is no „kopia terenu mapy gry” (copy of the game map's terrain) | a server package with game data is needed (`data/terrain/valley.bin`) |

## All commands without a window

The commands are typed in PowerShell or the command prompt, in the tools folder.

| Command | Does |
|---|---|
| `.\edytor_map.bat` | the editor window |
| `.\edytor_map.bat mapa.mdmap` | the window with this project |
| `.\edytor_map.bat --new mapa.mdmap --size 2048x2048 --cell 2 --hills 60` | a new project with hills |
| `.\edytor_map.bat --new mapa.mdmap --png teren.png --cell 2 --low -20 --high 140` | a new project from a height map |
| `.\edytor_map.bat --info mapa.mdmap` | size, heights, export size, remarks |
| `.\edytor_map.bat --render mapa.mdmap obraz.png` | a picture of the map from above, with objects |
| `.\edytor_map.bat --export mapa.mdmap SERVER_FOLDER` | export to the server |
| `.\edytor_map.bat --selftest` | checks that the editor works |

Options of `--new`: `--size WIDTHxHEIGHT` (in metres, default 1024x1024), `--cell` (grid spacing in m, default 2),
`--hills` (hill height in m), `--feature` (hill size in m, 300), `--seed` (1), `--png`, `--low` and `--high` (height of
black and white in m), `--water` (water level in m), `--name`, `--map` (`valley`, `oxbow` or `backwood`: the game map the
server stands on).

On Linux and without the `.bat` file each of these commands also works as `python3 map_editor.py …`.
