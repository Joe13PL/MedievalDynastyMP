"""Publishes the launcher's update: the client package tools\\package.bat staged (release/stage/client) as a signed
release (tools/update_tool.cpp, launcher/update.h), on the feed's server over SSH.

    python tools/publish_update.py             makes release/feed, checks it and uploads it
    python tools/publish_update.py --no-upload only makes and checks release/feed

The settings are in tools/release.local.cfg (docs/releasing.md), which is never committed:
    key     the private signing key's file
    ssh     where to upload (a name of ~/.ssh/config, or user@host; a key must be set up: no password is asked for)
    remote  the feed's folder there, which its web server serves
The new files go first; latest.txt, which names them, is replaced last, in one step.
"""
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CONFIG = ROOT / "tools" / "release.local.cfg"
STAGE = ROOT / "release" / "stage" / "client"
FEED = ROOT / "release" / "feed"
TOOL = ROOT / "build" / "mdmp_update_tool.exe"
SSH = ["-o", "BatchMode=yes", "-o", "ConnectTimeout=15"]


def settings():
    values = {}
    if not CONFIG.is_file():
        sys.exit(f"{CONFIG} is not there (docs/releasing.md)")
    for line in CONFIG.read_text(encoding="utf-8").splitlines():
        if line.strip() and not line.startswith("#"):
            name, _, value = line.strip().partition(" ")
            values.setdefault(name, []).append(value.strip())
    return values


def run(*command, **extra):
    return subprocess.run([str(c) for c in command], check=True, **extra)


def main():
    values = settings()
    key = Path(values.get("key", [""])[0])
    if not key.is_file():
        sys.exit("the signing key (setting 'key') is not there")
    state = STAGE / "update_state.txt"
    if not state.is_file() or not TOOL.is_file():
        sys.exit("run tools\\package.bat first")
    build = re.search(r"build (\d+)", state.read_text(encoding="utf-8")).group(1)
    version = re.search(r'kClientVersion = "([^"]+)"',
                        (ROOT / "shared" / "protocol.h").read_text(encoding="utf-8")).group(1)
    shutil.rmtree(FEED, ignore_errors=True)
    run(TOOL, "release", STAGE, version, build, key, FEED)
    run(TOOL, "verify", FEED / "latest.txt")
    if "--no-upload" in sys.argv:
        return 0
    host, remote = values.get("ssh", [""])[0], values.get("remote", [""])[0].rstrip("/")
    if not host or not re.fullmatch(r"/[A-Za-z0-9_./-]+", remote):
        sys.exit("the settings 'ssh' and 'remote' (a folder from /) are needed to upload")
    run("ssh", *SSH, host, f"mkdir -p {remote}/files")
    there = set(run("ssh", *SSH, host, f"ls {remote}/files", capture_output=True, text=True).stdout.split())
    new = sorted(p for p in (FEED / "files").iterdir() if p.name not in there)
    if new:
        run("scp", *SSH, "-q", *new, f"{host}:{remote}/files/")
    run("scp", *SSH, "-q", FEED / "latest.txt", f"{host}:{remote}/latest.txt.new")
    run("ssh", *SSH, host, f"chmod -R a+rX {remote} && mv -f {remote}/latest.txt.new {remote}/latest.txt")
    print(f"published {version} (build {build}): {len(new)} new files uploaded")
    return 0


if __name__ == "__main__":
    sys.exit(main())
