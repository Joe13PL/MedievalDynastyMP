"""Makes the packages to hand out from fresh installs in release/stage and release/stage-linux (tools/package.bat builds,
tests and installs them): release/MDMP-<version>-<commit>-{server,client,tools}-windows.zip and -server-linux.tar.gz,
and their SHA-256 in release/SHA256SUMS.txt.

With the game's tables in gamedata/ (tools/export_data.py and export_world.py) the server packages get the gamemode's
catalogs, made by tools/make_items.py, so a server unpacked has everything: items, recipes, buildings, gathering,
seasons. Those are the game's content, for the owner's own servers; their names end with "-z-danymi-gry".
"python tools/package.py public" (tools\\package.bat public) leaves them out.

It refuses a package that holds what must never go out (a server's key or database, local settings with passwords,
logs, a research client), that misses a file or a licence, or whose documents link to something that is not there.
"""
import hashlib
import io
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RELEASE = ROOT / "release"
STAGE = RELEASE / "stage"
STAGE_LINUX = RELEASE / "stage-linux"
GAMEDATA = ROOT / "gamedata"
RELEASE_CONFIG = ROOT / "tools" / "release.local.cfg"  # the owner's feed and servers, never committed
# what may be in a server package's data folder: the catalogs and nothing else (never a database or a key)
CATALOG = re.compile(r"data/(rp_inventory/items|rp_crafting/recipes|rp_skills/skills|rp_building/buildings|"
                     r"rp_furniture/furniture|rp_farming/crops|rp_world/seasons|rp_gathering/[a-z]+/(layers|cell_-?\d+_-?\d+))\.json|"
                     r"data/terrain/[a-z]+\.bin|data/DANE-Z-GRY\.txt")
# without one of these something of the gamemode would not work in a server unpacked
CATALOGS_NEEDED = ["data/rp_inventory/items.json", "data/rp_crafting/recipes.json", "data/rp_skills/skills.json",
                   "data/rp_building/buildings.json", "data/rp_furniture/furniture.json", "data/rp_world/seasons.json",
                   "data/rp_farming/crops.json",
                   "data/rp_gathering/valley/layers.json", "data/terrain/valley.bin"]
NOTE = """Dane z gry Medieval Dynasty (przedmioty, receptury, budynki, meble, rośliny na pola, świat do zbierania, teren map, pory roku), zrobione przez
tools/make_items.py z kopii gry właściciela tej paczki. Dzięki nim serwer działa od razu po rozpakowaniu.
To treść gry: jest dla Twoich serwerów. Nie udostępniaj jej publicznie.
"""
# in the Linux package: what is run, and the texts that get Linux's line ends
PROGRAMS = {"mdmp_server", "mdmp_list", "start.sh"}
TEXTS = (".lua", ".xml", ".rml", ".rcss", ".cfg", ".md", ".sh", ".py", ".txt", ".service", ".timer")

NEVER_NAMES = {"identity", "data", "known_servers.txt", "session.cfg", "hooks.cfg", "launcher.cfg", "launcher.ini",
               "database.cfg", "server.key", "server.crt", "cache"}
NEVER_ENDINGS = (".db", ".db-wal", ".db-shm", ".log", ".pem", ".key", ".crt", ".local.cfg", ".local.sql", ".sav")
SERVER_FILES = ["LICENSE", "NOTICE", "server.cfg", "resources/rp/meta.xml", "resources/rp_crafting/meta.xml", "resources/welcome/main.lua",
                "docs/creators.md", "docs/lua.md", "docs/capacity.md", "docs/linux.md", "sdk/library/mdmp.lua",
                "sdk/README.md", "argon2-LICENSE.txt", "enet-LICENSE.txt", "mbedtls-LICENSE.txt",
                "lua-LICENSE.txt", "resources/rp_theme/meta.xml", "resources/rp_theme/fonts/cinzel-OFL.txt",
                "resources/rp_theme/fonts/alegreya-OFL.txt"]
