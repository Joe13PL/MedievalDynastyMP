# Maps: the editor and the `rp_mapa` resource

The map editor [`tools/map_editor.py`](../tools/map_editor.py) makes maps for an MDMP server. Its interface is in
Polish; this document gives the labels with their meaning. It has two modes:

- **your own map**: a new terrain (height grid, painted ground, water) and objects on it. The terrain leaves the editor
  as `.glb` models in pieces, which the server is to send to players, and as a height grid for the server (`getGroundZ`,
  path finding). Both work together with a map client;
- **the game's map**: objects on Valley, Oxbow or Backwood, that is on the game's own terrain, which cannot be changed.

The objects are the game's buildings and furniture, your own `.glb` models, clearing of the game's things (trees, stones,
plants), the spawn of new characters, named places, building bans and `[E]` markers. The server reads them with the
[`rp_mapa`](../server/resources/rp_mapa/main.lua) resource.

How to make a large map (size limits, terrain from PNG, an enlarged valley, commands without a window, uploading to the
server) is described step by step in [mapy-duze.md](mapy-duze.md).

## What works with which client

| Part of a map | With the current client | Notes |
|---|---|---|
| The game's buildings and furniture, rotation around the vertical | yes | a finished building (`all`), the frame only (`frame`) or the foundation (`none`) |
| Clearing (rectangle) and removing one thing of the game | yes | the things disappear for everyone and cannot be gathered |
| Spawn of new characters | yes | saved in the database like `setStart` |
| Named place („Okolica: …” (Surroundings) on the HUD) | yes | |
| Building ban (circle or rectangle) | yes | the ground under the map's buildings is protected too |
| `[E]` marker with a label and text | yes | the text shows in the chat after `E` |
| **Your own terrain** (`.glb`) and hiding the game's world | yes, from versions newer than 0.20.0-alpha | client and server with protocol 24; 0.20.0-alpha does not show it |
| **Your own `.glb` models**, pitch, roll and scale | **no** | needs a new client; they can already be placed in the editor |

The game is built on Unreal Engine 4. Its `.pak` files are signed, so new levels cannot be added to it. Research
(`client/game/research_model.cpp`, `docs/plan-v2.md`) showed that the client can, while the game runs, make a mesh with
collision (`ProceduralMeshComponent`) and a texture from a PNG file. Your own terrain rests on this:

1. `rp_mapa` reads the map file, starts the terrain resource from the export (`mapa_<name>`, `.glb` files only) and calls
   `setMapTerrain`. From then on the server takes its ground from `data/terrain/mapa_<name>.bin`, so the map's objects,
   spawn and animals stand on the new terrain.
2. The player downloads the pieces along with the server's other files. The client places them with collision, then
   hides the whole valley of the game (landscape, plants, rocks, water, buildings, sounds) and only then lets the
   character in.
3. A map without a spawn gives a spawn in the middle of the terrain.

Checked 2026-12-19 in the game, as a new player, on a 512 × 512 m map: pieces in 2.2 s, hiding the valley in 1 s, nothing
of the valley stays visible, the map's bench stands. The 0.20.0-alpha client and server cannot do this: upload such a map
only to a server newer than 0.20.0-alpha.

## Running

Python 3.9 or newer is needed with `tkinter`, which the Windows installer includes. No other libraries are needed. In the
tools package the editor is started by `edytor_map.bat`: it checks Python and says what is missing.

```powershell
python tools\map_editor.py
```

```powershell
python tools\map_editor.py moja.mdmap
```

Without a window:

