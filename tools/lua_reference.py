"""Writes docs/lua-reference.md, the list of every function and event a server gives its scripts, from the signatures in
sdk/library/mdmp.lua and the descriptions here. A function or event without a description (or a description of one
that is not there) is an error, so the list stays whole; test_coverage checks mdmp.lua against the server.

    python tools/lua_reference.py          writes the document
    python tools/lua_reference.py --check  fails when the document is not what would be written
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "sdk" / "library" / "mdmp.lua"
TARGET = ROOT / "docs" / "lua-reference.md"

SECTIONS = {
    "events and commands": "Events and commands",
    "timers and output": "Timers and log",
    "the way into the world and the game's features": "Entering the world and game features",
    "players": "Players",
    "the interface (RmlUi windows, docs/ui.md)": "Windows (RmlUi, [ui.md](ui.md)) and keys",
    "movement": "Movement",
    "fighting": "Combat",
    "stats and life: the server keeps them until the player leaves": "Stats and life",
    "how the others see a player": "Appearance, name tag, item in hand, creator",
    "figures the server moves (NPCs): seen as players, with no game behind them": "Characters driven by the server (NPCs)",
    "the world: places, zones, dimensions and time; what a resource put there goes with it":
        "World: objects, zones, buildings, world resources, dimensions, time",
    "resources and settings": "Resources and settings",
    "waiting": "Waiting (async)",
    "JSON and files (data/<resource>/)": "JSON and files (`data/<resource>/`)",
    "the database of the scripts: SQLite, or MariaDB (docs/database.md); values only through ?":
        "Scripts' database (SQLite or MariaDB, [database.md](database.md)); values only through `?`",
    "items and containers: kept by the server, changed only by transactions": "Items and containers",
    "accounts, permissions and bans: scripts never see a password":
        "Accounts, permissions, bans (scripts never see a password)",
}

# name -> what it does
FUNCTIONS = {
    "addEventHandler": "Adds an event listener. Your own events have to be declared first (`addEvent`). In player events `source` is the player.",
    "removeEventHandler": "Removes this resource's listeners (all of the given name or one).",
    "addEvent": "Declares your own event; then any resource can listen to it and trigger it.",
    "triggerEvent": "Triggers your own event. `false, reason` when a listener vetoed it.",
    "cancelEvent": "Vetoes the event being handled, where that means something (entering, logging in, your own events, a movement violation).",
    "wasEventCancelled": "Whether an earlier listener vetoed.",
    "getCancelReason": "The reason of the veto.",
    "addCommandHandler": "A command (e.g. `/work`): the gamemode's chat passes lines starting with `/` here.",
    "removeCommandHandler": "Removes a command.",
    "executeCommand": "Runs a command as if the player typed it. `false`: there is no such command.",
    "setTimer": "Calls a function after a time (10 ms – 24 h), once or many times (`times` 0 = endless).",
    "killTimer": "Stops a timer.",
    "outputServerLog": "An entry in the server's log.",
    "print": "An entry in the server's log (values separated by tabs).",
    "spawnPlayer": "Places the character in the world (without a place: the new game start). `onPlayerSpawn` when the game confirms.",
    "isPlayerSpawned": "Whether the character is in the world.",
    "getServerMap": "The map from `server.cfg`.",
    "setPlayerFeature": "Switches a game feature on (HUD, running, inventory ...) or takes it back. Everything is off by default. It happens in the player's game, so it does not stop a cheater.",
    "getPlayerFeatures": "The player's features that are on.",
    "getPlayers": "All players on the server.",
    "isElement": "Whether it is a player still on the server.",
    "getPlayerName": "The nick.",
    "getPlayerID": "The player's short number (the one others see).",
    "getPlayerPosition": "The last place the server accepted.",
    "getPlayerVelocity": "The speed (cm/s: vx, vy, vz) with which the server last accepted movement; `false` when the player is nowhere.",
    "getPlayerRotation": "The rotation in degrees.",
    "isPlayerReady": "Whether they already have the resources' files.",
    "kickPlayer": "Kicks a player.",
    "showUI": "Shows a window of this resource (a `<file>` of meta.xml). `modal` is `true` by default; `auth = true`: the `login`/`register` actions go to accounts, and `password…` fields never reach the script.",
    "hideUI": "Hides a window.",
    "setUIData": "Replaces the given data fields of a window (up to 256 KB as JSON).",
    "bindKey": "A player's key calls a function. When a window takes typing, only F1–F12 are heard.",
    "unbindKey": "Removes a binding.",
    "setPlayerMovementLimits": "Movement limits (cm/s) and the checking mode (`enforce`, `log`, `off`).",
    "getPlayerMovementLimits": "The current movement limits.",
    "setPlayerStat": "A player's stat (e.g. health, hunger), from 0 to `max`. The server holds it.",
    "getPlayerStat": "A stat's value and maximum.",
    "killPlayer": "The character dies (`onPlayerWasted`); it comes back through `spawnPlayer`.",
    "isPlayerDead": "Whether the character is dead.",
    "setPlayerFrozen": "Holds the character in place (looks around, but does not walk or jump) while any resource wants it. "
                       "With `swing` it also swings the tool in hand, as in the game. "
                       "This is the player's game's behaviour: what depends on standing still the script checks itself.",
    "isPlayerFrozen": "Whether any resource holds the character in place.",
    "setPlayerWeapon": "Arms a player (`false` disarms) for combat in four directions: the held left mouse button takes a "
                       "swing to the side the mouse moves to (right, left, up: from above, down: thrust), releasing it "
                       "strikes (no sooner than after `windup` ms of swinging and no more often than `cooldown`; it lands "
                       "`strike` ms later); the right button raises the weapon to block on the side the mouse moved to. A bow "
                       "(`ranged` = the arrow's speed at full draw, cm/s; then also `draw` and `cooldown`): the held button "
                       "draws, releasing looses an arrow if the draw lasted at least `windup` ms (full after `draw` ms); the "
                       "server flies the arrow and decides the hit (it drops like a real one and keeps the rider's movement), "
                       "the resource gets `onPlayerShoot` before the shot (`cancelEvent()` = no arrow) and `onPlayerSwing` "
                       "with the hit. A bow does not block. Who a blow reaches is decided by the server: in front of the "
                       "attacker, within the arc `angle` and the reach `reach`, where the attacker saw them; this resource "
                       "gets `onPlayerSwing`. How much a blow takes is decided by the script. Disappears with the resource.",
    "getPlayerWeapon": "The player's weapon (`reach`, `angle`, `cooldown`, `targets`, `windup`, `strike`; a bow: also `ranged`, `draw`) or `false`.",
    "isPlayerGuarding": "Whether the player is holding the weapon raised to block, and on which side (`\"right\"`, `\"left\"`, "
                        "`\"overhead\"`, `\"thrust\"`).",
    "stopPlayerSwing": "A swing, or a released blow that has not arrived yet, ends without a hit (e.g. interrupted by a blow "
                       "taken); everyone nearby sees the weapon drop. `false`: the player was doing neither.",
    "showPlayerHurt": "The player's character shows a hit: a flinch from the game, or (blocked) a blow taken on the weapon. The picture only.",
    "setPlayerAppearance": "How others see the character (parts of the game's residents, or a face from the creator).",
    "setPlayerCreator": "Shows the player the preview of the game's character creator behind the server's windows; `false` hides it.",
    "getPlayerAppearance": "The appearance that was set.",
    "setPlayerNametag": "The text above the head: text, colour, range of visibility.",
    "getPlayerNametag": "The text, colour and range.",
    "setPlayerHeldItem": "A game item in the character's hand: others see the model, your own character takes it out as in the game (the picture only).",
    "getPlayerHeldItem": "The item in hand.",
    "setPlayerCarry": "A game item on the character's shoulder (one piece, e.g. a log): others see the model on the shoulder and the pose with a hand on the load (the picture only).",
    "getPlayerCarry": "The item on the shoulder and how many.",
    "setPlayerActivity": "What the character does in front of others: an animation of the game by a key from the [list of activities]"
                         "(gamemode.md#czynności-widziane-przez-innych) (`\"craft\"`, `\"sit_ground\"`, `\"emote_hello\"`, ...). "
                         "A looped one lasts until changed or `false`; a one-shot plays once when set (to repeat, set "
                         "`false` and then the key again). The picture only.",
    "getPlayerActivity": "The current activity.",
    "setPlayerClothing": "The server's own models on the character's body (clothes, armour): up to 4 `.glb` files of this resource (`<file>`), made in Blender on the skeleton template ([clothes.md](clothes.md)); the player and everyone who sees them see them. `false` or `{}`: nothing. They come off when the resource stops (the picture only).",
    "getPlayerClothing": "The model files on the character's body, as `resource/file` paths.",
    "setPlayerOutfit": "The game's clothes on the character, as the game dresses its own: up to 6 game item names (`\"Shirt_A\"`), each on its place of the body (feet, legs, torso, hands, hood, head), bare where there is nothing. Replaces the clothes of `setPlayerAppearance` (the head stays). `{}`: a naked body, `false`: the clothes of the appearance again. The player and everyone who sees them see it (the picture only).",
    "getPlayerOutfit": "The game's clothes on the character (an empty table: a naked body); `false` when the character is not dressed this way.",
    "createNpc": "A character standing in the world that players see like a player (name above the head, appearance). `setPlayerAppearance`, `setPlayerNametag`, `setPlayerHeldItem`, `setPlayerCarry`, `setPlayerClothing`, `setPlayerOutfit`, `getPlayerPosition` work on it; it is not in `getPlayers()` and hears nothing. Disappears with the resource; at most 200.",
    "destroyNpc": "Removes a character.",
    "isNpc": "Whether it is a server character and not a player.",
    "getNpcs": "All server characters (of every resource).",
    "walkNpc": "The character walks straight to a point (140 – walk, 400 – run) and stops; `onNpcArrive` is heard by the resource that made it. With map terrain (`getGroundZ`) only x and y count and the character stands on the ground; without it the height is as given, so cut a long way into short ones.",
    "walkNpcTo": "The character finds the path over the map terrain itself (`findPath`) and walks it, standing on the ground all the time; `onNpcArrive` on arrival. Needs map terrain.",
    "getGroundZ": "The ground's height at this spot, or `false` (the server does not have this map's terrain, or the spot is outside the map). A standing character is 110 higher.",
    "setMapTerrain": "Your own map terrain instead of the game's valley: a resource with `.glb` files from the map editor, a list of pieces `{file, solid}` and whether to hide the game's world. Players download it and place it before entering; the server takes its ground from `data/terrain/<resource>.bin`. `setMapTerrain(false)` goes back to the valley. Returns `true`, or `false` and a reason.",
    "editTerrain": "One brush stroke on your own map terrain, for all players and in the server's ground: `raise` lifts (a negative `amount` lowers), `flatten` levels to the height `amount`, `paint` paints a circle with the game ground `ground`, `cover` covers the whole terrain with it (`BirchGrass`, `BirchForest`, `MapleGrass`, `MapleForest`, `PineGrass`, `PineForest`, `Mud`, `Soil`, `PlowedSand`, `Sand`, `Snow_A`, `Snow_B`); radius 1–50 m. Returns `true`, or `false` and a reason.",
    "setTerrainEdits": "Replaces all strokes with the given list (undo, loading from a file); `{}` leaves the terrain as the pieces have it.",
    "isWalkable": "Whether one can stand there: there is ground, not too steep, nothing stands or grows there. `false` also without map terrain.",
    "findPath": "A path from place to place over the map terrain: a list of `{x, y, z}` (the goal last), roads are preferred; a spot where one cannot stand is moved to the nearest good one (up to 15 m). `false` and a reason when there is no path.",
    "setNpcPosition": "The character is at once at this place, standing.",
    "stopNpc": "The character stops where it is.",
    "setNpcCreature": "Everyone sees the character as an animal of the game (`\"doe\"`, `\"buck\"`, `\"boar\"`, `\"hare\"`, `\"wolf\"`, `\"horse\"`): it walks, trots or runs depending on its speed, a dead one lies on its side. Weapon swings (`onPlayerSwing`) hit it while it lives, according to its size. `false`: an ordinary character again. The picture only: what the animal does is decided by the script.",
    "getNpcCreature": "Which animal the character is and whether it is dead; `false` when it is not an animal.",
    "mountPlayer": "The player sits on a character that is a riding animal (`\"horse\"`), alive and without a rider; everyone sees "
                   "them in the saddle. The animal goes where the rider does, at their speed; the rider moves as before (that "
                   "a horse is faster than a person is decided by the movement limits: `setPlayerMovementLimits`). They "
                   "dismount through `dismountPlayer`, on death, on entering the world again, on leaving and when the animal "
                   "disappears. The picture only: who may ride what is decided by the script.",
    "dismountPlayer": "Takes the player out of the saddle; `false` when they were not sitting on anything.",
    "getPlayerMount": "The character the player sits on, or `false`.",
    "getNpcRider": "The player sitting on the character, or `false`.",
    "createWorldObject": "A place in the world with a marker and an `[E]` hint (`onPlayerInteract`).",
    "destroyWorldObject": "Removes a place.",
    "createZone": "A zone: `onPlayerEnterZone` and `onPlayerLeaveZone`.",
    "destroyZone": "Removes a zone.",
    "setWorldSeason": "Season and weather for everyone (the world's calendar).",
    "getWorldSeason": "Season, weather, day and year.",
    "setResourceKinds": "Which layers of the world's trees, plants and stones players can gather (`onPlayerUseResource`).",
    "setResourceTaken": "Takes a tree, plant or stone out of every player's world, or gives it back. With `fell` a tree being "
                        "taken now falls over in front of those nearby.",
    "createBuilding": "A game building (a row of `DT_ListOfBuildings`) for everyone, with what is already built (a mask).",
    "setBuildingBuilt": "What of a building is built (bit 0 the frame, bit 1 + s the module in slot s).",
    "destroyBuilding": "Removes a building.",
    "createFurniture": "Game furniture (a row of `DT_ListOfFurniture`) for everyone, as if built.",
    "destroyFurniture": "Removes furniture.",
    "createField": "A game field for everyone: 2 × 2 m squares along the world's axes, unploughed at first.",
    "setFieldSquare": "What is in a field's square now: state, seed, plant stage.",
    "destroyField": "Removes a field.",
    "setFieldPrompts": "What the `E` key says on a square in each state; without a text it cannot be asked about.",
    "setPlayerPlacing": "The player places a building or furniture, or marks out a field, with the game's ghost: the answer is `onPlayerPlace` or `onPlayerPlaceCancel`.",
    "isPlayerInZone": "Whether the player is in a zone.",
    "setPlayerDimension": "The player's dimension: they see only their own.",
    "getPlayerDimension": "The player's dimension.",
    "setWorldTime": "The time of day for everyone; `minutesPerDay` 0 stops time.",
    "getWorldTime": "Hour, minute and length of a day.",
    "getResourceName": "The name of this resource.",
    "call": "Calls a function exported by another resource (arguments and results are copied).",
    "get": "A resource setting (`meta.xml`, `server.cfg` or the console).",
    "set": "Changes a setting of this resource until the server stops.",
    "async": "Runs a function that can wait (`sleep`, `await`, `dbAwait`) without stopping the server.",
    "createPromise": "A promise and the functions that resolve or reject it.",
    "await": "Waits for a promise (only in `async`).",
    "sleep": "Waits the given number of milliseconds (only in `async`).",
    "toJSON": "A value as JSON.",
    "fromJSON": "JSON as a value.",
    "fileExists": "Whether a file is in `data/<resource>/`.",
    "fileRead": "Reads a file.",
    "fileWrite": "Writes a file (replaced in one step; up to 4 MB, 64 MB in total per resource).",
    "fileDelete": "Deletes a file.",
    "dbQuery": "One SQL query with parameters; the result in a callback.",
    "dbBatch": "Several queries in one transaction (all or nothing).",
    "dbMigrate": "The resource's tables: step n runs once in the database's life. Add new steps at the end.",
    "dbAwait": "`dbQuery` in `async`: returns the rows, an error as a Lua error.",
    "dbBatchAwait": "`dbBatch` in `async`.",
    "dbMigrateAwait": "`dbMigrate` in `async`.",
    "defineItem": "An item type: stack, weight in grams, wear (`uses`), whether it gets a date (`stamped`).",
    "setItemStamp": "The date for new dated items (e.g. the day of the world, for spoiling).",
    "getItemStamp": "The current date of items.",
    "createContainer": "A container (slots, capacity) or new limits for an existing one.",
    "getContainerItems": "The stacks in a container and its limits.",
    "countItems": "How many pieces of an item are in all containers.",
    "inventoryTransaction": "Operations on items (`add`, `remove`, `take`, `move`, `destroy`, `spend`) and SQL queries in one transaction: all or nothing.",
    "getPlayerAccount": "The player's account.",
    "getAccountPlayer": "The player logged in to an account.",
    "logoutPlayer": "Logs out.",
    "hasPermission": "A permission from the account's groups and `everyone` (a guest has none).",
    "getPlayerGroups": "The groups of the player's account.",
    "addAccountGroup": "Adds an account to a group.",
    "removeAccountGroup": "Removes an account from a group.",
    "setGroupPermission": "Sets a group's permission (`admin.kick`, `admin.*`, `*`).",
    "getGroupPermissions": "A group's permissions.",
    "banPlayer": "Bans the account (and optionally the IP address); 0 minutes = forever.",
    "banAccount": "Bans an account, also an absent one.",
    "unban": "Lifts a ban.",
    "getBans": "The list of bans.",
}

EVENTS = {
    "onResourceStart": ("name", "a resource starts (your own only)"),
    "onResourceStop": ("name", "a resource stops (your own only)"),
    "onSettingChange": ("name, old, new", "a setting changes (of your own resource only)"),
    "onPlayerConnect": ("nick, address, client version, game hash", "before the player enters; `cancelEvent(reason)` keeps them out"),
    "onPlayerJoin": ("", "a player joined (files may still be downloading)"),
    "onPlayerReady": ("", "in every resource, when the player has its files (after a resource restart also for those present)"),
    "onPlayerSpawn": ("map", "the character is in the world where `spawnPlayer` said"),
    "onPlayerQuit": ("reason", "the player leaves (still exists)"),
    "onPlayerUIEvent": ("file, action, values", "a click or a form in a window (only the resource that showed it)"),
    "onPlayerWasted": ("reason", "the character died"),
    "onPlayerMoveViolation": ("kind, how much, how much allowed, whether corrected", "a move past the limit; `cancelEvent()` lets it through"),
    "onPlayerInteract": ("object number", "used a place of this resource and was allowed to"),
    "onPlayerUseResource": ("layer, x, y, z", "asks for a tree, plant or stone of your list, standing by it"),
    "onPlayerEnterZone": ("zone", "entered a zone"),
    "onPlayerLeaveZone": ("zone", "left a zone"),
    "onPlayerPlace": ("name, x, y, z, yaw [, width, length]", "placed with the ghost what you asked for (a field: the corner and the size in squares)"),
    "onPlayerSwing": ("hits, direction, windupMs, shot, draw, speed", "a blow with a weapon this resource gave them arrived; `{ { player, distance, "
                      "blocked } }`, nearest first (empty when it reached nobody); direction: `\"right\"`, `\"left\"`, "
                      "`\"overhead\"` or `\"thrust\"`; windupMs: how long the swing lasted; an arrow hit: `shot` = `true`, "
                      "`distance` is the way it flew, draw 0..1, the arrow's speed in cm/s"),
    "onPlayerShoot": ("draw", "this resource's bow released: `cancelEvent()` takes the arrow away (the player has none); draw 0..1"),
    "onPlayerUseField": ("field, square", "asks to work on a square (from 1) of a field of this resource, close to it"),
    "onPlayerPlaceCancel": ("name", "gave up placing (also when they died)"),
    "onNpcArrive": ("", "`source`: the server character reached the point it was sent to; heard only by the resource that made it"),
    "onPlayerAuthRequest": ("`login`/`register`, account", "an attempt to log in or register; `cancelEvent(reason)` refuses"),
    "onPlayerRegister": ("account", "registered an account"),
    "onPlayerLogin": ("account", "logged in"),
    "onPlayerAuthFailed": ("action, code, account, reason", "logging in or registering failed"),
    "onPlayerLogout": ("account", "logged out"),
}

# what the Roleplay gamemode's resources give each other, for resources built on top of it
RP_EXPORTS = """## Gamemode `rp`: what to call from your own resource