NEEDED = {
    "server": ["mdmp_server.exe", "mdmp_list.exe", "start_server.bat", *SERVER_FILES],
    "client": ["LICENSE", "NOTICE", "mdmp_launcher_gui.exe", "mdmp_launcher.exe", "mdmp_client.dll", "servers.txt", "CZYTAJ.md",
               "launcher_ui/launcher/ui/launcher.rml", "launcher_ui/launcher/ui/logo.png",
               "launcher_ui/rp_theme/theme.rcss", "launcher_ui/rp_theme/kit/rcss/kuznia-ui.rcss",
               "launcher_ui/rp_theme/kit/atlas/ui-atlas-2x.png", "launcher_ui/rp_theme/fonts/cinzel.ttf",
               "launcher_ui/rp_theme/fonts/cinzel-OFL.txt", "launcher_ui/rp_theme/fonts/alegreya.ttf",
               "launcher_ui/rp_theme/fonts/alegreya-OFL.txt", "enet-LICENSE.txt", "mbedtls-LICENSE.txt",
               "rmlui-LICENSE.txt", "rmlui-containers-LICENSE.txt", "rmlui-directx-LICENSE.txt", "freetype-LICENSE.txt",
               "freetype-FTL.txt", "freetype-NOTICE.txt"],
    "tools": ["LICENSE", "NOTICE", "mdmp_bot.exe", "mdmp_ui_preview.exe", "map_editor.py", "edytor_map.bat", "mapedit/gui.py", "mapedit/view3d.py", "docs/mapy.md",
              "docs/mapy-duze.md", "enet-LICENSE.txt", "mbedtls-LICENSE.txt", "rmlui-LICENSE.txt",
              "rmlui-containers-LICENSE.txt", "rmlui-directx-LICENSE.txt", "freetype-LICENSE.txt", "freetype-FTL.txt",
              "freetype-NOTICE.txt"],
}
NEEDED_LINUX = ["mdmp_server", "mdmp_list", "start.sh", "tools/make_items.py", "linux/mdmp-backup.py",
                "linux/mdmp-backup.service", "linux/mdmp-backup.timer", "linux/mdmp-list.service", *SERVER_FILES]
# the Connector/C of MariaDB is LGPL 2.1: it goes out only with the text of that licence beside it
MARIADB_LICENCE = "mariadb-connector-LGPL-2.1.txt"


def add_catalogs(server):
    """The gamemode's catalogs from gamedata/ into a staged server; nothing is left of an earlier run."""
    shutil.rmtree(server / "data", ignore_errors=True)
    subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "make_items.py"), str(GAMEDATA), str(server)], check=True)
    (server / "data" / "DANE-Z-GRY.txt").write_text(NOTE, encoding="utf-8")


def add_release_files(client):
    """The launcher's release number (its commit's time, which only grows) and, from the owner's settings, where it
    looks for updates and which servers it shows (docs/releasing.md)."""
    when = subprocess.run(["git", "log", "-1", "--format=%ct"], cwd=ROOT, capture_output=True, text=True,
                          check=True).stdout.strip()
    (client / "update_state.txt").write_text(f"build {when}\n", encoding="utf-8")
    (client / "aktualizacje.txt").unlink(missing_ok=True)
    values = {}
    if RELEASE_CONFIG.is_file():
        for line in RELEASE_CONFIG.read_text(encoding="utf-8").splitlines():
            if line.strip() and not line.startswith("#"):
                name, _, value = line.strip().partition(" ")
                values.setdefault(name, []).append(value.strip())
    if values.get("update_url"):
        (client / "aktualizacje.txt").write_text(
            "# Skąd launcher bierze aktualizacje (tylko podpisane przez wydawcę). Bez tego pliku się nie aktualizuje.\n"
            "# Kilka linii: launcher próbuje ich po kolei (najpierw HTTPS, potem zwykłe HTTP).\n" +
            "".join(f"{url}\n" for url in values["update_url"][:4]), encoding="utf-8")
    (client / "lista.txt").unlink(missing_ok=True)
    if values.get("list"):
        (client / "lista.txt").write_text(
            "# Publiczna lista serwerów (adres:port): launcher pokazuje z niej serwery w tej samej wersji.\n"
            f"{values['list'][0]}\n", encoding="utf-8")
    if values.get("server"):
        (client / "servers.txt").write_text(
            "# Serwery w zakładce „Serwery”: jeden w wierszu, adres:port i nazwa.\n" +
            "".join(f"{one}\n" for one in values["server"]), encoding="utf-8")
    print("the launcher updates from " + ", ".join(values["update_url"][:4]) if values.get("update_url") else
          "the launcher does not update itself: no update_url in tools/release.local.cfg")
    return values


