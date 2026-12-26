# MDMP: features and how to use them

**The project is no longer developed; the code is open** ([NOTICE](../NOTICE), [your own release](releasing.md)).

An overview of the whole: from installing to writing your own gamemodes. The details are in the linked documents.
The launcher, the Roleplay gamemode's windows and the map editor are in Polish.

## What to download

The packages are on the repository's **Releases** page. When downloading, compare the SHA-256 sum with
`SHA256SUMS.txt`.

| Package | For | What is inside |
|---|---|---|
| `…-client-windows.zip` | player | launcher with a window and in the console, client (`mdmp_client.dll`) |
| `…-server-windows.zip` | server owner | server, Roleplay gamemode, server list program, documentation |
| `…-server-linux.tar.gz` | server owner | the same for Linux x86-64 (glibc 2.29 or newer) |
| `…-tools-windows.zip` | creator | map editor, a bot without a game, window preview |

The server packages from GitHub **contain no game content** (catalogs of items, recipes, buildings, the world to gather
from). You make them from your own copy of the game: [gamemode.md](gamemode.md#all-the-items-from-the-game). Without
them the server works, but knows only the few items written into the gamemode (bread, apple, water, wood, torch, axe,
coins), with no recipes, buildings or world to gather from the game.

## Player

You need your own copy of **Medieval Dynasty on Steam** in a [tested version](game-versions.md), Windows 10/11.

1. Back up your saves (`%LOCALAPPDATA%\Medieval_Dynasty\Saved\SaveGames`).
2. Unpack `client-windows` into an ordinary folder (not `Program Files`).
3. Close the game and start `mdmp_launcher_gui.exe`.
4. Choose a server from the list or type an address in the **Po adresie** (By address) tab, enter a nick, press
   **Graj** (Play).
5. Create an account and a character in the server's windows. `/pomoc` in the chat shows the commands.

The launcher changes no game files. Windows may warn about an unsigned program, and an antivirus about a DLL being
loaded into the game. The full guide, keys and bug reports: [players.md](players.md).

### Keys in the Roleplay gamemode

| Key | What it does |
|---|---|
| **T** | chat |
| **E** | use: gathering, workshops, chests, beds, merchant, bank, well |
| **I** | inventory |
| **1–8** | quick slots |
| **C** | crafting by hand |
| **K** | skills and technologies |
| **B** | building, furniture, field |
| **Backspace** | stop working |
| **LMB / RMB** | strike / block (with a bow: LMB draws it) |
| **P** | first and third person on horseback |
| **F4** | administration panel (moderator and admin) |
| **F10** | emergency hiding of the server's windows |

### Chat commands

| Command | What it does |
|---|---|
| `/me`, `/do` | an action and a description of the surroundings |
| `/k`, `/sz` | shout and whisper |
| `/b`, `/o` | out of character: nearby and to everyone |
| `/gracze` | who is in the world, with numbers |
| `/wyglad` | change your appearance |
| `/siad`, `/gest name` | sitting and gestures |
| `/kon`, `/zsiadz` | call and mount a horse, dismount |
| `/pomoc` | all commands, also for factions, trade and jobs |

## What is in the Roleplay gamemode

| Area | Features | Description |
|---|---|---|
| Characters | accounts, up to 3 characters, appearance creator, clothes, saved position | [the player's path](gamemode.md#the-players-path) |
| Life | health, hunger, thirst, temperature, death and respawn | [needs](gamemode.md#needs-and-death) |
| Combat | melee in four directions, block, armour, bow, mounted combat | [combat](gamemode.md#combat) |
| Horses | calling, the game's riding, sword and bow from the saddle | [horse](gamemode.md#horse) |
| Items | inventory, carrying capacity, backpack, quick slots, trade with confirmation | [inventory](gamemode.md#inventory) |
| Economy | cash, bank, merchant, factions with a treasury, jobs | [money](gamemode.md#money) |
| Work | gathering, felling, crafting, skills, farming, hunting | [gathering](gamemode.md#gathering) |
| Building | the game's houses and workshops, furniture, household members | [building](gamemode.md#building) |
| World | shared time and seasons, zones, dimensions, server characters (NPCs) | [world](gamemode.md#world) |
| Maps | objects on the game's map, or your own terrain from the editor | [maps](mapy.md) |
| Administration | groups, permissions, bans, mutes, teleport, journal | [administration](gamemode.md#administration) |

## Server owner

### Windows

Unpack `server-windows` and start `mdmp_server.exe` (or `start_server.bat`). Neither the game nor a graphics card is
needed.

### Linux

```
tar xzf MDMP-*-server-linux.tar.gz
cd MDMP-server-linux
./start.sh
```

The systemd service and details: [linux.md](linux.md).

### First settings

- The first start creates `identity/` (the server's key) and `data/` (accounts and the world). Keep them across
  updates.
- The settings are in `server.cfg`: name, port (**UDP**, 7777 by default), map, gamemode, number of players.
- The original project runs no public server list; your own is set up as in [releasing.md](releasing.md). Players can
  always type the address into the launcher.
- The first administrator: after registering an account in the game, type `grant admin admin.*` in the server's console,
  then `group <account> add admin`.

### Server console

`help`, `status`, `players`, `resources`, `start` / `stop` / `restart <resource>`, `refresh`, `gamemode <name>`,
`set <resource.name> <value>`, `kick`, `ban`, `unban`, `bans`, `group`, `grant`, `revoke`, `quit`.

More: [server creator's guide](creators.md), [databases](database.md), [load](capacity.md), [security](security.md).

## Maps

The map editor is in the `tools-windows` package (`edytor_map.bat`, needs Python 3.9+ with `tkinter`).

- **The game's map:** objects, spawn, named places and building bans on Valley, Oxbow or Backwood.
- **Your own map:** a new terrain with brushes, painted ground and water; a 3D view under **F3**.
- **F5** exports to the server, and `/mapa wczytaj` in the game reads the export again (a new terrain is best switched
  on by restarting the server).
- **In the game:** an administrator shapes your own terrain with the command `/teren` (arrows: raise, lower, level,
  undo; PgUp/PgDn: radius; Home/End: strength). Painting with the game's ground textures (Insert, Delete) is new and
  **not tested in the game**.

Description: [mapy.md](mapy.md) and [mapy-duze.md](mapy-duze.md).

## Gamemode creator

- **Lua 5.5 scripts run only on the server.** The client runs no scripts.
- Windows are [RmlUi](ui.md) (`.rml`, `.rcss`); the player downloads them from the server.
- You start with four files in `resources/my_mode/`: [guide](creators.md#3-your-own-gamemode).
- All functions and events: [list of Lua functions](lua-reference.md), and how they work: [lua.md](lua.md).
- Editor completion: [LuaLS definitions](../sdk/README.md).
- A bot without a game (`mdmp_bot.exe`) and the window preview (`mdmp_ui_preview.exe`) let you test without starting
  the game.

## What is not there yet

- playing over the internet with real players has not been tested; neither have two real games at once;
- fist fighting, wolves, elk, wisent and bears, talking to NPCs, quests, orchards and wall-mounted furniture;
- swimming in the water of your own map;
- the full list of gaps: [todo.md](todo.md).
