"""Reads terrain_<map>.bin written by the research client (client/game/research_terrain.h) and says what is in it.

    python -I tools/terrain_view.py terrain_Map_Persistent.bin [picture.png]

Prints the extent of the ground, the heights and the kinds of things the lines met; with a second argument it draws a
picture (plain PNG, no libraries): the ground in shades, the places the navigation mesh has in green, water and the rest as the
kinds say. The file is the game's own content: never to be committed or published.
"""
import json
import struct
import sys


def load(path):
    with open(path, "rb") as f:
        head = json.loads(f.readline())
        n = head["width"] * head["height"]
        ints = lambda: struct.unpack(f"<{n}i", f.read(4 * n))
        ground, top, nav = ints(), ints(), ints()
        kind = f.read(n)
    return head, ground, top, nav, kind


NONE = -2147483648


def write_png(path, w, h, rows):
    import zlib
    def chunk(tag, data):
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))
    raw = b"".join(bytes([0]) + bytes(row) for row in rows)
    with open(path, "wb") as f:
        f.write(bytes([137]) + b"PNG" + bytes([13, 10, 26, 10]) + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def main():
    head, ground, top, nav, kind = load(sys.argv[1])
    w, h, step = head["width"], head["height"], head["step"]
    print({k: v for k, v in head.items() if k != "kinds"})
    have = [(i % w, i // w) for i, g in enumerate(ground) if g != NONE]
    if not have:
        return print("no ground at all")
    xs, ys = [p[0] for p in have], [p[1] for p in have]
    print(f"ground in {len(have)} of {len(ground)} cells; x {head['x0'] + min(xs) * step} .. {head['x0'] + max(xs) * step}, "
          f"y {head['y0'] + min(ys) * step} .. {head['y0'] + max(ys) * step} (cm)")
    zs = sorted(g for g in ground if g != NONE)
    print(f"height cm: lowest {zs[0]}, median {zs[len(zs) // 2]}, highest {zs[-1]}")
    counts = {}
    for k in kind:
        counts[k] = counts.get(k, 0) + 1
    for k, c in sorted(counts.items(), key=lambda p: -p[1])[:25]:
        print(f"  {c:7d}  {head['kinds'][k] if k < len(head['kinds']) else '(more)'}")
    print("navigation cells:", sum(1 for v in nav if v != NONE))
    if len(sys.argv) > 2:
        lo, hi = zs[0], zs[-1]
        rows = [bytearray(w * 3) for _ in range(h)]
        for i, g in enumerate(ground):
            x, y = i % w, h - 1 - i // w
            px = rows[y]
            if g == NONE:
                px[x * 3:x * 3 + 3] = bytes((0, 0, 0))
                continue
            v = int(40 + 200 * (g - lo) / max(1, hi - lo))
            name = head["kinds"][kind[i]] if 0 < kind[i] <= len(head["kinds"]) else ""
            color = (v, v, v)
            if nav[i] != NONE:
                color = (v // 2, v, v // 2)
            elif "ater" in name or "Ocean" in name or "River" in name:
                color = (30, 60, 200)
            px[x * 3:x * 3 + 3] = bytes(color)
        write_png(sys.argv[2], w, h, rows)


if __name__ == "__main__":
    main()
