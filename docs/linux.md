# The server on Linux

The `server-linux` package is the same server and the same scripts as on Windows, built on Windows with the Zig
compiler (`tools\build_linux.bat`) for **x86-64** and **glibc 2.29 or newer** (e.g. Ubuntu 20.04, Debian 11 and newer).
It needs nothing beyond the system's basic libraries.

> **Status:** run on Ubuntu 26.04 (a VPS, 2026-11-29): it started with the whole gamemode, a bot connected over the
> internet, downloaded the files and got the login window. The automated tests run on Windows (on Linux only
> `test_database`, [with MariaDB](database.md#tests-on-mariadb)), and gameplay of real players on a Linux server has
> not been tested yet.

**Databases:** SQLite by default, as on Windows. [MariaDB](database.md) works here too: the server then uses the
system's `libmariadb.so.3` library (Debian, Ubuntu: `sudo apt install libmariadb3`; it comes with the `mariadb-server`
package). The package does not include it, and without it the server starts normally with SQLite; only
`database_server` requires it, and without it the server does not start and says what to install.

## Running

```
tar xzf MDMP-*-server-linux.tar.gz
cd MDMP-server-linux
./start.sh
```

The first start creates `identity/` (the server's key) and `data/` (accounts and game data): keep them across updates,
and keep `identity/server.key` to yourself only. The settings are in `server.cfg` ([guide](creators.md)). Players
connect over **UDP** to the port in `server.cfg` (7777 by default), so open it in the firewall, e.g.
`sudo ufw allow 7777/udp`.

## As a service (systemd)

Without a console the server is started with `--no-console`. An example `/etc/systemd/system/mdmp.service` (user
`mdmp`, folder `/opt/mdmp`):

```
[Unit]
Description=Medieval Dynasty Multiplayer
After=network-online.target

[Service]
User=mdmp
WorkingDirectory=/opt/mdmp
ExecStart=/opt/mdmp/mdmp_server --config server.cfg --no-console
Restart=on-failure

[Install]
WantedBy=multi-user.target
```

Then `sudo systemctl enable --now mdmp`, and the log: `journalctl -u mdmp -f`.

## Items and recipes from the game

**A `-z-danymi-gry` ("with game data") package already has them in `data/`**: nothing to do. Without them (the public
package): the catalogs (items, recipes, world, skills, buildings and seasons) are made from data read from a **running
game**, so the first step is on Windows ([how](gamemode.md#all-the-items-from-the-game)). Then either copy the folders
`data/rp_inventory/`, `data/rp_crafting/`, `data/rp_gathering/`, `data/rp_skills/`, `data/rp_building/` and the file
`data/rp_world/seasons.json` to the server, or copy `gamedata/` and run on Linux:

```
python3 -I tools/make_items.py gamedata .
```
