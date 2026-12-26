# Server creator's guide

From an unpacked package to your own gamemode. **All functions and events:** [list of functions](lua-reference.md)
(with what the `rp` gamemode's resources provide). How it works: [Lua documentation](lua.md), about windows:
[RmlUi](ui.md).

## What you need

- Windows 10 or 11, 64-bit, or Linux x86-64 ([the `server-linux` package](linux.md), run on Ubuntu 26.04).
  The server needs neither the game nor a graphics card.
- To play and watch in the game: Medieval Dynasty from Steam in a [tested version](game-versions.md).
- To write scripts: any editor. With the [LuaLS definitions](../sdk/README.md) it completes the server's functions.

Packages: `server-windows` and `server-linux` (this guide), `client-windows` (for players, with the launcher) and
`tools-windows` (the bot and the window preview). Before handing out the client package you can write your server into
its `servers.txt`.

## 1. Start the server

In the server package's folder:

```
mdmp_server.exe
```

(or `start_server.bat`; on Linux `./start.sh`, [details](linux.md))

The first start creates `identity\` (the server's key) and `data\` (accounts and game data). **Keep both folders across
updates, and keep `server.key` to yourself only:** players recognise your server by it. The console accepts `help`,
and `status` shows whether the server keeps up.

By default the [`rp`](gamemode.md) (Roleplay) gamemode runs. The settings are in `server.cfg`, the most important:

| Line | Meaning |
|---|---|
| `name My server` | the name players see |
| `port 7777` | **UDP** port; to play over the internet, open it in the firewall and on the router (**not tested over the internet**) |
| `map valley` | `valley`, `oxbow` or `backwood` |
| `max_players 100` | before raising it, see [how much the server can take](capacity.md) |
| `gamemode rp` | which gamemode runs; **without a gamemode nobody gets in** |
| `accounts data/core.db` | accounts, passwords (only hashes), bans; `off` disables them |
| `setting resource.name value` | a resource's setting instead of the one from its `meta.xml` |
| `public 1` | the server is shown on the public list in launchers (below); this is the default, `public 0` hides it |

**Public server list.** The original project is no longer developed and runs no list. A list works only when someone
sets up their own `mdmp_list` and puts its address in a `list address:port` line (server and launcher):
[how to set up your own](https://github.com/Joe13PL/MedievalDynastyMP/blob/main/docs/releasing.md). With `public 1` and
a `list` line, your public IP address, port, name and number of players are visible; with `public 0` or without a
`list` line, only those you give the address to know the server.

The first administrator in `rp`: after registering an account in the game, type `grant admin admin.*` in the server's
console, then `group <account> add admin`.

[MariaDB](database.md) can be used instead of SQLite.

## 2. Join

A player (the `client-windows` package, [player's guide](#instrukcja-dla-gracza)) types the address in the
**Po adresie** (By address) tab of `mdmp_launcher_gui.exe`, or in the console:

```
mdmp_launcher.exe --server 127.0.0.1:7777 --name Anna
```

Without the game you can join with the **bot** from the `tools` package: it takes the window files, prints everything
the server shows it and can click.

```
mdmp_bot.exe --server 127.0.0.1:7777 --name Bot --seconds 30
```

## 3. Your own gamemode

Make a folder `resources\my_mode\` with four files. (A resource's name: `a-z 0-9 _ -`.)

`resources\my_mode\meta.xml`:

```xml
<meta type="gamemode" autostart="false">
    <script src="main.lua" />
    <file src="ui/greeting.rml" />
    <file src="ui/greeting.rcss" />
</meta>
```

`resources\my_mode\main.lua`:

```lua
local WINDOW = "ui/greeting.rml"
local greetings = 0

-- the player has the window files: let them into the world
addEventHandler("onPlayerReady", function()
    setPlayerFeature(source, "sprint", true)      -- everything in the game is off until you switch it on
    if not isPlayerSpawned(source) then spawnPlayer(source) end
end)

addEventHandler("onPlayerSpawn", function()
    showUI(source, WINDOW, { data = { name = getPlayerName(source), greetings = greetings } })
end)

-- what comes from a window is always untrusted: check every value
addEventHandler("onPlayerUIEvent", function(file, action, values)
    if file ~= WINDOW then return end
    if action == "hello" then
        greetings = greetings + 1
        local message = tostring(values.message or ""):sub(1, 100)
        outputServerLog(getPlayerName(source) .. " says: " .. message)
        setUIData(source, WINDOW, { greetings = greetings })
    elseif action == "close" then
        hideUI(source, WINDOW)
    end
end)
```

`resources\my_mode\ui\greeting.rml`:

```html
<rml>
<head>
    <title>Greeting</title>
    <link type="text/rcss" href="greeting.rcss" />
</head>
<body data-model="server">
    <div class="window">
        <h1>Welcome, {{ name }}!</h1>
        <p>Greetings on the server: {{ greetings }}</p>
        <input type="text" name="message" data-submit="hello" />
        <button data-action="hello">Say hello</button>
        <button data-action="close">Close</button>
    </div>
</body>
</rml>
```

`resources\my_mode\ui\greeting.rcss`:

```css
body { font-size: 18dp; color: #e8dcc0; }
div, h1, p { display: block; }
.window { width: 420dp; margin: 120dp auto; padding: 20dp; background-color: #1e1812ee; border: 2dp #8a6d3b; }
h1 { font-size: 26dp; margin-bottom: 12dp; }
input.text { display: block; width: 100%; padding: 6dp; margin-bottom: 10dp; background-color: #0f0c09; }
button { display: inline-block; padding: 8dp 16dp; margin-right: 8dp; background-color: #6b4f24; }
button:hover { background-color: #8a6d3b; }
```

In `server.cfg` change `gamemode rp` to `gamemode my_mode` and restart the server (or in the console: `refresh`, then
`gamemode my_mode`). Check it with a bot that "clicks" `hello` in the window:

```
mdmp_bot.exe --server 127.0.0.1:7777 --name Bot --press hello --seconds 10
```

The bot prints `UI show my_mode:ui/greeting.rml`, and in the server's console you see `Bot says: hej z bota` (the bot
sends this Polish "hello from the bot").

## 4. Working on a resource

- After changing a file: `restart my_mode` in the console. Online players download only the changed files.
- Script errors appear in the server's console as `[lua] ERROR resource (...)`.
- **Windows without the game:** `mdmp_ui_preview.exe` from the `tools` package ([how](ui.md#podgląd-bez-gry)).
- Window errors on screen: give the player the `uierrors` feature ([window errors](ui.md#błędy-okien)).
- Editor completion: [`sdk\`](../sdk/README.md).

## 5. Security rules for scripts

The server checks the technical side: encryption, passwords, limits, movement. **Whether a player is allowed to do
something is checked by your script.** A modified client can send any action with any values from a window you showed
it, and any key press.

- Check every value from `onPlayerUIEvent`: whether it is a number, in what range, whether the player has the right.
- Point at a player's item by the stack number **and** a container that belongs to them according to your script
  ([items](lua.md#przedmioty-i-pojemniki)). Never take a container's name from a window.
- Into the database only through `?` parameters ([database](lua.md#baza-danych)).
- Change money and items in one transaction (`inventoryTransaction`, `dbBatch`).
- Text from a player must not be a pattern in `string.find`, `match` or `gsub`, nor go into `data-rml`.
- Install only resources you trust: they can ban, kick and change groups.

An example of how this looks in a whole mode: [`resources\rp_*`](../server/resources/rp_economy/main.lua). More:
[security](security.md).

## 6. Backups and updates

- Copy `data\` and `identity\` while the server is **stopped** (or the MariaDB database with its own tools).
- On an update replace `mdmp_server.exe` and the package's other files, keep `server.cfg`, `data\`, `identity\` and
  your own resources. Changes to resources' tables are made by `dbMigrate` (add new steps at the end).
- The client and the server must speak the same protocol version: otherwise the player gets "this server uses protocol
  N".

## Player's guide

It is in the client package as `CZYTAJ.md`.

## When something does not work

| Symptom | Check |
|---|---|
| "No answer from ..." in the launcher | whether the server runs, the address, the UDP port in the firewall and on the router |
| "this server has no gamemode running" | the `gamemode` line in `server.cfg` and errors at start in the console |
| the player sees no window | whether the file is in `meta.xml` as a `<file>`; `[lua] ERROR` errors in the console |
| "This build of the game was not tested" | [game versions](game-versions.md) |
| "this is not the server this client knows" | the server has a new key (a different `identity\`); the player removes the line from `known_servers.txt` |
| the character is pulled back | movement limits: `rp_policy` (`walkSpeed`, `sprintSpeed`), [movement checking](lua.md#sprawdzanie-ruchu) |
| the server shut down by itself | a crash report in `crashes\` beside the databases (the server's working folder): `crash-<time>.txt`, on Windows also `.dmp` |

**Server crashes.** When the server crashes, it writes a report into the `crashes` folder in its working folder: where
`data\` is (on Linux as a service: `/var/lib/mdmp/crashes`). On Windows these are `crash-<time>.txt` (the exception and
module) and `crash-<time>.dmp` (a memory dump of the server itself, to open in Visual Studio with `mdmp_server.pdb`
from the same version). On Linux it is `crash-<time>.txt` with the call stack; the same stack goes into the journal
(`journalctl -u mdmp-server`). After a restart the server says in the console how many reports are in the folder. A
dump holds the server's memory, including players' data, so send it only to someone you trust.
