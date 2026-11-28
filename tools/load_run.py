"""Runs a server with the Roleplay gamemode in a folder of its own and mdmp_load against it, once for every scenario.

    python tools/load_run.py [--seconds 60] [--players 25 50 100 200] [--scenario crowd spread] [--rate 10]

Uses build/ (tools/build.bat). "crowd": everybody stays where the game starts a new character, so each sees as many
others as view_players lets them. "spread": players stand 8000 units (80 m) apart, with the movement check off so that
they can be put there. The results and the server's own "status" lines are printed; the logs stay in the folder named.
"""
import argparse
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
SCENARIOS = {"crowd": (0, "enforce"), "spread": (8000, "off")}


def run(players, scenario, seconds, folder, port, rate):
    spread, movement = SCENARIOS[scenario]
    place = folder / f"{scenario}-{players}"
    place.mkdir(parents=True)
    config = [
        "name load", f"port {port}", "bind 127.0.0.1", "map valley", f"max_players {max(players, 100)}",
        f"movement_check {movement}", f"resources {(ROOT / 'server' / 'resources').as_posix()}", "gamemode rp",
        f"data {(place / 'data').as_posix()}", f"accounts {(place / 'core.db').as_posix()}",
        f"identity {(place / 'identity').as_posix()}",
    ]
    if movement == "off":
        config.append("setting rp_policy.movement off")
    (place / "server.cfg").write_text("\n".join(config) + "\n", encoding="utf-8")
    log = open(place / "server.log", "w", encoding="utf-8", errors="replace")
    server = subprocess.Popen([str(BUILD / "mdmp_server.exe"), "--config", str(place / "server.cfg")], cwd=place,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    lines = []

    def read():
        for raw in server.stdout:
            line = raw.decode("utf-8", errors="replace").rstrip()
            lines.append(line)
            log.write(line + "\n")

    reader = threading.Thread(target=read, daemon=True)
    reader.start()
    time.sleep(1.5)
    load = subprocess.Popen([str(BUILD / "mdmp_load.exe"), "--server", f"127.0.0.1:{port}", "--players", str(players),
                             "--seconds", str(seconds), "--spread", str(spread), "--pid", str(server.pid), "--rate",
                             str(rate)],
                            stdout=subprocess.PIPE, text=True, encoding="utf-8", errors="replace")
    out = []
    measured = 0
    for line in load.stdout:
        out.append(line.rstrip())
        if "in the world after" in line:
            measured = time.time()
            # the server's own words about the middle of what is measured
            threading.Timer(10 + seconds - 2, lambda: (server.stdin.write(b"status\n"), server.stdin.flush())).start()
    load.wait()
    time.sleep(0.5)
    server.stdin.write(b"quit\n")
    server.stdin.flush()
    try:
        server.wait(timeout=60)
    except subprocess.TimeoutExpired:
        server.kill()
    reader.join(timeout=5)
    log.close()
    print(f"--- {scenario}, {players} players" + ("" if measured else " (never measured)"))
    for line in out:
        if not line.startswith("  ") or "failed" in line:
            print(line)
    for line in lines:
        if "encrypted connection(s)" in line:
            print("server " + line)
    errors = [line for line in lines if "ERROR" in line or "FATAL" in line]
    print(f"errors in the server's log: {len(errors)}")
    for line in errors[:5]:
        print("  " + line)


def main():
    arguments = argparse.ArgumentParser()
    arguments.add_argument("--seconds", type=int, default=60)
    arguments.add_argument("--players", type=int, nargs="+", default=[25, 50, 100, 200])
    arguments.add_argument("--scenario", nargs="+", default=list(SCENARIOS), choices=list(SCENARIOS))
    arguments.add_argument("--port", type=int, default=7790)
    arguments.add_argument("--rate", type=float, default=10, help="players connecting in a second")
    options = arguments.parse_args()
    folder = Path(tempfile.mkdtemp(prefix="mdmp_load_run_"))
    print(f"logs and server folders in {folder}")
    for scenario in options.scenario:
        for players in options.players:
            run(players, scenario, options.seconds, folder, options.port, options.rate)
            sys.stdout.flush()
    return 0


if __name__ == "__main__":
    sys.exit(main())
