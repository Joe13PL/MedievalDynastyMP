"""Makes the packages to hand out from fresh installs in release/stage and release/stage-linux (tools/package.bat builds,
tests and installs them): release/MDMP-<version>-<commit>-{server,client,tools}-windows.zip and -server-linux.tar.gz,
and their SHA-256 in release/SHA256SUMS.txt.

It refuses a package that holds what must never go out (a server's key or data, local settings with passwords, logs,
a research client), that misses a file or a licence, or whose documents link to something that is not there.
"""
import hashlib
import io
import re
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RELEASE = ROOT / "release"
STAGE = RELEASE / "stage"
STAGE_LINUX = RELEASE / "stage-linux"
# in the Linux package: what is run, and the texts that get Linux's line ends
PROGRAMS = {"mdmp_server", "start.sh"}
TEXTS = (".lua", ".xml", ".rml", ".rcss", ".cfg", ".md", ".sh", ".py", ".txt")

NEVER_NAMES = {"identity", "data", "known_servers.txt", "session.cfg", "hooks.cfg", "launcher.cfg", "launcher.ini",
               "database.cfg", "server.key", "server.crt", "cache"}
NEVER_ENDINGS = (".db", ".db-wal", ".db-shm", ".log", ".pem", ".key", ".crt", ".local.cfg", ".local.sql", ".sav")
SERVER_FILES = ["server.cfg", "resources/rp/meta.xml", "resources/rp_crafting/meta.xml", "resources/welcome/main.lua",
                "docs/creators.md", "docs/lua.md", "docs/capacity.md", "docs/linux.md", "sdk/library/mdmp.lua",
                "sdk/README.md", "argon2-LICENSE.txt", "enet-LICENSE.txt", "mbedtls-LICENSE.txt",
                "lua-LICENSE.txt", "resources/rp_theme/meta.xml", "resources/rp_theme/fonts/cinzel-OFL.txt",
                "resources/rp_theme/fonts/alegreya-OFL.txt"]
NEEDED = {
    "server": ["mdmp_server.exe", "start_server.bat", *SERVER_FILES],
    "client": ["mdmp_launcher_gui.exe", "mdmp_launcher.exe", "mdmp_client.dll", "servers.txt", "CZYTAJ.md",
               "launcher_ui/launcher/ui/launcher.rml", "launcher_ui/launcher/ui/logo.png",
               "launcher_ui/rp_theme/theme.rcss", "launcher_ui/rp_theme/kit/rcss/kuznia-ui.rcss",
               "launcher_ui/rp_theme/kit/atlas/ui-atlas-2x.png", "launcher_ui/rp_theme/fonts/cinzel.ttf",
               "launcher_ui/rp_theme/fonts/cinzel-OFL.txt", "launcher_ui/rp_theme/fonts/alegreya.ttf",
               "launcher_ui/rp_theme/fonts/alegreya-OFL.txt", "enet-LICENSE.txt", "mbedtls-LICENSE.txt",
               "rmlui-LICENSE.txt", "rmlui-containers-LICENSE.txt", "rmlui-directx-LICENSE.txt", "freetype-LICENSE.txt",
               "freetype-FTL.txt", "freetype-NOTICE.txt"],
    "tools": ["mdmp_bot.exe", "mdmp_ui_preview.exe", "enet-LICENSE.txt", "mbedtls-LICENSE.txt", "rmlui-LICENSE.txt",
              "rmlui-containers-LICENSE.txt", "rmlui-directx-LICENSE.txt", "freetype-LICENSE.txt", "freetype-FTL.txt",
              "freetype-NOTICE.txt"],
}
NEEDED_LINUX = ["mdmp_server", "start.sh", "tools/make_items.py", *SERVER_FILES]
# the Connector/C of MariaDB is LGPL 2.1: it goes out only with the text of that licence beside it
MARIADB_LICENCE = "mariadb-connector-LGPL-2.1.txt"


def problems_of(name, folder, wanted):
    found = []
    files = [p for p in sorted(folder.rglob("*")) if p.is_file()]
    for path in files:
        parts = path.relative_to(folder).parts
        if any(part.lower() in NEVER_NAMES for part in parts) or path.name.lower().endswith(NEVER_ENDINGS):
            found.append(f"{name}: must never be handed out: {'/'.join(parts)}")
    for needed in wanted:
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


def linux_archive(archive, folder):
    """A tar.gz with the programs executable and the texts with Linux's line ends."""
    with tarfile.open(archive, "w:gz", compresslevel=9) as packed:
        for path in sorted(folder.rglob("*")):
            if not path.is_file():
                continue
            relative = path.relative_to(folder).as_posix()
            data = path.read_bytes()
            if path.suffix.lower() in TEXTS or path.name.endswith("LICENSE"):
                data = data.replace(b"\r\n", b"\n")
            entry = tarfile.TarInfo(f"MDMP-server-linux/{relative}")
            entry.size = len(data)
            entry.mode = 0o755 if relative in PROGRAMS else 0o644
            entry.mtime = int(path.stat().st_mtime)
            entry.uname = entry.gname = "root"
            packed.addfile(entry, io.BytesIO(data))


def main():
    if not STAGE.is_dir() or not (STAGE_LINUX / "server").is_dir():
        print("release/stage or release/stage-linux is not there: run tools\\package.bat")
        return 2
    found = []
    for name in NEEDED:
        found += problems_of(name, STAGE / name, NEEDED[name])
    linux = STAGE_LINUX / "server"
    found += problems_of("server-linux", linux, NEEDED_LINUX)
    program = linux / "mdmp_server"
    if program.is_file() and program.read_bytes()[:6] != b"\x7fELF\x02\x01":
        found.append("server-linux: mdmp_server is not a 64-bit Linux program")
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
    for old in [*RELEASE.glob("MDMP-*.zip"), *RELEASE.glob("MDMP-*.tar.gz")]:
        old.unlink()
    archives = []
    for name in NEEDED:
        archive = RELEASE / f"MDMP-{version}-{commit}-{name}-windows.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zipped:
            for path in sorted((STAGE / name).rglob("*")):
                if path.is_file():
                    zipped.write(path, f"MDMP-{name}/{path.relative_to(STAGE / name).as_posix()}")
        archives.append(archive)
    archives.append(RELEASE / f"MDMP-{version}-{commit}-server-linux.tar.gz")
    linux_archive(archives[-1], linux)
    for archive in archives:
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        sums.append(f"{digest}  {archive.name}")
        print(f"{archive.name}: {archive.stat().st_size / 1024 / 1024:.1f} MB")
    # Linux's line ends, so that "sha256sum -c" reads it there too
    (RELEASE / "SHA256SUMS.txt").write_bytes(("\n".join(sums) + "\n").encode("utf-8"))
    print("\n".join(sums))
    return 0


if __name__ == "__main__":
    sys.exit(main())
