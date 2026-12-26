# TODO

**The project is no longer developed** (since 2026-12-26): this is the list of what is left for those willing.

Every gap found in the work goes here at once, with what "done" means. An item leaves the list only once it is done and
checked; what happens in the game is checked by a screenshot or a log from the game, not by a test alone. Decisions of the
project's owner (release, VPS, version bump) are marked as such and wait for them.

## Maps with their own terrain ([mapy.md](mapy.md), [plan-v2.md](plan-v2.md))

Stages 1 and 2 are done (2026-12-19, `3d676bc`, `1712c43`). What is left:

1. **The ground up close.** Under one's feet the terrain is a single blot of colour (a 256 px picture per piece a few hundred
   metres a side). Done when: up close the grain of the ground is seen (a texture repeated on the piece or more exact
   pictures), without waves and without a cloth texture, checked by a screenshot in the game.
2. **Stalls on entering a large map.** The longest terrain piece stops a frame for 140 ms, and hiding the valley for 190 ms
   (an 8 × 8 km map; the other timings in [mapy-duze.md](mapy-duze.md)). Done when: no frame on entry takes more than 100 ms
   (a piece's collision cooked in the background or smaller pieces; the valley's heaviest objects one per frame). To try:
   `bUseAsyncCooking` of the terrain component (the character enters only once the collision exists).
3. **Swimming.** One cannot swim in a map's water: a character that walks in up to the chest returns to the shore
   (`rp_mapa`). Done when: in a map's water the game switches on its swimming state, checked in the game.
4. **The water guard in the game.** The threshold from the repository (30 cm below the water level) and the return to the
   last dry place were not checked in the game. Done when: at (−11100, −24500) of the map `testymapa8` a character walks into
   deep water and returns to the shore it came from.
5. **Stage 3: widening the valley.** The valley stays, and new land joins its edge without a step
   ([plan-v2.md](plan-v2.md)).
6. **Stage 4: an editor in the game** (free camera, live brushes, placing the game's objects, saving on the server).

## An editor in the game (stage 4, chosen by the owner: models and textures from the engine)

The owner's order (2026-12-19): first shaping the terrain, then textures, trees and lakes, placing the game's models last.

1. **Terrain brushes in the game** (`/teren`) — checked in the game on 2026-12-19: a hill, a hollow below the water (it
   floods), levelling, undo, walking up the hill (collision), saved after entering again; rebuilding a piece up to 16 ms.
   Left: on steep slopes the map's ground texture stretches and streaks show on it; two players at once in the game.
2. **More brushes**: smoothing, a preview of the brush outline in the world (now it acts 2 m + radius in front of the
   character, with no marker). Also the strips by the water: raising and lowering can leave ground at the height of the water
   surface (levelling already guards against it); done when: no point after a stroke is closer than 15 cm to the water level.
3. **The game's ground textures** (Insert / Delete / `/teren wszystko`): written, the bot tests pass (23/23), but **NOT
   CHECKED IN THE GAME** (never yet seen on the screen); waits for a trial in the game (looks, repetition every 4 m, rebuild
   time with collision). Then: smooth transitions between grounds (research: whether the game has a material blending by
   vertex colours), the ground's "pack" texture (roughness), the map's default ground chosen in the desktop program.
4. **Lakes**: now a lake arises only by digging a hollow below the map's single water level (a map without water has no
   lakes). Done when: setting a water surface in the game at a chosen place and height.
5. **The game's trees and plants** with a brush on a map's terrain. First research in the game: the tree models and how to
   place them so that they can be felled.
6. **Placing the game's buildings and furniture** (`/edytor`): the game's list, the game's ghost, removing, saving on the
   server.
7. **A free camera and pointing with the cursor.** Research: whether the trace from `PlayerControl::Sees` gives a point; a
   flying mode.
8. The desktop program does not load strokes or objects from the game; after a new export of the terrain the strokes from
   `data/rp_mapa/<map>.teren.json` are applied to the new one.

## Map editor (program)

1. **3D view: what is not there yet.** Clearing zones and measuring cannot be drawn in 3D (only from above), objects are
   plain solids without models, on an 8 km map the mesh is sparser also up close. Done when: drawing a zone and measuring in
   3D, your own `.glb` seen as a model, a full mesh up close.

## Done

- Map editor: a 3D view with editing (F3), through Windows' OpenGL with nothing to install: brushes, inserting and moving
  objects, camera; checked by picture and synthetic clicks on a test map, 8 km and the game's map.

- 2026-12-19, maps: **strips by the water** (the export moves the ground 15 cm away from the water level; a screenshot of the
  flat middle of `testymapa8` without strips), **terrain switched on while players are in the world** (`rp_mapa` moves them
  to the map's spawn; in the game: terrain in 0.4 s, player on the terrain), **spawn from an own map after going back to the
  valley** (`clearStart` and a fix of a race in reading the spawns in `rp_characters`; in the game a new character starts in
  the valley), **returning to a server with the valley** (no change: the client stays in the world until the game is closed
  anyway, `docs/players.md`).
- 2026-12-19, maps: **a returning character after your own terrain is switched on** (`rp_mapa`, `onPlayerSpawn`: a character
  that does not stand on the map's terrain goes after 0.5 s to the map's spawn; in the game: Adam Probny from a spot in the
  valley to the map's spawn).
- 2026-12-19, maps: **terrain material** (a flat normal map and without the repeating texture of the shoe material;
  screenshots in the game at noon: no waves or cloth sheen).
- 2026-12-19, maps: **sea and lakes** (a character does not go deep, so it does not reach the end of the bottom; `rp_mapa`
  sends it back to the last dry place). Checked in the game only with a shallower threshold and right after restarting the
  resource (the character returned to the map's spawn, not to the last dry place).
- 2026-12-19, maps: **large map timing** measured (an 8 × 8 km map in the game), after fixing two bugs because of which maps
  with more than about 960 files did not download at all: the server could not send a file list larger than 64 KB, and the
  client asked for all files in one packet (test `thousands of files`). Hiding the valley spread over frames (it was one stop
  of more than 1 s).
