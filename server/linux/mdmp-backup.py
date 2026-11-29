#!/usr/bin/env python3
"""Backups of an MDMP server's state: its SQLite databases, copied with SQLite's own online backup (the server keeps
running), and its key (identity/: without it players see a different server). Each backup is checked before it is
kept; the newest --keep of them stay.

    mdmp-backup.py --state /var/lib/mdmp --to /var/backups/mdmp --keep 14    makes one
    mdmp-backup.py --to /var/backups/mdmp --check                            opens the newest and checks it
    mdmp-backup.py --to /var/backups/mdmp --restore FILE --state FOLDER      into an empty folder (stop the server and
                                                                             move its data aside first)

With MariaDB (docs/database.md) use its own dumps instead: this copies SQLite files only.
"""
import argparse
import os
import shutil
import sqlite3
import sys
import tarfile
import tempfile
import time
from pathlib import Path

PREFIX = "mdmp-"


def check_database(path):
    connection = sqlite3.connect(path)
    try:
        answer = connection.execute("PRAGMA integrity_check").fetchone()[0]
        tables = connection.execute("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table'").fetchone()[0]
    finally:
        connection.close()
    if answer != "ok":
        raise RuntimeError(f"{path.name}: {answer}")
    return tables


def unpack(archive, folder):
    with tarfile.open(archive, "r:gz") as packed:
        for member in packed.getmembers():
            name = member.name
            if not member.isfile() or name.startswith("/") or ".." in Path(name).parts:
                raise RuntimeError(f"unexpected entry in the backup: {name}")
            target = folder / name
            target.parent.mkdir(parents=True, exist_ok=True)
            with packed.extractfile(member) as source, open(target, "wb") as made:
                shutil.copyfileobj(source, made)


def verified(archive):
    """the databases in a backup, each opened and checked: [(name, tables)]"""
    with tempfile.TemporaryDirectory() as temporary:
        unpack(archive, Path(temporary))
        found = [(p.name, check_database(p)) for p in sorted((Path(temporary) / "data").glob("*.db"))]
        key = (Path(temporary) / "identity" / "server.key").is_file()
    if not found:
        raise RuntimeError("no database in it")
    return found, key


def backups(to):
    return sorted(to.glob(f"{PREFIX}*.tar.gz"))


def make(state, to, keep):
    databases = sorted((state / "data").glob("*.db"))
    if not databases:
        raise RuntimeError(f"no database under {state / 'data'}")
    to.mkdir(parents=True, exist_ok=True)
    os.chmod(to, 0o700)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    with tempfile.TemporaryDirectory() as temporary:
        work = Path(temporary)
        (work / "data").mkdir()
        for database in databases:
            source = sqlite3.connect(f"file:{database.as_posix()}?mode=ro", uri=True, timeout=30)
            copy = sqlite3.connect(work / "data" / database.name)
            try:
                source.backup(copy)
            finally:
                copy.close()
                source.close()
            check_database(work / "data" / database.name)
        if (state / "identity").is_dir():
            shutil.copytree(state / "identity", work / "identity")
        partial = to / f".{PREFIX}{stamp}.partial"
        try:
            with open(os.open(partial, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "wb") as raw:  # the key is in it
                with tarfile.open(fileobj=raw, mode="w:gz") as packed:
                    for path in sorted(work.rglob("*")):
                        if path.is_file():
                            packed.add(path, arcname=path.relative_to(work).as_posix(), recursive=False)
            found, key = verified(partial)
        except BaseException:
            partial.unlink(missing_ok=True)
            raise
    final = to / f"{PREFIX}{stamp}.tar.gz"
    os.replace(partial, final)
    for old in backups(to)[:-keep]:
        old.unlink()
    print(f"{final}: {', '.join(f'{n} ({t} tables)' for n, t in found)}{', the server key' if key else ''}; "
          f"{len(backups(to))} kept")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--state", type=Path)
    parser.add_argument("--to", type=Path, required=True)
    parser.add_argument("--keep", type=int, default=14)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--restore", type=Path)
    given = parser.parse_args()
    if given.check:
        found = backups(given.to)
        if not found:
            sys.exit(f"no backup in {given.to}")
        databases, key = verified(found[-1])
        print(f"{found[-1]}: sound: {', '.join(f'{n} ({t} tables)' for n, t in databases)}"
              f"{', the server key' if key else ''}")
    elif given.restore:
        if not given.state or (given.state.exists() and any(given.state.iterdir())):
            sys.exit("--restore needs --state: an empty folder, or one not there yet")
        verified(given.restore)
        unpack(given.restore, given.state)
        print(f"restored into {given.state}")
    else:
        if not given.state or given.keep < 1:
            sys.exit("--state and --keep of 1 or more")
        make(given.state, given.to, given.keep)


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError, EOFError, tarfile.TarError, sqlite3.Error) as problem:
        sys.exit(f"failed: {problem}")
