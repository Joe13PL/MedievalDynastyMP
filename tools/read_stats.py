"""Development tool: the local player's needs and the switches around them, read from the running game (read only).

    python -I read_stats.py                 once
    python -I read_stats.py --watch 60 5    every 5 s for 60 s
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ue_probe import Game, Unreal  # noqa: E402

FLOATS = ["health", "MaxHealth", "Food", "water", "Stamina", "Poison"]  # the game's own spelling
STAT_FLAGS = ["GodMode", "Dead"]
STATE_FLAGS = ["bUnlimitedHP", "bUnlimitedStamina", "bUnlimitedFood", "bUnlimitedWater"]
PAWN_VALUES = ["sprintingSpeed", "ShouldSprint"]


def value(u, obj, name, fmt):
    offset = u.offset_of(obj, name) if obj else None
    got = u.g.unpack(obj + offset, fmt) if offset is not None else None
    return got[0] if got else None


def report(u, engine):
    chain = dict(u.player_chain(engine))
    pawn, controller = chain["pawn"], chain["controller"]
    if not pawn or "PlayerCharacter" not in u.object_name(u.class_of(pawn)):
        return "no character in the world (" + u.describe(pawn) + ")"
    stats = u.member(pawn, "BP_CharacterStatsComponent")
    state = u.member(controller, "PlayerState")
    parts = []
    for name in FLOATS:
        v = value(u, stats, name, "<f")
        parts.append(f"{name} {v:.2f}" if v is not None else f"{name} ?")
    parts += [f"{n} {value(u, stats, n, '<B')}" for n in STAT_FLAGS]
    parts += [f"{n} {value(u, state, n, '<B')}" for n in STATE_FLAGS]
    parts.append(f"sprintingSpeed {value(u, pawn, 'sprintingSpeed', '<f')}")
    return "  ".join(parts)


def main():
    unreal = Unreal(Game())
    engine = unreal.find_engine()
    watch = len(sys.argv) > 2 and sys.argv[1] == "--watch"
    seconds = int(sys.argv[2]) if watch else 0
    every = float(sys.argv[3]) if watch and len(sys.argv) > 3 else 5.0
    end = time.time() + seconds
    while True:
        print(time.strftime("%H:%M:%S"), report(unreal, engine), flush=True)
        if time.time() >= end:
            break
        time.sleep(every)


if __name__ == "__main__":
    main()