| Command | Does |
|---|---|
| `python tools\map_editor.py --render map.mdmap picture.png` | a picture of the map from above, with objects |
| `python tools\map_editor.py --export map.mdmap SERVER_FOLDER` | the same as „Eksportuj na serwer” (Export to server) in the window |
| `python tools\map_editor.py --new map.mdmap --size 2048x2048 --hills 60` | a new map with its own terrain (options in [mapy-duze.md](mapy-duze.md#all-commands-without-a-window)) |
| `python tools\map_editor.py --info map.mdmap` | size, heights, export size and remarks |
| `python tools\map_editor.py --selftest` | checks the editor's files without a window (`ctest` runs it too) |

The editor reads the building and furniture catalogs from `gamedata/` in the repository (if present), from the server's
folder (`data/rp_building/buildings.json`, `data/rp_furniture/furniture.json`) and the Polish names from
`server/resources/rp_building/names.lua`. The editor finds the server in a folder beside `tools\` (`server\`,
`MDMP-server\` or another with `mdmp_server.exe` and `resources\`) by itself, and another one is chosen in the menu
**Plik → Folder serwera…** (File → Server folder). The choice is remembered in
`%USERPROFILE%\.mdmp\map_editor.json`. The game's things (trees, stones, plants) on a game map come from
`data/rp_gathering/<map>/`, and the game map's terrain from the grid `data/terrain/<map>.bin` or
`gamedata/grid_<map>.bin`. That is how [`tools/make_terrain_grid.py`](../tools/make_terrain_grid.py) writes them.

## A new map

**Plik → Nowa mapa…** (File → New map, Ctrl+N) asks for a name, the game map the server stands on, and the terrain:

- **the game's map**: the game's terrain read only, objects on it;
- **a copy of the game map's terrain**: the game's terrain as a starting point for your own;
- **flat** or **hills**: dimensions in metres, grid spacing (2 m), height and size of hills, random seed;
- **from PNG**: a grey height map (8 or 16 bits) with the lowest and highest height in metres.

The window shows at once how many points the grid will have and how much players will download. A 1 km map with a 2 m
grid is about 14 MB, 2 km about 56 MB, 4 km about 222 MB, and 8 km (the largest at a 2 m spacing) about 822 MB. The
game's terrain can later be turned into your own: **Mapa → Zrób z terenu mapy gry teren własny** (Map → Make own terrain
from the game map's terrain).

## The window

On the left are three tabs:

- **Narzędzia** (Tools): the tool, brush (radius, strength, hardness), flattening height, ground to paint, snapping of
  position and angle, grid spacing;
- **Paleta** (Palette): buildings, furniture and kinds of objects with a search, and a button adding your own `.glb`
  model;
- **Warstwy** (Layers): each layer can be visible, locked and "for the server". A layer not for the server is a sketch: it
  is saved in the project, but the server does not place it. Below is a filter of object kinds.

In the middle is the view of the map from above: terrain shading, ground, water, contour lines, grid, the game's things
and objects. On the right are the properties of the selected object: numbers in centimetres and degrees, confirmed with
Enter. Below them the list of problems (F7); clicking a problem shows the object.

### Shortcuts

| Key | Does |
|---|---|
| mouse wheel | zooms in and out |
| right or middle button, space + left | pans the view |
| Home / F / F3 | whole map / to selection / 3D view |
| V, P | select and move / insert from the palette |
| 1–5 | terrain: raise, lower, smooth, flatten, roughness |
| 6, L | paint the ground (grass, earth, rock, sand) / measure distance and slope |
| Esc | back to selecting |
| Shift+click, drag over empty space | adds to the selection / selects with a rectangle |
| arrows (Shift: ×10) | moves the selection by a grid step |
| Q/E or Ctrl+wheel (Shift: by 1°) | rotates |
| +/- or Shift+wheel | size of zones, scale of models; with a brush: radius |
| Ctrl+click with "flatten" | takes the height under the cursor |
| Del, Ctrl+D, Ctrl+C / Ctrl+V | deletes / duplicates / copies and pastes at the cursor |
| Ctrl+Z / Ctrl+Y | undo / redo (objects and terrain, 30 steps; a large map's terrain fewer, 15 at 4 km) |
| Ctrl+N, Ctrl+O, Ctrl+S | new / open / save |
| F7 / F5 | checks the map / exports to the server |

**Edycja → Postaw na terenie** (Edit → Put on terrain) sets the `z` of the selected objects to the ground. **Edycja →
Spłaszcz teren pod zaznaczonymi budynkami** (Edit → Flatten terrain under selected buildings) levels the ground under
their rectangles.

### The 3D view (F3)

A second window onto the same map: the terrain with shading and ground, water, objects as solids in their kinds' colours
and the brush outline. The tool, brush, layers and undo are shared with the main window, and changes show at once in both.

| Mouse and keys in the 3D view | Do |
|---|---|
| left button | terrain or ground brush, inserting from the palette, selecting and moving objects |
| right button (drag) | turns the camera |
| middle button or W A S D | moves the camera |
| wheel / Home | closer, farther / whole map |
| 1–6, V, P; Q/E; Del; Ctrl+Z, Ctrl+Y | as in the main window |

A clearing zone is drawn and a distance measured in the view from above. The game map's trees and stones appear only when
zoomed in (below 600 m). A very large map is drawn from every few grid points (8 km: every fifth), so small bumps are
better looked at from above. The view uses Windows OpenGL and nothing needs installing; when OpenGL does not work, F3
shows a simple still preview. `python tools\map_editor.py --render3d map.mdmap picture.png` writes such a view without
opening the window.

### Shaping the terrain in the game

On a map with its own terrain an administrator (permission `rp.map`) types `/teren` in the game. The brush acts on the
ground a few metres in front of the character, and everyone sees each stroke at once.

| Key | Does |
|---|---|
| ↑ / ↓ | raises / lowers (a hollow below the water level becomes a lake) |
| → | levels to the height the character stands at |
| ← | undoes the last stroke |
| PgUp / PgDn | radius 2, 4, 8, 16, 32 m |
| Home / End | strength 25–400 cm |
| Insert | paints a circle under the brush with the chosen game ground |
| Delete | next ground: grasses and forests (birch, maple, pine), mud, earth, ploughed sand, sand, snow |
| `/teren wszystko` | the chosen ground on the whole terrain (← undoes) |
| `/teren` | finishes |

The grounds are the game's own textures, loaded on the player's computer; nothing of them goes into the server's files or
packages. The border of the paint follows the grid's triangles (at a 2 m mesh to within about 2 m), without a smooth
transition. Unpainted places keep the export's picture.

The strokes are saved on the server in `data/rp_mapa/<map>.teren.json`. The file belongs to that one terrain; the program
on the computer does not load it, so after a new export of a terrain with the same name the strokes are applied to the
new one.

### Checking (F7)

Among others the editor finds:

- objects outside the map, without ground, under water, or a building and spawn on a slope over 30°;
- buildings and furniture not in the game's catalog, a model without a file;
- a second spawn (the first counts);
- your own map without a spawn;
- terrain higher or lower than 327 m (the server's grid cannot hold that) and an export larger than 1 GB.

## The `.mdmap` project file

A project is a zip archive the editor writes and opens. It holds:

- `map.json` (format 2): name, game map, mode (`custom` or `game`), terrain dimensions, water, layers and objects;
- `heights.bin`: heights in centimetres (float32, row by row, from `x0, y0`);
- `paint.bin`: four ground weights per vertex;
- `models/`: your own `.glb` models.

Do not put maps made from the game's data (exports from `gamedata/`) into the repository.

## Export to the server (F5)

The export writes into the server's folder:

| File | What it is |
|---|---|
| `data/rp_mapa/<game map>.json` | the map's objects for `rp_mapa` (format 1, described below) |
| `resources/mapa_<name>/` | own map only: the resource with the terrain for clients (`terrain/c_X_Y.glb`, `terrain/border.glb`: the edge with collision (sea floor or hills with a cliff), `terrain/water.glb`: water to the horizon, `terrain.json`, `models/`, `meta.xml`) |
| `data/terrain/mapa_<name>.bin` | own map only: the height grid for the server, in the format of `make_terrain_grid.py`; the current server reads only the game map's grid (`data/terrain/<map>.bin`), it will read this one together with a map client |

The resource's name comes from the map's name: lower case, without Polish characters, with the prefix `mapa_`. The terrain
is cut into pieces of 64 × 64 grid meshes, and a map larger than 1024 such pieces (over 4 km at 2 m) into 128 × 128. Each
piece has its own ground picture (256 × 256, at 128 meshes 512 × 512) and collision. A single file can be at most 16 MB,
and the players' files of all the server's resources together 1 GB (at most 4096 files).

Axes: the point `(x, y, z)` in `.glb` is `(x, z, y) / 100` in the game. glTF has the Y axis up and metres, the game has Z
up and centimetres (as in [`client/game/glb.h`](../client/game/glb.h)).

After exporting type `/mapa wczytaj` (load) in the game or restart the server.

## The `rp_mapa` resource

The `rp` gamemode switches it on by itself. It reads `data/rp_mapa/<server map>.json` at start and after `/mapa wczytaj`.
When the resource stops, everything it placed disappears and the game's things come back.

| Setting | Default | Does |
|---|---|---|
| `file` | empty, that is `<map>.json` | another file name in `data/rp_mapa/` |
| `setStart` | `true` | the map's spawn changes the spawn of new characters (`exports.rp_characters:setStart`) |

| Command | Permission | Does |
|---|---|---|
| `/mapa` | `rp.map` | says how many objects stand, how many game things were removed, how many skipped and whether building is allowed here |
| `/mapa wczytaj` | `rp.map` | reads the file again, for example after an export from the editor |

The `admin` group has `rp.*`, so it has `rp.map` too. The admin grants it to another group with
`/uprawnienie <group> rp.map dodaj` ([administration](gamemode.md#administration)).

Another map's file (the `map` field differs from the server's map), broken JSON or an object with an error place nothing
wrong. The server's log then shows `map valley: object 7 (building) left out: ...` or `the map file ... cannot be read`,
and `/mapa` says „Mapa niewczytana: …” (Map not loaded). After loading, the log says what stands:

```
the map valley: building 2, furniture 1, clear 1, remove 1, spawn 1, place 1, protect 1, marker 1; 4 of the game's things cleared, 2 left out
```

`exports.rp_mapa:getStart()` gives the map's spawn `{ x, y, z, yaw }` or `nil`.
`exports.rp_building:reserve(owner, areas)` (used by `rp_mapa`) replaces that owner's areas where players cannot build. An
area is `{ x, y, radius }` or `{ x, y, hx, hy, yaw }`; at most 4000. An empty list frees the areas.

### The format of `data/rp_mapa/<map>.json`

```json
{
  "format": 1,
  "map": "valley",
  "name": "Osada nad rzeką",
  "layers": [{ "id": "base", "name": "Mapa", "server": true }, { "id": "l1", "name": "Szkic", "server": false }],
  "objects": [
    { "id": 1, "type": "building", "row": "House1", "x": 8000, "y": 0, "z": 1250, "yaw": 0, "built": "all", "hx": 300, "hy": 300 },
    { "id": 2, "type": "spawn", "x": 500, "y": 500, "yaw": 90 }
  ]
}
```

Units: `x`, `y`, `z` and sizes in centimetres, `yaw` in degrees from the +X axis towards +Y. Without `z` the height comes
from the map's terrain (`getGroundZ`). Objects of layers with `"server": false` are skipped by the server. The file can
have at most 4000 objects.

| `type` | Fields | Does |
|---|---|---|
| `building` | `row` (a `DT_ListOfBuildings` row), `yaw`, `built` (`all`, `frame`, `none` or a mask of parts), `hx`, `hy` (half sizes, 300), `clear` (`true`) | a game building; the ground under it (with a metre of margin) is cleared of the game's things and protected from building |
| `furniture` | `row` (a `DT_ListOfFurniture` row), `yaw` | game furniture; protects a circle of 1 m radius |
| `clear` | `hx`, `hy` (1–5000), `yaw` | removes the game's things from a rectangle |
| `remove` | `radius` (60, at most 500) | removes the game's things from a small circle, for example one tree |
| `spawn` | `yaw` | the spawn of new characters, 110 cm above the ground; the first counts |
| `place` | `name` (up to 64 bytes), `radius` | a named place: „Okolica: …” on the HUD when the character is in the circle |
| `protect` | `radius` or `hx`, `hy`, `yaw` | a building ban for players |
| `marker` | `label`, `prompt` (up to 64 bytes), `text` (up to 300), `range` (250), `show` (3000) | a marker 1 m above the ground; with a `prompt` it can be used with `E`, and then `text` shows in the chat |
| `model` | `file`, `yaw`, `pitch`, `roll`, `scale`, `collision` | your own model; **still skipped** (needs a new client) |

An own map also has the field `terrain`: `{ "resource": "mapa_<name>", "hideGameWorld": true, "manifest": {...} }`.
`manifest` is the contents of `terrain.json` of the terrain resource: pieces, bounds, water. A file with this field is not
placed by the current `rp_mapa`, because its objects stand on a terrain the client does not show yet. The log then says
`the map file ... is of a map with a terrain of its own`.

### Test

[`tests/test_map.cpp`](../tests/test_map.cpp) checks that these work:

- loading the file and what the player sees (buildings, furniture, cleared things, spawn, place, marker with `E`);
- `/mapa` with and without permission, and the protected areas;
- `/mapa wczytaj` after changing the file;
- rejecting another map's file, broken JSON and a map with its own terrain whose resource is missing;
- cleaning up after stopping the resource.

`ctest -R map` runs it together with the editor's test (`--selftest`).
