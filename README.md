# MDMP: a multiplayer platform for Medieval Dynasty

An unofficial project: its own dedicated server (no game and no graphics), a launcher and a client DLL.
The game's built-in co-op is **not used**.

## Principles

- Lua (5.5) scripts run **only on the server**. The client runs no scripts at all.
- The interface is RmlUi: the player **downloads its files from the server** (`.rml`, `.rcss`, images, fonts), and the
  server decides what to show and when, and what data a document gets.
- Transport: ENet, always encrypted (DTLS 1.2, [description](docs/security.md)).

> **The project is no longer developed and is open source.** Anyone may use it, change it and release their own
> versions under [AGPL-3.0](LICENSE) with the additions in [NOTICE](NOTICE): changes to the multiplayer's code must be
> shared, gamemodes need not be, and every version must keep a link to this repository:
> https://github.com/Joe13PL/MedievalDynastyMP. Nobody here runs an update feed or a server list: whoever wants them
> sets up their own and adapts the launcher ([how](docs/releasing.md)).

**Version 0.21.1-alpha** (protocol 24). The project is in alpha and is not affiliated with the game's developer or
publisher. To play you need your own copy of Medieval Dynasty on Steam in a [tested version](docs/game-versions.md);
the repository and the packages contain no game files.

**Language:** the documentation is in English, but the launcher, the Roleplay gamemode's windows and messages, and the
map editor are in Polish (as are many code comments and the planning documents).

**Start here: [features and how to use them](docs/funkcje.md).**

## Download

Built packages (client and server for Windows, server for Linux, tools) are on the **Releases** page.
Installation: [player](docs/players.md), [server](docs/creators.md), [Linux](docs/linux.md).

## What there is

- an own dedicated server without the game or graphics, encrypted connections (DTLS 1.2), accounts, bans, permissions;
- SQLite or MariaDB; Lua 5.5 scripts on the server side only, RmlUi windows downloaded from the server;
- a Roleplay gamemode: characters, needs, combat (also on horseback), inventory, economy, factions, jobs,
  gathering, crafting, building, farming, hunting, administration;
