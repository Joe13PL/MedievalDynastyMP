# Server Lua functions: the full list

Everything an MDMP server gives its scripts. The file is made by `python tools/lua_reference.py` from
[`sdk/library/mdmp.lua`](../sdk/library/mdmp.lua) (those definitions give completion in an editor,
[sdk](../sdk/README.md)). How it works, with examples: [lua.md](lua.md); where to start:
[creators.md](creators.md).

144 functions and 26 events. Scripts run **on the server only**; `[x]` is an optional
argument, `player` is a player.

## Contents

- [Server events](#server-events)
- [Events and commands](#events-and-commands)
- [Timers and log](#timers-and-log)
- [Entering the world and game features](#entering-the-world-and-game-features)
- [Players](#players)
- [Windows (RmlUi, ui.md) and keys](#windows-rmlui-uimd-and-keys)
- [Movement](#movement)
- [Stats and life](#stats-and-life)
- [Combat](#combat)
- [Appearance, name tag, item in hand, creator](#appearance-name-tag-item-in-hand-creator)
- [Characters driven by the server (NPCs)](#characters-driven-by-the-server-npcs)
- [World: objects, zones, buildings, world resources, dimensions, time](#world-objects-zones-buildings-world-resources-dimensions-time)
- [Resources and settings](#resources-and-settings)
- [Waiting (async)](#waiting-async)
- [JSON and files (`data/<resource>/`)](#json-and-files-dataresource)
- [Scripts' database (SQLite or MariaDB, database.md); values only through `?`](#scripts-database-sqlite-or-mariadb-databasemd-values-only-through)
- [Items and containers](#items-and-containers)
- [Accounts, permissions, bans (scripts never see a password)](#accounts-permissions-bans-scripts-never-see-a-password)
- [Gamemode `rp`: what to call from your own resource](#gamemode-rp-what-to-call-from-your-own-resource)

## Server events

| Event | Arguments | When |
|---|---|---|
| `onResourceStart` | name | a resource starts (your own only) |
| `onResourceStop` | name | a resource stops (your own only) |
| `onSettingChange` | name, old, new | a setting changes (of your own resource only) |
| `onPlayerConnect` | nick, address, client version, game hash | before the player enters; `cancelEvent(reason)` keeps them out |
| `onPlayerJoin` |  | a player joined (files may still be downloading) |
| `onPlayerReady` |  | in every resource, when the player has its files (after a resource restart also for those present) |
| `onPlayerSpawn` | map | the character is in the world where `spawnPlayer` said |
| `onPlayerQuit` | reason | the player leaves (still exists) |
| `onPlayerUIEvent` | file, action, values | a click or a form in a window (only the resource that showed it) |
| `onPlayerWasted` | reason | the character died |
| `onPlayerMoveViolation` | kind, how much, how much allowed, whether corrected | a move past the limit; `cancelEvent()` lets it through |
| `onPlayerInteract` | object number | used a place of this resource and was allowed to |
| `onPlayerUseResource` | layer, x, y, z | asks for a tree, plant or stone of your list, standing by it |
| `onPlayerEnterZone` | zone | entered a zone |
| `onPlayerLeaveZone` | zone | left a zone |
| `onPlayerPlace` | name, x, y, z, yaw [, width, length] | placed with the ghost what you asked for (a field: the corner and the size in squares) |
| `onPlayerUseField` | field, square | asks to work on a square (from 1) of a field of this resource, close to it |
| `onPlayerPlaceCancel` | name | gave up placing (also when they died) |
| `onNpcArrive` |  | `source`: the server character reached the point it was sent to; heard only by the resource that made it |
| `onPlayerSwing` | hits, direction, windupMs, shot, draw, speed | a blow with a weapon this resource gave them arrived; `{ { player, distance, blocked } }`, nearest first (empty when it reached nobody); direction: `"right"`, `"left"`, `"overhead"` or `"thrust"`; windupMs: how long the swing lasted; an arrow hit: `shot` = `true`, `distance` is the way it flew, draw 0..1, the arrow's speed in cm/s |
| `onPlayerShoot` | draw | this resource's bow released: `cancelEvent()` takes the arrow away (the player has none); draw 0..1 |
| `onPlayerAuthRequest` | `login`/`register`, account | an attempt to log in or register; `cancelEvent(reason)` refuses |
| `onPlayerRegister` | account | registered an account |
| `onPlayerLogin` | account | logged in |
| `onPlayerAuthFailed` | action, code, account, reason | logging in or registering failed |
| `onPlayerLogout` | account | logged out |

## Events and commands

| Function | Returns | Description |
|---|---|---|
| `addEventHandler(name, handler)` | boolean | Adds an event listener. Your own events have to be declared first (`addEvent`). In player events `source` is the player. |
| `removeEventHandler(name, [handler])` | boolean | Removes this resource's listeners (all of the given name or one). |
| `addEvent(name)` | boolean | Declares your own event; then any resource can listen to it and trigger it. |
| `triggerEvent(name, player, ...)` | boolean, string? | Triggers your own event. `false, reason` when a listener vetoed it. |
| `cancelEvent([reason])` | boolean | Vetoes the event being handled, where that means something (entering, logging in, your own events, a movement violation). |
| `wasEventCancelled()` | boolean | Whether an earlier listener vetoed. |
| `getCancelReason()` | string | The reason of the veto. |
| `addCommandHandler(name, handler)` | boolean | A command (e.g. `/work`): the gamemode's chat passes lines starting with `/` here. |
| `removeCommandHandler(name, [handler])` | boolean | Removes a command. |
| `executeCommand(player, line)` | boolean | Runs a command as if the player typed it. `false`: there is no such command. |

## Timers and log

| Function | Returns | Description |
|---|---|---|
| `setTimer(handler, milliseconds, [times], ...)` | integer | Calls a function after a time (10 ms – 24 h), once or many times (`times` 0 = endless). |
| `killTimer(id)` | boolean | Stops a timer. |
| `outputServerLog(text)` | — | An entry in the server's log. |
| `print(...)` | — | An entry in the server's log (values separated by tabs). |

## Entering the world and game features

| Function | Returns | Description |
|---|---|---|
| `spawnPlayer(player, [place])` | boolean | Places the character in the world (without a place: the new game start). `onPlayerSpawn` when the game confirms. |
| `isPlayerSpawned(player)` | boolean | Whether the character is in the world. |
| `getServerMap()` | "valley"\|"oxbow"\|"backwood" | The map from `server.cfg`. |
| `setPlayerFeature(player, name, on)` | boolean | Switches a game feature on (HUD, running, inventory ...) or takes it back. Everything is off by default. It happens in the player's game, so it does not stop a cheater. |
| `getPlayerFeatures(player)` | mdmp.Feature[]\|false | The player's features that are on. |

Table fields:

- `spawnPlayer`, `place`: `{ x?: number, y?: number, z?: number, yaw?: number, map?: "valley"|"oxbow"|"backwood" }`

## Players

| Function | Returns | Description |
|---|---|---|
| `getPlayers()` | mdmp.Player[] | All players on the server. |
| `isElement(value)` | boolean | Whether it is a player still on the server. |
| `getPlayerName(player)` | string\|false | The nick. |
| `getPlayerID(player)` | integer\|false | The player's short number (the one others see). |
| `getPlayerPosition(player)` | number\|false, number, number | The last place the server accepted. |
| `getPlayerVelocity(player)` | number\|false, number, number | The speed (cm/s: vx, vy, vz) with which the server last accepted movement; `false` when the player is nowhere. |
| `getPlayerRotation(player)` | number\|false | The rotation in degrees. |
| `isPlayerReady(player)` | boolean | Whether they already have the resources' files. |
| `kickPlayer(player, [reason])` | boolean | Kicks a player. |

## Windows (RmlUi, [ui.md](ui.md)) and keys

| Function | Returns | Description |
|---|---|---|
| `showUI(player, file, [options])` | boolean | Shows a window of this resource (a `<file>` of meta.xml). `modal` is `true` by default; `auth = true`: the `login`/`register` actions go to accounts, and `password…` fields never reach the script. |
| `hideUI(player, file)` | boolean | Hides a window. |
| `setUIData(player, file, data)` | boolean | Replaces the given data fields of a window (up to 256 KB as JSON). |
| `bindKey(player, key, state, handler, ...)` | boolean | A player's key calls a function. When a window takes typing, only F1–F12 are heard. |
| `unbindKey(player, key, [state], [handler])` | boolean | Removes a binding. |

Table fields:

- `showUI`, `options`: `{ modal?: boolean, data?: table, auth?: boolean }`

## Movement

| Function | Returns | Description |
|---|---|---|
| `setPlayerMovementLimits(player, limits)` | boolean | Movement limits (cm/s) and the checking mode (`enforce`, `log`, `off`). |
| `getPlayerMovementLimits(player)` | { speed: number, rise: number, fall: number, check: "enforce"\|"log"\|"off" }\|false | The current movement limits. |

Table fields:

- `setPlayerMovementLimits`, `limits`: `{ speed?: number, rise?: number, fall?: number, check?: "enforce"|"log"|"off" }`

## Stats and life

| Function | Returns | Description |
|---|---|---|
| `setPlayerStat(player, name, value, [max])` | boolean | A player's stat (e.g. health, hunger), from 0 to `max`. The server holds it. |
| `getPlayerStat(player, name)` | number\|false, number | A stat's value and maximum. |
| `killPlayer(player, [reason])` | boolean | The character dies (`onPlayerWasted`); it comes back through `spawnPlayer`. |
| `isPlayerDead(player)` | boolean | Whether the character is dead. |
| `setPlayerFrozen(player, frozen, [swing])` | boolean | Holds the character in place (looks around, but does not walk or jump) while any resource wants it. With `swing` it also swings the tool in hand, as in the game. This is the player's game's behaviour: what depends on standing still the script checks itself. |
| `isPlayerFrozen(player)` | boolean | Whether any resource holds the character in place. |

## Combat

| Function | Returns | Description |
|---|---|---|
| `setPlayerWeapon(player, weapon)` | boolean | Arms a player (`false` disarms) for combat in four directions: the held left mouse button takes a swing to the side the mouse moves to (right, left, up: from above, down: thrust), releasing it strikes (no sooner than after `windup` ms of swinging and no more often than `cooldown`; it lands `strike` ms later); the right button raises the weapon to block on the side the mouse moved to. A bow (`ranged` = the arrow's speed at full draw, cm/s; then also `draw` and `cooldown`): the held button draws, releasing looses an arrow if the draw lasted at least `windup` ms (full after `draw` ms); the server flies the arrow and decides the hit (it drops like a real one and keeps the rider's movement), the resource gets `onPlayerShoot` before the shot (`cancelEvent()` = no arrow) and `onPlayerSwing` with the hit. A bow does not block. Who a blow reaches is decided by the server: in front of the attacker, within the arc `angle` and the reach `reach`, where the attacker saw them; this resource gets `onPlayerSwing`. How much a blow takes is decided by the script. Disappears with the resource. |
| `getPlayerWeapon(player)` | mdmp.Weapon\|false | The player's weapon (`reach`, `angle`, `cooldown`, `targets`, `windup`, `strike`; a bow: also `ranged`, `draw`) or `false`. |
| `isPlayerGuarding(player)` | boolean, mdmp.Blow? | Whether the player is holding the weapon raised to block, and on which side (`"right"`, `"left"`, `"overhead"`, `"thrust"`). |
| `stopPlayerSwing(player)` | boolean | A swing, or a released blow that has not arrived yet, ends without a hit (e.g. interrupted by a blow taken); everyone nearby sees the weapon drop. `false`: the player was doing neither. |
| `showPlayerHurt(player, [blocked], [amount])` | boolean | The player's character shows a hit: a flinch from the game, or (blocked) a blow taken on the weapon. The picture only. |

## Appearance, name tag, item in hand, creator

| Function | Returns | Description |
|---|---|---|
| `setPlayerAppearance(player, look)` | boolean | How others see the character (parts of the game's residents, or a face from the creator). |
| `setPlayerCreator(player, creator, [camera])` | boolean | Shows the player the preview of the game's character creator behind the server's windows; `false` hides it. |
| `getPlayerAppearance(player)` | mdmp.Appearance\|false | The appearance that was set. |
| `setPlayerNametag(player, text, [options])` | boolean | The text above the head: text, colour, range of visibility. |
| `getPlayerNametag(player)` | string\|false, string, number | The text, colour and range. |
| `setPlayerHeldItem(player, gameItem)` | boolean | A game item in the character's hand: others see the model, your own character takes it out as in the game (the picture only). |
| `getPlayerHeldItem(player)` | string\|false | The item in hand. |
| `setPlayerCarry(player, gameItem, [count])` | boolean | A game item on the character's shoulder (one piece, e.g. a log): others see the model on the shoulder and the pose with a hand on the load (the picture only). |
| `getPlayerCarry(player)` | string\|false, integer? | The item on the shoulder and how many. |
| `setPlayerActivity(player, key)` | boolean | What the character does in front of others: an animation of the game by a key from the [list of activities](gamemode.md#czynności-widziane-przez-innych) (`"craft"`, `"sit_ground"`, `"emote_hello"`, ...). A looped one lasts until changed or `false`; a one-shot plays once when set (to repeat, set `false` and then the key again). The picture only. |
| `getPlayerActivity(player)` | mdmp.Activity\|false | The current activity. |
| `setPlayerClothing(player, files)` | boolean | The server's own models on the character's body (clothes, armour): up to 4 `.glb` files of this resource (`<file>`), made in Blender on the skeleton template ([clothes.md](clothes.md)); the player and everyone who sees them see them. `false` or `{}`: nothing. They come off when the resource stops (the picture only). |
| `getPlayerClothing(player)` | string[]\|false | The model files on the character's body, as `resource/file` paths. |
| `setPlayerOutfit(player, items)` | boolean | The game's clothes on the character, as the game dresses its own: up to 6 game item names (`"Shirt_A"`), each on its place of the body (feet, legs, torso, hands, hood, head), bare where there is nothing. Replaces the clothes of `setPlayerAppearance` (the head stays). `{}`: a naked body, `false`: the clothes of the appearance again. The player and everyone who sees them see it (the picture only). |
| `getPlayerOutfit(player)` | string[]\|false | The game's clothes on the character (an empty table: a naked body); `false` when the character is not dressed this way. |

Table fields:

- `setPlayerNametag`, `options`: `{ color?: string, range?: number }`

## Characters driven by the server (NPCs)

| Function | Returns | Description |
|---|---|---|
| `createNpc(name, x, y, z, [yaw], [dimension])` | mdmp.Player\|false, string? | A character standing in the world that players see like a player (name above the head, appearance). `setPlayerAppearance`, `setPlayerNametag`, `setPlayerHeldItem`, `setPlayerCarry`, `setPlayerClothing`, `setPlayerOutfit`, `getPlayerPosition` work on it; it is not in `getPlayers()` and hears nothing. Disappears with the resource; at most 200. |
| `destroyNpc(npc)` | boolean | Removes a character. |
| `isNpc(element)` | boolean | Whether it is a server character and not a player. |
| `getNpcs()` | mdmp.Player[] | All server characters (of every resource). |
| `walkNpc(npc, x, y, z, [speed])` | boolean | The character walks straight to a point (140 – walk, 400 – run) and stops; `onNpcArrive` is heard by the resource that made it. With map terrain (`getGroundZ`) only x and y count and the character stands on the ground; without it the height is as given, so cut a long way into short ones. |
| `walkNpcTo(npc, x, y, [speed])` | boolean, string? | The character finds the path over the map terrain itself (`findPath`) and walks it, standing on the ground all the time; `onNpcArrive` on arrival. Needs map terrain. |
| `getGroundZ(x, y)` | number\|false | The ground's height at this spot, or `false` (the server does not have this map's terrain, or the spot is outside the map). A standing character is 110 higher. |
| `setMapTerrain(resource, [pieces], [hideGame])` | boolean, string? | Your own map terrain instead of the game's valley: a resource with `.glb` files from the map editor, a list of pieces `{file, solid}` and whether to hide the game's world. Players download it and place it before entering; the server takes its ground from `data/terrain/<resource>.bin`. `setMapTerrain(false)` goes back to the valley. Returns `true`, or `false` and a reason. |
| `editTerrain(stroke)` | boolean, string? | One brush stroke on your own map terrain, for all players and in the server's ground: `raise` lifts (a negative `amount` lowers), `flatten` levels to the height `amount`, `paint` paints a circle with the game ground `ground`, `cover` covers the whole terrain with it (`BirchGrass`, `BirchForest`, `MapleGrass`, `MapleForest`, `PineGrass`, `PineForest`, `Mud`, `Soil`, `PlowedSand`, `Sand`, `Snow_A`, `Snow_B`); radius 1–50 m. Returns `true`, or `false` and a reason. |
| `setTerrainEdits(strokes)` | boolean, string? | Replaces all strokes with the given list (undo, loading from a file); `{}` leaves the terrain as the pieces have it. |
| `isWalkable(x, y)` | boolean | Whether one can stand there: there is ground, not too steep, nothing stands or grows there. `false` also without map terrain. |
| `findPath(x1, y1, x2, y2)` | table[]\|false, string? | A path from place to place over the map terrain: a list of `{x, y, z}` (the goal last), roads are preferred; a spot where one cannot stand is moved to the nearest good one (up to 15 m). `false` and a reason when there is no path. |
| `setNpcPosition(npc, x, y, z, [yaw])` | boolean | The character is at once at this place, standing. |
| `stopNpc(npc)` | boolean | The character stops where it is. |
| `setNpcCreature(npc, key, [dead])` | boolean | Everyone sees the character as an animal of the game (`"doe"`, `"buck"`, `"boar"`, `"hare"`, `"wolf"`, `"horse"`): it walks, trots or runs depending on its speed, a dead one lies on its side. Weapon swings (`onPlayerSwing`) hit it while it lives, according to its size. `false`: an ordinary character again. The picture only: what the animal does is decided by the script. |
| `getNpcCreature(npc)` | mdmp.Creature\|false, boolean | Which animal the character is and whether it is dead; `false` when it is not an animal. |
| `mountPlayer(player, npc)` | boolean, string? | The player sits on a character that is a riding animal (`"horse"`), alive and without a rider; everyone sees them in the saddle. The animal goes where the rider does, at their speed; the rider moves as before (that a horse is faster than a person is decided by the movement limits: `setPlayerMovementLimits`). They dismount through `dismountPlayer`, on death, on entering the world again, on leaving and when the animal disappears. The picture only: who may ride what is decided by the script. |
| `dismountPlayer(player)` | boolean | Takes the player out of the saddle; `false` when they were not sitting on anything. |
| `getPlayerMount(player)` | mdmp.Player\|false | The character the player sits on, or `false`. |
| `getNpcRider(npc)` | mdmp.Player\|false | The player sitting on the character, or `false`. |

Table fields:

- `editTerrain`, `stroke`: `{ op: "raise"|"flatten"|"paint"|"cover", x: number?, y: number?, radius: number?, amount: number?, ground: string? }`
- `setTerrainEdits`, `strokes`: `{ op: "raise"|"flatten"|"paint"|"cover", x: number?, y: number?, radius: number?, amount: number?, ground: string? }[]`

## World: objects, zones, buildings, world resources, dimensions, time

| Function | Returns | Description |
|---|---|---|
| `createWorldObject(x, y, z, [options])` | integer\|false | A place in the world with a marker and an `[E]` hint (`onPlayerInteract`). |
| `destroyWorldObject(id)` | boolean | Removes a place. |
| `createZone(x, y, z, radius, [options])` | integer\|false | A zone: `onPlayerEnterZone` and `onPlayerLeaveZone`. |
| `destroyZone(id)` | boolean | Removes a zone. |
| `setWorldSeason(season, [weather], [day], [year])` | boolean | Season and weather for everyone (the world's calendar). |
| `getWorldSeason()` | "spring"\|"summer"\|"autumn"\|"winter"\|false, integer?, integer?, integer? | Season, weather, day and year. |
| `setResourceKinds(kinds)` | boolean | Which layers of the world's trees, plants and stones players can gather (`onPlayerUseResource`). |
| `setResourceTaken(layer, x, y, [taken], [fell])` | boolean | Takes a tree, plant or stone out of every player's world, or gives it back. With `fell` a tree being taken now falls over in front of those nearby. |
| `createBuilding(row, x, y, z, yaw, [built])` | integer\|false | A game building (a row of `DT_ListOfBuildings`) for everyone, with what is already built (a mask). |
| `setBuildingBuilt(id, built)` | boolean | What of a building is built (bit 0 the frame, bit 1 + s the module in slot s). |
| `destroyBuilding(id)` | boolean | Removes a building. |
| `createFurniture(row, x, y, z, yaw)` | integer\|false | Game furniture (a row of `DT_ListOfFurniture`) for everyone, as if built. |
| `destroyFurniture(id)` | boolean | Removes furniture. |
| `createField(x, y, z, across, along)` | integer\|false | A game field for everyone: 2 × 2 m squares along the world's axes, unploughed at first. |
| `setFieldSquare(id, square, state, [seed], [stage])` | boolean | What is in a field's square now: state, seed, plant stage. |
| `destroyField(id)` | boolean | Removes a field. |
| `setFieldPrompts(prompts)` | — | What the `E` key says on a square in each state; without a text it cannot be asked about. |
| `setPlayerPlacing(player, row, [options])` | boolean | The player places a building or furniture, or marks out a field, with the game's ghost: the answer is `onPlayerPlace` or `onPlayerPlaceCancel`. |
| `isPlayerInZone(player, zone)` | boolean | Whether the player is in a zone. |
| `setPlayerDimension(player, dimension)` | boolean | The player's dimension: they see only their own. |
| `getPlayerDimension(player)` | integer\|false | The player's dimension. |
| `setWorldTime(hour, minute, [minutesPerDay])` | boolean | The time of day for everyone; `minutesPerDay` 0 stops time. |
| `getWorldTime()` | integer\|false, integer, number | Hour, minute and length of a day. |

Table fields:

- `createWorldObject`, `options`: `{ label?: string, prompt?: string, useRange?: number, showRange?: number, dimension?: integer, fallback?: boolean }`
- `createZone`, `options`: `{ dimension?: integer }`
- `setFieldPrompts`, `prompts`: `{ uncleared?: string, unploughed?: string, fertilized?: string, ploughed?: string, growing?: string, ready?: string }|false`
- `setPlayerPlacing`, `options`: `{ furniture?: boolean, terrainOnly?: boolean, field?: boolean }`

## Resources and settings

| Function | Returns | Description |
|---|---|---|
| `getResourceName()` | string | The name of this resource. |
| `call(resource, name, ...)` | any | Calls a function exported by another resource (arguments and results are copied). |
| `get(name)` | number\|boolean\|string\|nil | A resource setting (`meta.xml`, `server.cfg` or the console). |
| `set(name, value)` | boolean, string? | Changes a setting of this resource until the server stops. |

## Waiting (async)

| Function | Returns | Description |
|---|---|---|
| `async(body, ...)` | — | Runs a function that can wait (`sleep`, `await`, `dbAwait`) without stopping the server. |
| `createPromise()` | mdmp.Promise, fun(...: any): boolean, fun(why: any): boolean | A promise and the functions that resolve or reject it. |
| `await(promise)` | any | Waits for a promise (only in `async`). |
| `sleep(milliseconds)` | — | Waits the given number of milliseconds (only in `async`). |

## JSON and files (`data/<resource>/`)

| Function | Returns | Description |
|---|---|---|
| `toJSON(value)` | string | A value as JSON. |
| `fromJSON(text)` | any, string? | JSON as a value. |
| `fileExists(path)` | boolean | Whether a file is in `data/<resource>/`. |
| `fileRead(path)` | string\|false, string? | Reads a file. |
| `fileWrite(path, content)` | boolean, string? | Writes a file (replaced in one step; up to 4 MB, 64 MB in total per resource). |
| `fileDelete(path)` | boolean | Deletes a file. |

## Scripts' database (SQLite or MariaDB, [database.md](database.md)); values only through `?`

| Function | Returns | Description |
|---|---|---|
| `dbQuery(sql, [parameters], [callback])` | boolean | One SQL query with parameters; the result in a callback. |
| `dbBatch(statements, [callback])` | boolean | Several queries in one transaction (all or nothing). |
| `dbMigrate(steps, [callback])` | boolean | The resource's tables: step n runs once in the database's life. Add new steps at the end. |
| `dbAwait(sql, [parameters])` | mdmp.Row[], mdmp.QueryInfo | `dbQuery` in `async`: returns the rows, an error as a Lua error. |
| `dbBatchAwait(statements)` | mdmp.Row[], mdmp.QueryInfo | `dbBatch` in `async`. |
| `dbMigrateAwait(steps)` | mdmp.Row[], mdmp.QueryInfo | `dbMigrate` in `async`. |

Table fields:

- `dbBatch`, `statements`: `{ [1]: string, [2]?: any[] }[]`
- `dbBatchAwait`, `statements`: `{ [1]: string, [2]?: any[] }[]`

## Items and containers

| Function | Returns | Description |
|---|---|---|
| `defineItem(name, [options])` | boolean | An item type: stack, weight in grams, wear (`uses`), whether it gets a date (`stamped`). |
| `setItemStamp(stamp)` | boolean | The date for new dated items (e.g. the day of the world, for spoiling). |
| `getItemStamp()` | integer | The current date of items. |
| `createContainer(key, limits, [callback])` | boolean | A container (slots, capacity) or new limits for an existing one. |
| `getContainerItems(key, callback)` | boolean | The stacks in a container and its limits. |
| `countItems(item, callback)` | boolean | How many pieces of an item are in all containers. |
| `inventoryTransaction(operations, [statements], [callback])` | boolean | Operations on items (`add`, `remove`, `take`, `move`, `destroy`, `spend`) and SQL queries in one transaction: all or nothing. |

Table fields:

- `defineItem`, `options`: `{ stack?: integer, weight?: integer, uses?: integer, stamped?: boolean }`
- `createContainer`, `limits`: `{ slots: integer, capacity?: integer }`
- `inventoryTransaction`, `statements`: `{ [1]: string, [2]?: any[] }[]`

## Accounts, permissions, bans (scripts never see a password)

| Function | Returns | Description |
|---|---|---|
| `getPlayerAccount(player)` | string\|false | The player's account. |
| `getAccountPlayer(account)` | mdmp.Player\|false | The player logged in to an account. |
| `logoutPlayer(player)` | boolean | Logs out. |
| `hasPermission(player, permission)` | boolean | A permission from the account's groups and `everyone` (a guest has none). |
| `getPlayerGroups(player)` | string[] | The groups of the player's account. |
| `addAccountGroup(account, group, [callback])` | boolean | Adds an account to a group. |
| `removeAccountGroup(account, group, [callback])` | boolean | Removes an account from a group. |
| `setGroupPermission(group, permission, allowed)` | boolean | Sets a group's permission (`admin.kick`, `admin.*`, `*`). |
| `getGroupPermissions(group)` | string[] | A group's permissions. |
| `banPlayer(player, minutes, reason, [options])` | boolean | Bans the account (and optionally the IP address); 0 minutes = forever. |
| `banAccount(account, minutes, reason)` | boolean | Bans an account, also an absent one. |
| `unban(accountOrAddress)` | boolean | Lifts a ban. |
| `getBans()` | { account?: string, address?: string, reason?: string, author?: string, until_: integer }[] | The list of bans. |

Table fields:

- `banPlayer`, `options`: `{ address?: boolean }`

## Gamemode `rp`: what to call from your own resource

Add your resource to `<include resource="..." />` in `resources/rp/meta.xml`, and in its `meta.xml` add `<include>` for
the resources it uses. Calls: `exports.rp_chat:notice(player, "text")`.

| Resource | Functions | What they give |
|---|---|---|
| `rp_characters` | `getCharacterName(p)`, `getCharacterId(p)`, `findPlayer(number)`, `keyOfName(surname)` | the character in the world or `false`; a player by the number from `/gracze` |
| | `respawn(p)`, `setStart(map, place)`, `setNametagColor(p, "#rrggbb"\|nil)` | the character's start, the nick's colour |
| `rp_chat` | `notice(p, text [, "system"\|"faction"\|"admin"])`, `mayTalk(p, kind, text)` | a chat line; whether they may speak (mutes) |
| `rp_ui` | `setPlace(p, name)`, `setTask(p, text)`, `setCalendar(text)` | texts on the HUD |
| `rp_inventory` | `describeItems()` | names, weights, tools and game counterparts of all items |
| | `stackWorth(stack)`, `stackState(stack)`, `heldItem(p)`, `showInHand(p, model\|false)` | the state of stacks and the item in hand |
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
