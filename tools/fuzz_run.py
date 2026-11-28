"""Runs the fuzz programs of build-fuzz at once and says how each ended (tools/fuzz.bat builds them first).

    python tools/fuzz_run.py <seconds> [name ...]

A program's output goes to build-fuzz/logs/<name>.log. A case it found is in build-fuzz/findings/<name>-...; run the
program with that file as its only argument to see it again. The server's fuzzer lives across cases, so it also writes
its last ones (findings/server-history.bin): MDMP_FUZZ_REPLAY=<that file> runs them again in order.
"""
import os
import random
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build-fuzz"
# the longest case of each, and how long one case may take before it counts as stuck
TARGETS = {
    "datagram": (16384, 20),
    "enet": (16384, 20),
    "server": (4096, 120),  # a case may wait for the database, and now and then a new server is set up
    "client": (65536, 20),
    "ui": (32768, 25),
    "sql": (4096, 10),
}


def seeds(name, folder):
    """A few cases to start from, where random bytes would take long to get anywhere."""
    folder.mkdir(parents=True, exist_ok=True)

    def put(label, data):
        (folder / f"seed-{label}").write_bytes(data)

    if name == "sql":
        statements = [
            "SELECT balance FROM bank WHERE owner = ?",
            "INSERT OR IGNORE INTO bank(owner, balance) VALUES(?, 0)",
            "INSERT INTO t(a, b) VALUES(?, ?) ON CONFLICT(a) DO UPDATE SET b = excluded.b",
            "UPDATE t SET a = MIN(100, a + ?) WHERE b == 'x''y' -- c",
            "CREATE TABLE t(id INTEGER PRIMARY KEY, `key` VARCHAR(64) NOT NULL, x INTEGER CHECK(x >= 0))",
            "SELECT 1.5e+10, .5, 0x1F, x'0A' /* c */ || \"a b\" FROM t; ",
            "WITH a AS (SELECT 1 AS n) SELECT * FROM a UNION SELECT 2",
        ]
        for i, sql in enumerate(statements):
            put(i, sql.encode())
    if name == "server":
        # a case is a row of things the players do: long ones to start from (the same bytes every time)
        noise = random.Random(1)
        for i in range(40):
            put(i, bytes(noise.getrandbits(8) for _ in range(200 + 90 * i)))
    if name == "ui":
        def case(rml, rcss, first, second, tail=b""):
            out = b""
            for part in (rml, rcss, first, second):
                part = part[:20000]
                out += len(part).to_bytes(2, "little") + part
            return out + tail

        data = (b'{"text":"a","lines":[{"text":"b","color":"#fff"}],"items":[{"id":"1","name":"x","amount":2}],'
                b'"players":[{"id":1,"name":"n"}],"open":true,"money":5,"error":""}')
        i = 0
        for document in sorted((ROOT / "server" / "resources").glob("*/ui/*.rml")):
            rml = document.read_bytes()
            style = document.with_suffix(".rcss")
            rcss = style.read_bytes() if style.is_file() else b""
            rml = re.sub(rb'href="[^"]+\.rcss"', b'href="a.rcss"', rml)
            put(i, case(rml, rcss, data, data, bytes([0, 100, 0, 200, 0, 2, 0, 0, 3, 3, 0, 65, 66, 67, 2, 0, 0] * 3)))
            i += 1


def main():
    seconds = int(sys.argv[1])
    names = [n for n in sys.argv[2:] if n] or list(TARGETS)
    for name in names:
        if name not in TARGETS:
            print(f"no fuzz program '{name}'")
            return 2
    logs, findings = BUILD / "logs", BUILD / "findings"
    logs.mkdir(parents=True, exist_ok=True)
    findings.mkdir(parents=True, exist_ok=True)
    running = {}
    for name in names:
        corpus = BUILD / "corpus" / name
        seed_folder = BUILD / "seeds" / name
        corpus.mkdir(parents=True, exist_ok=True)
        seeds(name, seed_folder)
        longest, stuck = TARGETS[name]
        command = [str(BUILD / "tests" / "fuzz" / f"fuzz_{name}.exe"), str(corpus), str(seed_folder),
                   f"-max_total_time={seconds}", f"-max_len={longest}", f"-timeout={stuck}", "-rss_limit_mb=2048",
                   "-print_final_stats=1", "-reload=0", f"-artifact_prefix={findings / (name + '-')}"]
        if name == "server":
            command.append("-len_control=0")  # long rows of actions from the start, not only after short ones
        environment = dict(os.environ, MDMP_FUZZ_HISTORY=str(findings / "server-history.bin"))
        environment.pop("MDMP_TEST_DB", None)
        log = open(logs / f"{name}.log", "wb")
        running[name] = (subprocess.Popen(command, cwd=BUILD, stdout=log, stderr=subprocess.STDOUT, env=environment),
                         log, time.time())
    failed = 0
    for name, (process, log, started) in running.items():
        try:
            code = process.wait(timeout=max(60.0, seconds + 900 - (time.time() - started)))
        except subprocess.TimeoutExpired:
            process.kill()
            code = "did not end"
        log.close()
        text = (logs / f"{name}.log").read_text(encoding="utf-8", errors="replace")
        number = lambda pattern: (re.findall(pattern, text) or ["?"])[-1]
        print(f"fuzz_{name}: {'no findings' if code == 0 else f'FOUND SOMETHING (exit {code})'}, "
              f"{number(r'stat::number_of_executed_units:\s+(\d+)')} cases, "
              f"{number(r' ft: (\d+)')} features of the code reached, peak {number(r'stat::peak_rss_mb:\s+(\d+)')} MB")
        if code != 0:
            failed += 1
            print("\n".join(text.splitlines()[-40:]))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
