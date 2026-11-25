"""Development tool: which loaded Blueprint functions call a function with one of the given names (read only).

Blueprint bytecode refers to a called function either by name (the 12 byte FScriptName of a virtual call) or by pointer
(a final call). Both are searched for after the call instructions, so a hit is very likely a call, not proof of one.

    python -I find_callers.py Name [Name ...]
    python -I find_callers.py --calls Class.Function [...]    what those functions call
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ue_probe import Game, Unreal  # noqa: E402

BY_NAME = (0x1B, 0x45)              # EX_VirtualFunction, EX_LocalVirtualFunction
BY_POINTER = (0x1C, 0x46, 0x68)     # EX_FinalFunction, EX_LocalFinalFunction, EX_CallMath


def main():
    arguments = sys.argv[1:]
    if not arguments:
        sys.exit(__doc__)
    show_calls = arguments[0] == "--calls"
    wanted = set(arguments[1:] if show_calls else arguments)
    u = Unreal(Game())
    g = u.g
    functions = {}
    for obj in u.objects():
        if u.object_name(u.class_of(obj)) in ("Function", "DelegateFunction", "SparseDelegateFunction"):
            functions[obj] = (u.object_name(g.ptr(obj + 0x20)), u.object_name(obj))
    # the name index of every function name, to recognise calls by name
    by_index = {}
    for obj, (_, name) in functions.items():
        by_index[g.i32(obj + 0x18)] = name

    def calls_of(obj):
        flags = g.unpack(obj + 0xB0, "<I")[0]
        if flags & 0x400:
            return []
        data, num, cap = g.unpack(obj + 0x60, "<Qii")
        code = g.read(data, num) if 0 < num <= cap < (4 << 20) else None
        if not code:
            return []
        out = []
        for i in range(len(code) - 8):
            op = code[i]
            if op in BY_NAME and i + 13 <= len(code):
                comparison, display, number = struct.unpack_from("<iii", code, i + 1)
                if comparison == display and number == 0 and comparison in by_index:
                    out.append(("by name", by_index[comparison]))
            elif op in BY_POINTER:
                target = struct.unpack_from("<Q", code, i + 1)[0]
                if target in functions:
                    out.append(("direct", ".".join(functions[target])))
        return out

    for obj, (owner, name) in functions.items():
        full = f"{owner}.{name}"
        if show_calls:
            if full in wanted:
                seen = []
                for how, called in calls_of(obj):
                    if called not in seen:
                        seen.append(called)
                print(f"{full} calls ({len(seen)}):")
                for called in seen:
                    print("     ", called)
        else:
            hits = sorted({called.split(".")[-1] for _, called in calls_of(obj) if called.split(".")[-1] in wanted})
            if hits:
                print(f"{full}  ->  {', '.join(hits)}")


if __name__ == "__main__":
    main()
