"""Turns the research scan terrain_<map>.bin (tools/terrain_view.py, client/game/research_terrain.h) into the grid a server
can walk NPCs on: for every cell the ground's height (cm, int16) and flags. Writes gamedata/grid_<name>.bin (never
committed: it is the game's own data) and prints what share of the map can be walked.

    python -I tools/make_terrain_grid.py dist/client/terrain_Map_Persistent.bin valley

File: a line of JSON (map, x0, y0, step, width, height, the flags), then width*height int16 heights (little endian, row
after row from y0, each row from x0; -32768 = no ground), then width*height bytes of flags:
    1 ground    2 blocked (a tree, rock, building or the like stands above the ground)    4 steep (over 40 degrees)
    8 road or river (the game's spline meshes)    16 the edge of the map (no ground within 3 cells)
"""
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from terrain_view import NONE, load  # noqa: E402

GROUND, BLOCKED, STEEP, SPLINE, EDGE = 1, 2, 4, 8, 16
HIGH = 120  # cm above the ground that stops a walker
STEEP_DZ = 0.84  # tan(40 degrees)


def main():
    path, name = sys.argv[1], sys.argv[2]
    head, ground, top, nav, kind = load(path)
    w, h, step = head["width"], head["height"], head["step"]
    kinds = head["kinds"]
    flags = bytearray(w * h)
    heights = [0] * (w * h)
    for i, g in enumerate(ground):
        if g == NONE:
            heights[i] = -32768
            continue
        heights[i] = max(-32767, min(32767, g))
        flags[i] |= GROUND
    for i, g in enumerate(ground):
        if g == NONE:
            continue
        x, y = i % w, i // w
        name_of = kinds[kind[i] - 1] if 0 < kind[i] <= len(kinds) else ""
        if top[i] != NONE and top[i] - g > HIGH and "Landscape" not in name_of:
            flags[i] |= BLOCKED
        if "SplineMesh" in name_of:
            flags[i] |= SPLINE
        around = [heights[j] for j in (i - 1 if x else -1, i + 1 if x < w - 1 else -1, i - w if y else -1,
                                      i + w if y < h - 1 else -1) if j >= 0 and heights[j] != -32768]
        if len(around) < 4:
            flags[i] |= EDGE
        elif max(abs(a - g) for a in around) > STEEP_DZ * step:
            flags[i] |= STEEP
    out = {"map": name, "x0": head["x0"], "y0": head["y0"], "step": step, "width": w, "height": h,
           "flags": {"ground": GROUND, "blocked": BLOCKED, "steep": STEEP, "road": SPLINE, "edge": EDGE}}
    target = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "gamedata", f"grid_{name}.bin")
    os.makedirs(os.path.dirname(target), exist_ok=True)
    with open(target, "wb") as f:
        f.write((json.dumps(out) + "\n").encode())
        f.write(struct.pack(f"<{w * h}h", *heights))
        f.write(bytes(flags))
    total = sum(1 for v in flags if v & GROUND)
    free = sum(1 for v in flags if v & GROUND and not v & (BLOCKED | STEEP | EDGE))
    print(f"{target}: {w}x{h} cells of {step} cm; ground {total}; walkable {free} ({100 * free / max(1, total):.1f}% of the ground); "
          f"blocked {sum(1 for v in flags if v & BLOCKED)}, steep {sum(1 for v in flags if v & STEEP)}, "
          f"road/river {sum(1 for v in flags if v & SPLINE)}")


if __name__ == "__main__":
    main()
