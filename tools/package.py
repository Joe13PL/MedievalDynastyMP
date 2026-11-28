"""Makes the packages to hand out from a fresh install in release/stage (tools/package.bat builds, tests and installs it):
release/MDMP-<version>-<commit>-{server,client,tools}.zip and their SHA-256 in release/SHA256SUMS.txt.

It refuses a package that holds what must never go out (a server's key or data, local settings with passwords, logs,
a research client), that misses a file or a licence, or whose documents link to something that is not there.
"""
import hashlib
import re
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RELEASE = ROOT / "release"
STAGE = RELEASE / "stage"

NEVER_NAMES = {"identity", "data", "known_servers.txt", "session.cfg", "hooks.cfg", "launcher.cfg", "database.cfg",
               "server.key", "server.crt", "cache"}
NEVER_ENDINGS = (".db", ".db-wal", ".db-shm", ".log", ".pem", ".key", ".crt", ".local.cfg", ".local.sql", ".sav")
NEEDED = {
    "server": ["mdmp_server.exe", "server.cfg", "resources/rp/meta.xml", "resources/welcome/main.lua",
               "docs/creators.md", "docs/lua.md", "docs/capacity.md", "sdk/library/mdmp.lua", "sdk/README.md",
               "argon2-LICENSE.txt", "enet-LICENSE.txt", "mbedtls-LICENSE.txt", "lua-LICENSE.txt",
               "resources/rp_theme/meta.xml", "resources/rp_theme/fonts/cinzel-OFL.txt",
               "resources/rp_theme/fonts/alegreya-OFL.txt"],
    "client": ["mdmp_launcher.exe", "mdmp_client.dll", "CZYTAJ.md", "enet-LICENSE.txt", "mbedtls-LICENSE.txt",
               "rmlui-LICENSE.txt", "rmlui-containers-LICENSE.txt", "rmlui-directx-LICENSE.txt", "freetype-LICENSE.txt",
               "freetype-FTL.txt", "freetype-NOTICE.txt"],
    "tools": ["mdmp_bot.exe", "mdmp_ui_preview.exe", "enet-LICENSE.txt", "mbedtls-LICENSE.txt", "rmlui-LICENSE.txt",
              "rmlui-containers-LICENSE.txt", "rmlui-directx-LICENSE.txt", "freetype-LICENSE.txt", "freetype-FTL.txt",
              "freetype-NOTICE.txt"],
}
# the Connector/C of MariaDB is LGPL 2.1: it goes out only with the text of that licence beside it
MARIADB_LICENCE = "mariadb-connector-LGPL-2.1.txt"


def problems_of(name, folder):
    found = []
    files = [p for p in sorted(folder.rglob("*")) if p.is_file()]
    for path in files:
        parts = path.relative_to(folder).parts
        if any(part.lower() in NEVER_NAMES for part in parts) or path.name.lower().endswith(NEVER_ENDINGS):
            found.append(f"{name}: must never be handed out: {'/'.join(parts)}")
    for needed in NEEDED[name]:
        if not (folder / needed).is_file():
            found.append(f"{name}: missing {needed}")
    dll = folder / "mdmp_client.dll"
    if dll.is_file() and b"research build: hooks.cfg is read" in dll.read_bytes():
        found.append(f"{name}: the client is a research build (it reads hooks.cfg): build without 'research'")
    if (folder / "libmariadb.dll").is_file() and not (folder / MARIADB_LICENCE).is_file():
        found.append(f"{name}: libmariadb.dll without the LGPL 2.1 text. Put it into third_party/{MARIADB_LICENCE}, or "
                     "build without MariaDB (cmake -DMDMP_MARIADB_DIR=none).")
    for path in files:
        if path.suffix.lower() != ".md":
            continue
        text = path.read_text(encoding="utf-8")
        text = re.sub(r"^```.*?^```", "", text, flags=re.M | re.S)  # what stands in code is not a link
        for target in re.findall(r"\]\(([^()\s]+)\)", text):
            if re.match(r"[a-z]+:", target) or target.startswith("#"):
                continue
            there = (path.parent / target.split("#")[0]).resolve()
            if not there.exists() or folder.resolve() not in there.parents:
                found.append(f"{name}: {path.relative_to(folder).as_posix()} links to {target}, which the package does not have")
    return found


def main():
    if not STAGE.is_dir():
        print("release/stage is not there: run tools\\package.bat")
        return 2
    found = []
    for name in NEEDED:
        found += problems_of(name, STAGE / name)
    if found:
        print("\n".join(found))
        print(f"no packages made: {len(found)} problem(s)")
        return 1
    protocol = (ROOT / "shared" / "protocol.h").read_text(encoding="utf-8")
    version = re.search(r'kClientVersion = "([^"]+)"', protocol).group(1)

    def git(*arguments):
        return subprocess.run(["git", *arguments], cwd=ROOT, capture_output=True, text=True, check=True).stdout.strip()

    commit = git("rev-parse", "--short", "HEAD") + ("-dirty" if git("status", "--porcelain") else "")
    sums = []
    for old in RELEASE.glob("MDMP-*.zip"):
        old.unlink()
    for name in NEEDED:
        archive = RELEASE / f"MDMP-{version}-{commit}-{name}.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zipped:
            for path in sorted((STAGE / name).rglob("*")):
                if path.is_file():
                    zipped.write(path, f"MDMP-{name}/{path.relative_to(STAGE / name).as_posix()}")
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        sums.append(f"{digest}  {archive.name}")
        print(f"{archive.name}: {archive.stat().st_size / 1024 / 1024:.1f} MB")
    (RELEASE / "SHA256SUMS.txt").write_text("\n".join(sums) + "\n", encoding="utf-8")
    print("\n".join(sums))
    return 0


if __name__ == "__main__":
    sys.exit(main())