def add_list(config, address):
    """The publisher's public list into a staged server.cfg (its "list" line); "public 1" is the default, the owner may turn it off."""
    if not address:
        return
    lines = config.read_text(encoding="utf-8").splitlines(keepends=True)
    lines = [f"list {address}\n" if re.fullmatch(r"#? ?list \S+:\d+\s*", line) else line for line in lines]
    config.write_text("".join(lines), encoding="utf-8")


def problems_of(name, folder, wanted, catalogs=False):
    found = []
    files = [p for p in sorted(folder.rglob("*")) if p.is_file()]
    for path in files:
        parts = path.relative_to(folder).parts
        if catalogs and CATALOG.fullmatch("/".join(parts)):
            continue
        if any(part.lower() in NEVER_NAMES for part in parts) or path.name.lower().endswith(NEVER_ENDINGS):
            found.append(f"{name}: must never be handed out: {'/'.join(parts)}")
    for needed in wanted:
        if not (folder / needed).is_file():
            found.append(f"{name}: missing {needed}")
    dll = folder / "mdmp_client.dll"
    if dll.is_file() and b"research build: hooks.cfg is read" in dll.read_bytes():
        found.append(f"{name}: the client is a research build (it reads hooks.cfg): build without 'research'")
    if (folder / "libmariadb.dll").is_file() and not (folder / "vcruntime140.dll").is_file():
        found.append(f"{name}: libmariadb.dll without vcruntime140.dll: the server would not start on a clean Windows")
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
            if path.suffix.lower() in TEXTS or path.name.endswith(("LICENSE", "NOTICE")):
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
    linux = STAGE_LINUX / "server"
    public = "public" in sys.argv[1:]
    catalogs = not public and (GAMEDATA / "DT_ListOfItems.json").is_file()
    if catalogs:
        for server in (STAGE / "server", linux):
            add_catalogs(server)
    else:
        for server in (STAGE / "server", linux):
            shutil.rmtree(server / "data", ignore_errors=True)
        print("without the game's catalogs" + ("" if public else ": gamedata/ is not there (docs/gamemode.md)"))
    extra = CATALOGS_NEEDED if catalogs else []
    values = add_release_files(STAGE / "client")
    for server in (STAGE / "server", linux):
        add_list(server / "server.cfg", (values.get("list") or [None])[0])
    found = []
    for name in NEEDED:
        server = name == "server"
        found += problems_of(name, STAGE / name, NEEDED[name] + (extra if server else []), catalogs and server)
    found += problems_of("server-linux", linux, NEEDED_LINUX + extra, catalogs)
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
    marked = "-z-danymi-gry" if catalogs else ""
    for name in NEEDED:
        archive = RELEASE / f"MDMP-{version}-{commit}-{name}-windows{marked if name == 'server' else ''}.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zipped:
            for path in sorted((STAGE / name).rglob("*")):
                if path.is_file():
                    zipped.write(path, f"MDMP-{name}/{path.relative_to(STAGE / name).as_posix()}")
        archives.append(archive)
    archives.append(RELEASE / f"MDMP-{version}-{commit}-server-linux{marked}.tar.gz")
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
