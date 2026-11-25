"""Development tool: how smoothly a remote player's avatar moves in the running game (read only).

Run the bot with --follow 1 (it walks round the player always the same way) and stand still in the game. Every step of the
avatar against that direction is an error of the synchronisation.

    python -I measure_motion.py [seconds]
"""
import math
import os
import statistics
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ue_probe import Game, Unreal  # noqa: E402


def main():
    seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 42.0
    u = Unreal(Game())
    g = u.g

    def alive(obj):
        index = g.i32(obj + 0xC)
        item = g.ptr(u.chunks + 8 * (index // 0x10000)) + 24 * (index % 0x10000)
        return g.ptr(item) == obj and not g.i32(item + 8) & (1 << 29)

    body = None
    for obj in u.objects():
        if u.object_name(u.class_of(obj)) == "SkeletalMeshActor" and not u.object_name(obj).startswith("Default__") and alive(obj):
            component = u.member(obj, "SkeletalMeshComponent")
            if u.object_name(u.member(component, "SkeletalMesh")).startswith("S_Player_M_Head"):
                body = obj
    if not body:
        sys.exit("no avatar in the world")
    engine = u.find_engine()
    root = u.member(body, "RootComponent")
    player_root = u.player_chain(engine)[-1][1]
    at = root + u.offset_of(root, "RelativeLocation")
    player_at = player_root + u.offset_of(player_root, "RelativeLocation")

    samples = []  # (time, avatar x, y), one per change of the avatar's position
    player_first = g.unpack(player_at, "<ff")
    player_moved = 0.0
    start = time.perf_counter()
    last = None
    next_player = 0.0
    while (now := time.perf_counter() - start) < seconds:
        position = g.unpack(at, "<ff")
        if position and position != last:
            samples.append((now, position[0], position[1]))
            last = position
        if now >= next_player:
            next_player = now + 0.1
            player_moved = max(player_moved, math.dist(g.unpack(player_at, "<ff"), player_first))
        time.sleep(0.001)

    centre = player_first
    steps = []  # (dt, signed distance along the circle, moving?)
    for (t0, x0, y0), (t1, x1, y1) in zip(samples, samples[1:]):
        a0, a1 = math.atan2(y0 - centre[1], x0 - centre[0]), math.atan2(y1 - centre[1], x1 - centre[0])
        turn = (a1 - a0 + math.pi) % (2 * math.pi) - math.pi
        radius = math.dist((x1, y1), centre)
        steps.append((t1 - t0, turn * radius, t1))

    print(f"measured {seconds:.0f} s, {len(samples)} position changes, the player moved at most {player_moved:.0f} cm")
    if len(steps) < 20:
        sys.exit("too little movement to judge")
    moving = [s for s in steps if s[0] < 0.25]  # without the pauses of the standing phase
    intervals = sorted(s[0] * 1000 for s in moving)
    backwards = [-s[1] for s in moving if s[1] < -0.3]
    jumps = sum(1 for s in moving if abs(s[1]) > 40)
    # unevenness: how far each step is from the speed of its surroundings (0.4 s)
    errors = []
    for i in range(len(moving)):
        window = [moving[j] for j in range(max(0, i - 20), min(len(moving), i + 21)) if abs(moving[j][2] - moving[i][2]) < 0.2]
        duration = sum(w[0] for w in window)
        if duration > 0.1:
            speed = sum(w[1] for w in window) / duration
            if abs(speed) > 60:
                errors.append((abs(moving[i][1] - speed * moving[i][0]), abs(speed * moving[i][0])))
    print(f"time between updates: median {statistics.median(intervals):.1f} ms, 95% under {intervals[int(len(intervals) * .95)]:.1f} ms, "
          f"worst {intervals[-1]:.1f} ms")
    frame = statistics.median(intervals)
    stalls = [v for v in intervals if v > 1.5 * frame]
    lost = sum(round(v / frame) - 1 for v in stalls)
    print(f"holds (no movement for more than 1.5 usual intervals): {len(stalls)}, in them {lost} frames without movement "
          f"= {100 * lost / (lost + len(intervals)):.1f}% of frames")
    print(f"steps backwards:{len(backwards)} ({100 * len(backwards) / len(moving):.1f}% of updates), "
          f"largest {max(backwards, default=0):.1f} cm, sum {sum(backwards):.0f} cm")
    print(f"jumps over 40 cm in one update: {jumps}")
    if errors:
        print(f"unevenness: a step differs from the local speed by {sum(e for e, _ in errors) / len(errors):.2f} cm on average "
              f"= {100 * sum(e for e, _ in errors) / sum(s for _, s in errors):.0f}% of a step")


if __name__ == "__main__":
    main()