- a map editor (objects on the game's map, or your own terrain) and in-game shaping of your own terrain;
- a launcher with a server list; it handles signed updates and a public list when a publisher sets them up.

## Status (2026-12-26)

- The automated tests (23 suites, server and client without the game) pass on Windows.
- Checked in the game on one computer, with a bot as the second player.
- **Not tested:** real players over the internet, two real games at once, gameplay on a Linux server, painting the
  terrain with the game's ground textures.
- Gaps and plans: [todo.md](docs/todo.md), [roadmap](docs/roadmap-alpha.md) (in Polish).

## Building

Needed: Visual Studio 2022 Build Tools (C++ x64) with CMake and Ninja.

```
tools\build.bat
```

The script compiles, runs the tests (on SQLite) and assembles the packages. When it finds MariaDB Connector/C (for
example in a MariaDB installation), the server can also use [MariaDB](docs/database.md):

- `dist\server\`: `mdmp_server.exe`, `server.cfg`, `resources\`; the first start creates `identity\` (the server's key:
  keep it across updates and never give `server.key` to anyone)
- `dist\client\`: `mdmp_launcher_gui.exe` (a window with the server list, in the `kit` style), `mdmp_launcher.exe` (in
  the console; the window starts it too), `mdmp_client.dll`, `launcher_ui\`, `servers.txt`
- `dist\tools\`: `mdmp_ui_preview.exe`, a preview of a server's windows without the game
  ([how](docs/ui.md#preview-without-the-game)), and `mdmp_bot.exe`, a player without a game

**Packages to hand out** are made by [`tools\package.bat`](tools/package.bat): it builds, tests, installs into an empty
folder, also builds the [Linux server](docs/linux.md) (Zig, [`tools\build_linux.bat`](tools/build_linux.bat)) and packs
into `release\` (`.zip` for Windows, `.tar.gz` for Linux) with SHA-256 sums. It takes nothing from `dist\`, because
servers and clients run there leave keys, data and settings behind.

**Fuzzing and load** (separate from the tests): `tools\fuzz.bat 3600` runs all the programs in
[`tests\fuzz`](tests/fuzz) at once for an hour (results in `build-fuzz\`), and `python tools\load_run.py` measures the
server with many bots.

## Running

The server (in `dist\server`):

```
mdmp_server.exe
```

Console: `help`, `status`, `players`, `resources`, `start`, `stop`, `restart <resource>`, `refresh`, `gamemode <name>`,
`set <resource.name> <value>`, `kick`, `bans`, `ban`, `unban`, `group`, `grant`, `revoke`, `quit`.

The default gamemode is [`rp` (Roleplay)](docs/gamemode.md): login, characters, HUD and chat. For the small `welcome`
example, set `gamemode welcome` in `server.cfg` or in the console. The first administrator (after registering an
account): `grant admin admin.*`, then `group <account> add admin`. The server's data is in `data\` (copy it before an
update).

The client (in `dist\client`):

```
mdmp_launcher.exe --server 127.0.0.1:7777 --name Player
```

The launcher asks the server for its status, writes `session.cfg` beside the DLL, starts the game through Steam (or
uses the one already running) and loads the DLL. It changes no files in the game's folder. To skip the company logos it
adds one setting to `%LOCALAPPDATA%\Medieval_Dynasty\Saved\Config\WindowsNoEditor\Game.ini` for the start-up and then
removes it. The client's log: `%LOCALAPPDATA%\MDMP\client.log`.

A bot without a game, for testing:

```
build\mdmp_bot.exe --server 127.0.0.1:7777 --name Bot --press hello
```

## Reading the game

[`client/game/unreal.cpp`](client/game/unreal.cpp) uses no fixed addresses: it recognises the name and object tables by
their contents and takes field offsets from the engine's reflection. The path to the position:
`GameEngine → GameViewport → World → OwningGameInstance → LocalPlayers[0] → PlayerController → Pawn → RootComponent`.

## Showing other players

Everything that touches the game runs on its thread: [`game_thread.cpp`](client/game/game_thread.cpp) replaces the
window procedure of `UnrealWindow` and sends it a message of its own (the game's code is not modified).
[`avatars.cpp`](client/game/avatars.cpp) calls the game's functions through `UObject::ProcessEvent` (position 68 in the
virtual table, checked before the first call). Parameter sizes are compared with the game's reflection; after an
exception in a call, further calls are switched off.

A player is a plain `SkeletalMeshActor` (one per body part), without logic, AI or collision, and the thing in the hand
is a `StaticMeshActor` attached to the hand. The client takes clothing parts and item models from the game's own tables
([`game_data.cpp`](client/game/game_data.cpp)). The animations are the game's `ALS_N_*` files, separate for men and
women ([`gait.h`](client/core/gait.h) picks them by speed and direction).

A bot to look at in the game (the test server must have a large `view_distance`, because the bot starts at 0,0,0):

```
build\mdmp_bot.exe --server 127.0.0.1:7777 --name Bot --follow 1 --gaits 1 --radius 300 --seconds 600
```

## Tools

A developer tool that does the same reading as the DLL, but from outside (without loading the DLL, read only):

```
python -I tools\ue_probe.py --watch 20
```

The character's needs and the switches around them, read from the running game (read only):

```
python -I tools\read_stats.py --watch 60 5
```

Item and recipe data from your own copy of the game (into `gamedata/`, outside git):

```
python -I tools\export_data.py gamedata
```

The multiplayer rules (blocks and hidden buttons) are built into the DLL. As long as the game has not entered a
multiplayer world, unloading the DLL (also after losing the server) gives the game its functions back. After entering
the world the DLL **stays and enforces the blocks until the game is closed**, so that nothing from that world gets into
your saves; to connect again you have to start the game anew. After losing the server the game returns to the main menu
by itself, and the client shows a window with a button to close the game. If the save block cannot be kept, the client
disconnects, and in a multiplayer world shows a warning window.

A separate build, `tools\build.bat research`, is for research: it reads a `hooks.cfg` file beside the DLL (`watch`,
`block`, `hide`, `invoke`, `call`, `set`, `do` (orders for the character, a marker on the screen); described in
[`game_rules.h`](client/game/game_rules.h)). **Do not give it to players.**

The DLL can be unloaded without closing the game with the event `Local\MDMP_Unload_<pid>`, only before the game enters
a world.

## Documentation

- [Server creator's guide](docs/creators.md) and [LuaLS definitions](sdk/README.md)
- [Player's guide](docs/players.md)
- [How much the server can take](docs/capacity.md)
- [Game versions](docs/game-versions.md)
- [Lua and the interface](docs/lua.md), [list of Lua functions](docs/lua-reference.md)
- [Roleplay gamemode](docs/gamemode.md)
- [Server windows (RmlUi) and preview](docs/ui.md)
- [Protocol](docs/protocol.md)
- [Security](docs/security.md)
- [Databases: SQLite and MariaDB](docs/database.md)
- [Work plan](docs/roadmap.md) (in Polish)

## Libraries

In `third_party/`: ENet (zpl-c/enet 2.7.0, MIT, with one change for encryption), Lua 5.5.1 (MIT), Mbed TLS 4.1.2 LTS
(Apache-2.0), SQLite 3.54.1 (public domain), Argon2 20190702 (CC0 / Apache-2.0), RmlUi 6.3 (MIT) and FreeType 2.14.3
([FreeType licence, FTL](third_party/freetype/docs/FTL.TXT)).

The look of the `rp` windows is the [`rp_theme`](server/resources/rp_theme/meta.xml) resource: the "Kuźnia UI" kit and
the fonts [Cinzel](server/resources/rp_theme/fonts/cinzel-OFL.txt) and
[Alegreya](server/resources/rp_theme/fonts/alegreya-OFL.txt) (SIL OFL 1.1, from github.com/google/fonts).

This software is based in part on the work of the FreeType Team (https://freetype.org).
Portions of this software are copyright © 2026 The FreeType Project (https://freetype.org). All rights reserved.