Add your resource to `<include resource="..." />` in `resources/rp/meta.xml`, and in its `meta.xml` add `<include>` for
the resources it uses. Calls: `exports.rp_chat:notice(player, "text")`.

| Resource | Functions | What they give |
|---|---|---|
| `rp_characters` | `getCharacterName(p)`, `getCharacterId(p)`, `findPlayer(number)`, `keyOfName(surname)` | the character in the world or `false`; a player by the number from `/gracze` |
| | `respawn(p)`, `setStart(map, place)`, `setNametagColor(p, "#rrggbb"\\|nil)` | the character's start, the nick's colour |
| `rp_chat` | `notice(p, text [, "system"\\|"faction"\\|"admin"])`, `mayTalk(p, kind, text)` | a chat line; whether they may speak (mutes) |
| `rp_ui` | `setPlace(p, name)`, `setTask(p, text)`, `setCalendar(text)` | texts on the HUD |
| `rp_inventory` | `describeItems()` | names, weights, tools and game counterparts of all items |
| | `stackWorth(stack)`, `stackState(stack)`, `heldItem(p)`, `showInHand(p, model\\|false)` | the state of stacks and the item in hand |
| | `wornItems(p)`, `wearHeld(p, amount)` | what the character wears (place → item); wear of the item in hand |
| | `wearTool(p, kind, amount)`, `drawWater(p)`, `changed(p)`, `ledgerStatement(...)` | wear of tools, water, refreshing the inventory, a ledger entry |
| | `newPile(x, y, z, dimension, item, count)`, `pileDone(number, ok)` | things on the ground in your own transaction |
| `rp_needs` | `heal(p)`, `revive(p)`, `mealStatement(p, meal)`, `ate(p, id, meal)` | health and meals |
| | `setAirTemperature(°C)`, `setProtection(p, cold, warm)` | weather and clothes |
| `rp_skills` | `reward(id, what)`, `rewarded(p, id, parts)` | experience and technology in your transaction |
| | `technology(p, kind)`, `technologyName(kind)`, `hasScheme(p, recipe)`, `schemeStatement(id, recipe)`, `schemeBought(p, id, recipe)` | points and schemes |
| `rp_world` | `setTime(hour, minute)`, `getCalendar()`, `setSeason(season)`, `getTemperature()` | time, calendar, temperature |
| `rp_factions` | `getFaction(p)`, `setFaction(p, key, rank)`, `factionList()` | factions |
| `rp_economy` | `audit(p)`, `grant(p, amount, who, description)` | the ledger and new coins |
| `rp_gathering` | `cover(name, x, y, halfX, halfY, yaw)`, `uncover(name)` | hiding the world's things under something |
| `rp_building` | `demolishNear(p)` | demolishes the nearest building (20 m) |

