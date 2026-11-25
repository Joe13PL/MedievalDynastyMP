"""Development tool: what a Blueprint function or event does, as far as calls, strings and numbers show (read only).

An event is a stub that jumps into its class's "ubergraph": the listing then starts at the event's entry point there and
shows what follows (which can run past the end of the event). It is a reading aid, not a disassembler: variables and
branches are not shown.

    python -I trace_event.py Class.Function [Class.Function ...] [--bytes N]
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ue_probe import Game, Unreal  # noqa: E402


def main():
    arguments = sys.argv[1:]
    length = 500
    if "--bytes" in arguments:
        at = arguments.index("--bytes")
        length = int(arguments[at + 1])
        del arguments[at:at + 2]
    if not arguments:
        sys.exit(__doc__)
    u = Unreal(Game())
    g = u.g
    functions = {o: f"{u.object_name(g.ptr(o + 0x20))}.{u.object_name(o)}" for o in u.objects()
                 if u.object_name(u.class_of(o)) == "Function"}
    named = {v: k for k, v in functions.items()}
    by_index = {g.i32(o + 0x18): u.object_name(o) for o in functions}

    def script(fn):
        at, size, _ = g.unpack(fn + 0x60, "<Qii")
        return g.read(at, size) or b""

    def listing(code, start, limit):
        out, i = [], start
        while i < min(len(code), start + limit):
            op = code[i]
            if op in (0x1B, 0x45) and i + 13 <= len(code):
                c, d, n = struct.unpack_from("<iii", code, i + 1)
                if c == d and n == 0 and c in by_index:
                    out.append((i, "call " + by_index[c]))
                    i += 13
                    continue
            if op in (0x1C, 0x46, 0x68) and i + 9 <= len(code):
                target = struct.unpack_from("<Q", code, i + 1)[0]
                if target in functions:
                    name = functions[target]
                    if not name.startswith(("KismetMathLibrary.", "KismetArrayLibrary.")):
                        out.append((i, "call " + name))
                    i += 9
                    continue
            if op == 0x1F:
                end = code.find(b"\0", i + 1)
                text = code[i + 1:end]
                if 2 <= len(text) <= 80 and all(32 <= b < 127 for b in text):
                    out.append((i, f"'{text.decode()}'"))
                    i = end + 1
                    continue
            if op == 0x04 and i + 1 < len(code) and code[i + 1] == 0x0B:
                out.append((i, "-- return --"))
            i += 1
        return out

    for wanted in arguments:
        fn = named.get(wanted)
        if not fn:
            print(f"{wanted}: not loaded")
            continue
        code = script(fn)
        owner = wanted.split(".")[0]
        graph = named.get(f"{owner}.ExecuteUbergraph_{owner[:-2] if owner.endswith('_C') else owner}")
        entry = None
        if graph and fn != graph and len(code) < 80:
            # the stub ends with: call the ubergraph with EX_IntConst <entry point>
            position = code.rfind(b"\x1d")
            if position >= 0 and position + 5 <= len(code):
                value = struct.unpack_from("<i", code, position + 1)[0]
                if 0 <= value < len(script(graph)):
                    entry = value
        if entry is None:
            print(f"{wanted} ({len(code)} bytes):")
            lines = listing(code, 0, max(length, len(code)))
        else:
            print(f"{wanted}: enters the ubergraph at {entry}:")
            lines = listing(script(graph), entry, length)
        for position, text in lines[:80]:
            print(f"    {position:6} {text}")


if __name__ == "__main__":
    main()