A character's inventory is the container `rp:character:<getCharacterId>`: give and take through `inventoryTransaction`.
The gamemode's events: `rp:characterEntered` (`source` the player; surname), `rp:chatMessage` (`source`; kind, text; can
be vetoed) and `rp:help` (`source`; add your commands to `/pomoc` through `exports.rp_chat:notice`).

### Example: your own rewarding resource

```lua
-- resources/rp_gift/main.lua   (meta.xml: include rp_characters, rp_chat, rp_inventory)
addCommandHandler("gift", function(player)
    local id = exports.rp_characters:getCharacterId(player)
    if not id then return end
    inventoryTransaction({ { "add", "rp:character:" .. id, "bread", 2 } }, {}, function(ok)
        exports.rp_inventory:changed(player)
        exports.rp_chat:notice(player, ok and "You get bread." or "You have no room.")
    end)
end)
```
"""


def anchor(title):
    return re.sub(r"[^\w\- ]", "", title.lower()).strip().replace(" ", "-")


def parse():
    """[(section title, [(name, params, optional set, returns [types], param types)])], and the event names"""
    text = SOURCE.read_text(encoding="utf-8").replace("\r\n", "\n")
    events = re.findall(r'^---\| "(\w+)"\s+#', text, flags=re.M)
    sections, current, docs = [], None, []
    for line in text.split("\n"):
        heading = re.match(r"-- ---- (.+?) ----$", line)
        if heading:
            current = (heading.group(1), [])
            sections.append(current)
            docs = []
        elif line.startswith("---"):
            docs.append(line)
        else:
            function = re.match(r"function (\w+)\((.*)\) end$", line)
            exports = re.match(r"(exports) = nil$", line)
            if function:
                name, params = function.group(1), [p.strip() for p in function.group(2).split(",") if p.strip()]
                optional, types, returns = set(), {}, []
                for doc in docs:
                    one = re.match(r"---@param (\w+|\.\.\.)(\?)? (.+)", doc)
                    if one:
                        types[one.group(1)] = one.group(3)
                        if one.group(2):
                            optional.add(one.group(1))
                    back = re.match(r"---@return (.+)", doc)
                    if back:
                        returns.append(back.group(1))
                current[1].append((name, params, optional, returns, types))
            if function or exports or line.strip():
                docs = []
    return sections, events


def type_of(text):
    """the type at the start of an annotation: braces and angle brackets kept whole"""
    depth = 0
    for i, c in enumerate(text):
        depth += c in "{<(["
        depth -= c in "}>)]"
        if c == " " and depth == 0 and not text[:i].endswith((":", "|")):
            return text[:i]
    return text


def cell(text):
    return text.replace("|", "\\|")


def build():
    sections, events = parse()
    names = [f[0] for _, functions in sections for f in functions]
    problems = [f"no description of {n}" for n in names if n not in FUNCTIONS]
    problems += [f"no function {n}" for n in FUNCTIONS if n not in names]
    problems += [f"no description of the event {n}" for n in events if n not in EVENTS]
    problems += [f"no event {n}" for n in EVENTS if n not in events]
    problems += [f"no title for the section '{s}'" for s, f in sections if f and s not in SECTIONS]
    if problems:
        sys.exit("\n".join(problems))
    out = [
        "# Server Lua functions: the full list",
        "",
        "Everything an MDMP server gives its scripts. The file is made by `python tools/lua_reference.py` from",
        "[`sdk/library/mdmp.lua`](../sdk/library/mdmp.lua) (those definitions give completion in an editor,",
        "[sdk](../sdk/README.md)). How it works, with examples: [lua.md](lua.md); where to start:",
        "[creators.md](creators.md).",
        "",
        f"{len(names)} functions and {len(events)} events. Scripts run **on the server only**; `[x]` is an optional",
        "argument, `player` is a player.",
        "",
        "## Contents",
        "",
    ]
    titles = ["Server events"] + [SECTIONS[s] for s, f in sections if f] + ["Gamemode `rp`: what to call from your own resource"]
    for title in titles:
        plain = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", title)
        out.append(f"- [{plain}](#{anchor(plain)})")
    out += ["", "## Server events", "", "| Event | Arguments | When |", "|---|---|---|"]
    for name in events:
        arguments, when = EVENTS[name]
        out.append(f"| `{name}` | {cell(arguments)} | {cell(when)} |")
    for section, functions in sections:
        if not functions:
            continue
        out += ["", f"## {SECTIONS[section]}", "", "| Function | Returns | Description |", "|---|---|---|"]
        options = []
        for name, params, optional, returns, types in functions:
            shown = ", ".join(f"[{p}]" if p in optional else p for p in params)
            back = ", ".join(type_of(r) for r in returns) or "—"
            out.append(f"| `{name}({shown})` | {cell(back)} | {cell(FUNCTIONS[name])} |")
            for p in params:
                if p in types and type_of(types[p]).startswith("{"):
                    options.append(f"- `{name}`, `{p}`: `{type_of(types[p])}`")
        if options:
            out += ["", "Table fields:", "", *options]
    out += ["", RP_EXPORTS]
    return "\n".join(out).rstrip() + "\n"


def main():
    text = build()
    if "--check" in sys.argv:
        there = TARGET.read_text(encoding="utf-8").replace("\r\n", "\n") if TARGET.is_file() else ""
        if there != text:
            print("docs/lua-reference.md is not what tools/lua_reference.py writes: run it")
            return 1
        return 0
    TARGET.write_text(text, encoding="utf-8")
    print(f"{TARGET}: {len(FUNCTIONS)} functions, {len(EVENTS)} events")
    return 0


if __name__ == "__main__":
    sys.exit(main())
