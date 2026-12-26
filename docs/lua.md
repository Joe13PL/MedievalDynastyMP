# Lua and the interface

A short list of all functions and events: [lua-reference.md](lua-reference.md). Here: how they work.

All Lua code runs on the server (Lua 5.5), in a sandbox. The function names are in the style of MTA:SA.
Where to start: [creator's guide](creators.md). Editor completion: [LuaLS definitions](../sdk/README.md).

## Resource

```
resources/name/             a-z 0-9 _ -
  meta.xml
  main.lua
  ui/window.rml
```

```xml
<meta>
    <script src="main.lua" />              <!-- stays on the server -->
    <file src="ui/window.rml" />           <!-- downloaded by players -->
    <include resource="other" />           <!-- needed: starts first -->
    <export function="giveMoney" />        <!-- other resources can call it -->
    <setting name="startMoney" value="100" />
</meta>
```

- `<meta autostart="false">` switches automatic starting off.
- `<meta type="gamemode">` marks a gamemode. **One at a time** runs. Which one is said by `gamemode <name>` in
  `server.cfg`; without that line the server starts the only gamemode with autostart, and when there are several, none.
- The gamemode starts after the other resources. It cannot be included with `<include>`.
- Changing the gamemode (`gamemode <name>`) also stops the resources the old one included with `<include>` that have
  `autostart="false"` and nobody else needs. An example of a whole mode: [`rp`](gamemode.md).
- A resource without a `<script>` can have client files only: that is what a map terrain from the editor looks like
  ([own map terrain](#own-map-terrain)).
- Paths: relative, lower case, without `..`.
- Types of client files: `rml rcss png jpg jpeg webp tga ttf otf` and `glb` (clothing models, [description](clothes.md));
  up to 16 MB per file, 1 GB and 4096 files in total (the 0.20.0-alpha client accepts at most 256 MB).
- Files are read when the resource starts. After a change: `restart name`; online players download only the changed
  files.

**Dependencies:** stopping a resource first stops those that need it. `restart` then starts them again. `<include>` only
ensures order and running; functions are called through exports. A dependency loop is rejected.

### Server console

`resources`, `start`, `stop`, `restart <resource>`, `refresh` (new, changed and removed folders), `gamemode <name>`
(change of gamemode), `set <resource.name> <value>`. `status` shows whether the server keeps up
([how much it can take](capacity.md)).

## Sandbox

| There is | There is not |
|---|---|
| `assert error ipairs next pairs select tonumber tostring type pcall xpcall rawequal rawget rawlen rawset getmetatable setmetatable unpack` | `load loadstring dofile loadfile require collectgarbage` |
| `table string math utf8 coroutine`, from `os` only `time date clock difftime` | `io package debug`, the rest of `os`, `string.dump` |

- Every resource has **its own** global variables and copies of the libraries: replacing `string.format` in one changes
  nothing in the others.
- `setmetatable` rejects `__gc`. The metatables of strings and players are not accessible.
- **Memory:** one limit for all scripts together (`lua_memory_mb`, 256 by default). Past it a script gets a "not enough
  memory" error.
- **Time:** code running without a break longer than `lua_watchdog_ms` (3000 by default) is interrupted. Neither `pcall`,
  `xpcall`, coroutines nor `<close>` let it continue.
- For that reason: when the watchdog interrupts a script, the `xpcall` handler function is not called, and
  `coroutine.close` refuses to close a coroutine that ended with an error. `coroutine.wrap` does not close such a
  coroutine by itself.
- `table.insert` and `table.remove` do not work on a table with its own `__len`; `table.move` moves up to 10 million
  elements.
- **What the watchdog cannot interrupt:** a malicious pattern in `string.find`, `match` and `gsub`. **Never use a player's
  text as a pattern** (search with `string.find(s, x, 1, true)`).

The sandbox protects against mistakes and against other people's resources. A resource can still kick players and change
the game, so install only those you trust.

## Events

`addEventHandler(name, function)`; there can be many listeners, called in the order they were added. In player events the
variable `source` is the player. `removeEventHandler(name [, function])` removes only your own.

| Server event | Arguments | Notes |
|---|---|---|
| `onResourceStart` / `onResourceStop` | name | for your own resource only |
| `onSettingChange` | name, old, new | for your own resource only |
| `onPlayerConnect` | nick, IP address, client version, game SHA-256 | before the player enters; `cancelEvent(reason)` keeps them out. No `source`. The bot and the preview program have an empty game hash. [Game versions](game-versions.md) |
| `onPlayerJoin` | | UI files may still be downloading |
| `onPlayerReady` | | in **every resource** once for every player, when they have that resource's files; after a resource restart also for players already there |
| `onPlayerSpawn` | map | the player is in the world where the last `spawnPlayer` said |
| `onPlayerQuit` | reason | the player still exists |
| `onPlayerUIEvent` | file, action, values | only the resource that showed the document |
| `onPlayerWasted` | reason | the character died ([stats and death](#stats-and-death)) |
| `onPlayerMoveViolation` | kind, how much, how much allowed, whether there will be a correction | [movement checking](#movement-checking); `cancelEvent()` lets the move through |
| `onPlayerInteract` | object number | the player used your world object and **was allowed to** ([world](#world-objects-zones-dimensions-and-time)) |
| `onPlayerUseResource` | layer, x, y, z | the player asks for a tree, plant or rock of your list, standing by it ([game world resources](#game-world-resources)) |
| `onPlayerPlace` | name, x, y, z, yaw [, width, length] | the player placed with the game's ghost what you asked for ([buildings](#buildings), [fields](#fields)) |
| `onPlayerPlaceCancel` | name | ... or gave up (also when they died) |
| `onPlayerEnterZone`, `onPlayerLeaveZone` | zone number | entering and leaving your zone |

Restarting a resource recreates its world: its windows and the game features it switched on disappear with the old copy,
and the new one gets `onPlayerReady` for every player and can restore them. Players in the world stay in it
(`isPlayerSpawned`).

### Your own events and vetoes

```lua
-- the shop resource
addEvent("shop:buy")
if triggerEvent("shop:buy", player, "bread", 2) then
    -- nobody vetoed
end

-- any other resource
addEventHandler("shop:buy", function(item, count)
    if item == "bread" and not hasPermit(source) then cancelEvent("a permit is needed") end
end)
```

- `triggerEvent(name, player|nil, ...)` returns `true`, and after `cancelEvent(reason)` `false, reason`.
- The event must first be declared with `addEvent`. Server events cannot be faked.
- Every listener gets **its own copy** of the arguments. `wasEventCancelled()` and `getCancelReason()` say whether someone
  before it vetoed.

## Entering the world and client rules

The server lets players in only when a gamemode runs. **An empty gamemode gives nothing:** no game features, windows,
entering the world or chat. A script switches everything on ([example](../server/resources/welcome/main.lua)):

```lua
addEventHandler("onPlayerReady", function()
    setPlayerFeature(source, "sprint", true)
    if not isPlayerSpawned(source) then
        spawnPlayer(source, { x = 39419, y = 12047, z = 6840, yaw = 180 })  -- without a place: the new game start
    end
end)
```

| Function | Result |
|---|---|
| `spawnPlayer(p [, { x=, y=, z=, yaw=, map= }])` | tells the client to be at this place (when something stands there, e.g. the ground is higher, the game tries up to 3 m higher); `x y z` together or not at all, `map` by default from `server.cfg`. `onPlayerSpawn` when they are there |
| `isPlayerSpawned(p)` | whether they are in the world |
| `getServerMap()` | the map from `server.cfg` |
| `setPlayerFeature(p, name, true\|false)` | switches a [game feature](#game-features) on for a player or takes it back. By default **everything is off**. The feature works while any resource holds it |
| `getPlayerFeatures(p)` | the names switched on |
| `executeCommand(p, text)` | runs a command as if the player typed it (`"/kick 2 because"`, the slash optional, at most 256 words); `false` when there is no such command |

### Game features

| Name | Switches on | Notes |
|---|---|---|
| `hud` | the game's HUD and its notifications (e.g. about discovering a place) | |
| `sprint` | running | |
| `inventory` | the inventory and the whole book (map, skills, journal) and picking up | off: the game's inventory is emptied; an open book can still be closed |
| `interaction` | the interaction key `E`: doors, containers, workshops, gathering | items on the ground cannot be taken without `inventory` |
| `building` | the crafting and building menu (`Q`) | |
| `combat` | hitting and blocking with the mouse | |
| `pause` | the game's pause (the menu under `Esc`, the book) | without it the pause is taken off |
| `npcs` | the game's residents, bandits and merchants | takes effect **from the next world load** (set it before `spawnPlayer`, or on a map change) |
| `animals` | wild and farm animals | farm ones from the next world load |
| `uierrors` | not a game feature, but the [list of window errors](ui.md#window-errors) on the player's screen | for window authors |

All of this happens in the player's game, so **it does not stop a cheater**: the server is to decide about inventory, NPCs
and the world (M9–M11). Always blocked, without a name on the list: saving and loading, videos and intro, quests and
tutorials, cheats, photo mode, the game's world settings, "Unstuck" and the gesture wheel (`B`).

**There is no chat in the core.** Chat is a gamemode's window: it shows messages (`setUIData`), and what the player types
(`onPlayerUIEvent`) it sends on or gives to commands through `executeCommand`. Such a chat is in the example gamemode `rp`
(M7).

## Keys

```lua
local function toggle(player, key, state)  -- state: "down" or "up"
    ...
end
bindKey(player, "f2", "down", toggle)          -- "down", "up" or "both"; further arguments go to the function
unbindKey(player, "f2")                        -- or with "down" and the function: only those
```

| Function | Result |
|---|---|
| `bindKey(p, key, "down"\|"up"\|"both", fn, ...)` | `fn(player, key, "down"\|"up", ...)`; `true`, or `false` when the player left |
| `unbindKey(p, key [, state [, fn]])` | whether this resource had such a binding |

- **Keys:** `a`–`z`, `0`–`9`, `f1`–`f9`, `f11`, `f12`, `enter`, `tab`, `space`, `backspace`, `insert`, `delete`, `home`,
  `end`, `pgup`, `pgdn`, `arrow_l`, `arrow_u`, `arrow_r`, `arrow_d`, `num_0`–`num_9`. `Esc` (the game menu) and `F10`
  (the emergency exit from windows) belong to the player. There is no mouse or gamepad here.
- **The game gets the key too**: `bindKey` only listens. Whether the game does something with it is decided by the
  [game features](#game-features).
- When a modal window takes typing, only `f1`–`f12` are heard: other keys are typed into the window. So a window can be
  closed with the same `F` key that opened it, and a chat opened with `t` does not open from a letter in a field.
- The client only reports keys some resource bound. Holding is one press.
- Bindings belong to the resource: they disappear when it is stopped or the player leaves. After a restart bind them again
  (`onPlayerReady`). At most 10 000 per resource.
- A modified client can send any presses: check in the function whether the player is allowed.

## Stats and death

```lua
setPlayerStat(player, "health", 80, 100)       -- value and (optionally) maximum
local health, max = getPlayerStat(player, "health")   -- false when there is none
if health <= 0 then killPlayer(player, "fall") end  -- onPlayerWasted("fall")
-- later: spawnPlayer(player, place)           -- the character lives again
```

| Function | Result |
|---|---|
| `setPlayerStat(p, name, value [, max])` | the value clamped to 0..max (given, previous or 100). Name: 1–32 characters `a-z 0-9 _`; at most 64 per player |
| `getPlayerStat(p, name)` | `value, max` or `false` |
| `killPlayer(p [, reason])` | `false` when the player is not in the world (nor on the way into it) or already dead |
| `isPlayerDead(p)` | |

The numbers are held by the **server**: a change in the game's memory changes nothing here. They mean as much as a script
gives them, and stay while the player is on the server, across resource restarts too. A script saves them permanently
(e.g. in the database, like [`rp_needs`](gamemode.md#needs-and-death)). A dead character lies, does not move and others
do not see it; `spawnPlayer` brings it back.

## Holding in place

```lua
setPlayerFrozen(player, true, true)   -- e.g. while felling a tree: stands and swings what is in the hand
setPlayerFrozen(player, false)
```

| Function | Result |
|---|---|
| `setPlayerFrozen(p, hold [, swings])` | `false` when the player left; `swings`: the character hits with the tool in hand (first `setPlayerHeldItem`) |
| `isPlayerFrozen(p)` | whether any resource holds the character |

The character stands while **any** resource wants it: each releases only its own, and stopping a resource releases it by
itself. The player still looks around and uses windows, but does not walk or jump. This is **their game's** behaviour; the
server does not check positions because of it, so what depends on standing still (work at a tree) the script checks
itself. The swinging is the game's own blow (with sound), repeated while any resource wants it; it destroys nothing and
others do not see it. Example: [`rp_ui`](gamemode.md) and its work bar.

## Combat

```lua
-- a sword in hand: the held left mouse button takes a swing to the side the mouse moves to, releasing it strikes;
-- the right one raises the sword to block on the side the mouse moved to
setPlayerWeapon(player, { reach = 150, angle = 120, cooldown = 900, targets = 3, windup = 350, strike = 250 })
addEventHandler("onPlayerSwing", function(hits, direction, windupMs)
    for _, t in ipairs(hits) do   -- nearest first
        local damage = t.blocked and 2 or (direction == "overhead" and 36 or 30)
        setPlayerStat(t.player, "health", getPlayerStat(t.player, "health") - damage)
        showPlayerHurt(t.player, t.blocked, damage)
        if not t.blocked then stopPlayerSwing(t.player) end   -- the one hit loses their swing
    end
end)
```

| Function | Result |
|---|---|
| `setPlayerWeapon(p, { reach, angle, cooldown [, targets] [, windup] [, strike] } \| false)` | `false` when the player left; a bad argument is an error. `reach` in cm (up to 500), `angle` in degrees (1–360), `cooldown` in ms (200–10 000), `targets` 1–8 (1 by default), `windup` – the shortest swing in ms (0–3000, 0 by default), `strike` – from release to hit in ms (0–1000, 0 by default) |
| `getPlayerWeapon(p)` | `{ reach, angle, cooldown, targets, windup, strike }` or `false` |
| `isPlayerGuarding(p)` | `true, side` (`"right"`, `"left"`, `"overhead"`, `"thrust"`) when they hold the weapon to block; otherwise `false` |
| `stopPlayerSwing(p)` | interrupts a swing or a released blow that has not arrived yet; `false` when there was nothing |
| `showPlayerHurt(p [, blocked [, amount]])` | `false` when the player left; the character shows the hit (the picture only) |

`onPlayerSwing(hits, direction, windupMs)`: a blow of `source` with the weapon **this** resource gave them has just
arrived; `hits` is `{ { player =, distance = cm, blocked = true|false }, ... }`, nearest first (an empty table when it
reached nobody); `direction` is `"right"`, `"left"`, `"overhead"` or `"thrust"`, and `windupMs` – how long the swing
lasted.

Combat goes in four directions. Everyone nearby sees the swing, so one can get ready: a block held **on the left** (as the
defender sees it) stops a blow **from the right** of the attacker, on the right – a blow from the left, raised over the
head – a blow from above, lowered – a thrust. A block on the wrong side or with the back to the attacker does not count
(`blocked = false`). Raising a block during a swing is a feint: the swing is lost without a blow. Who a blow reaches is
decided by the server from positions it accepted itself, also at where the attacker saw the others a moment before
([protocol](protocol.md#combat)); from the client only the direction and the moment of releasing the button come. How much
a blow takes, armour, block, weapon wear and death are the script's business (e.g. [`rp_combat`](gamemode.md#combat)). The
weapon disappears when the resource stops; a dead player does not swing and is not hit.

## Horses and arrows

```lua
-- a bow: the held left button draws, releasing looses an arrow; the server computes the path
setPlayerWeapon(player, { ranged = 4500, draw = 1200, windup = 350, cooldown = 1200, reach = 200, angle = 25 })
addEventHandler("onPlayerShoot", function(draw)          -- 0..1; cancelEvent() = there is no arrow (they ran out)
    if arrowCount[source] <= 0 then cancelEvent() end
end)
addEventHandler("onPlayerSwing", function(hits, direction, windupMs, shot, draw, speed)
    -- shot == true: it is an arrow; draw 0..1, speed cm/s (arrows include the rider's movement)
end)

-- a horse: a server character everyone sees as a horse of the game; the rider sits in the saddle
local horse = createNpc("Bay", x, y, z, yaw)
setNpcCreature(horse, "horse")
mountPlayer(player, horse)       -- the horse goes where the rider does
dismountPlayer(player)
```

| Function | Result |
|---|---|
| `setPlayerWeapon(p, { ranged = cm/s, draw = ms, windup = ms, cooldown = ms, ... })` | arms with a bow: `ranged` is the arrow's speed at full draw (500–12000), `draw` – after how many ms the draw is full, `windup` – the shortest draw that looses an arrow. Reach and angle (`reach`, `angle`) serve for hitting an enemy with the arrow; the arrow drops (980 cm/s²) and is gone after sticking into the ground or hitting. `arrows` – how many arrows the player has: at 0 the bow cannot be drawn (without this field: no limit on the client's side) |
| `mountPlayer(p, npc)` | `true` or `false, reason`: the player sits on a living riding animal (`"horse"`) without a rider; everyone sees them in the saddle with the game's rider animations |
| `dismountPlayer(p)` | `false` when they were not sitting on anything |
| `getPlayerMount(p)` | the character (NPC) they sit on, or `false` |
| `getNpcRider(npc)` | the player on it or `false` |
| `getPlayerVelocity(p)` | `vx, vy, vz` in cm/s with which the server last accepted movement (for a blow from a horse) |

`onPlayerShoot(draw)`: **this** resource's bow was released; `cancelEvent()` takes the arrow away. Then the flying arrow
comes to `onPlayerSwing` with `hits`, and the one it hit is `blocked` if they held a block while facing the shooter. An
animal and a horse are NPCs, so in `hits` they are its `player`: whether it takes health is decided by the script (an
example: [`rp_combat`](gamemode.md#bow) and [`rp_riding`](gamemode.md#horse)). A rider dismounts on death, on entering the
world again, on leaving and when the horse disappears. That a horse is faster than a person is decided by the movement
limits (`setPlayerMovementLimits`).

## Appearance, name tag and the item in hand

How **others** see a player (the player sees the item in hand too):

```lua
setPlayerAppearance(player, { body = "female", head = 1, hair = 2, torso = 0, legs = 0, feet = 0 })
setPlayerNametag(player, "Jan Kowalski", { color = "#7ab4ff", range = 1500 })
setPlayerHeldItem(player, "StoneAxe")          -- false: nothing in hand
setPlayerCarry(player, "log")                  -- a log on the shoulder; false: nothing
setPlayerClothing(player, { "models/kirys.glb" })  -- your own models on the body; false: nothing
setPlayerOutfit(player, { "Shirt_A", "Pants", "SimpleShoes" })  -- the game's clothes on the body; false: the usual look
```

| Function | Result |
|---|---|
| `setPlayerAppearance(p, appearance \| false)` | `body` is `"male"` (default) or `"female"`; `head`, `torso`, `legs`, `feet`, `hat`, `neck`, `hair` are module numbers 0–63 or `false` (nothing). `creator`: the face from the [game's creator](#character-creator), instead of `head` and `hair` (those stay for a game that cannot show it). `false` instead of a table: the client shows its usual look (a copy of the local character) |
| `getPlayerAppearance(p)` | such a table (without empty parts) or `false` |
| `setPlayerNametag(p, text \| false [, { color, range }])` | the text above the head, up to 64 bytes; `color` `"#rrggbb"`, `range` 0–10000 cm (1500 by default) |
| `getPlayerNametag(p)` | `text, "#rrggbb", range` or `false` |
| `setPlayerHeldItem(p, name \| false)` | a row name from the game's item table (`DT_ListOfItems`, e.g. `StoneAxe`, `SimpleTorch`, `RyeBread`): letters, digits and `_`, up to 64 |
| `getPlayerHeldItem(p)` | the name or `false` |
| `setPlayerCarry(p, name \| false [, count])` | what the character carries on the shoulder: `count` is 1 (1 by default; more do not fit in a hand), the name as above (a log is `log`). Others see the model on the shoulder and the character with a hand holding the load; your own screen does not see your own body, so you carry it only for others' eyes. It is only the picture: the weight and the ban on running and working are the script's rules (`setPlayerMovementLimits`, `setPlayerFeature`) |
| `getPlayerCarry(p)` | `name, count` or `false` |
| `setPlayerClothing(p, { file, ... } \| false)` | the server's own models on the body (clothes, armour), drawn in this order: up to 4 `.glb` files among this resource's `<file>`, made in Blender on the character's skeleton template ([clothes and armour](clothes.md)). The player sees them (in third person) and everyone who sees them. They come off when the resource stops. The picture only |
| `getPlayerClothing(p)` | a table of paths `"resource/file.glb"` (empty: nothing) or `false` when there is no such player |
| `setPlayerOutfit(p, { row, ... } \| false)` | the game's clothes on the body, as in single player: up to 6 rows of the game's item table (`DT_ListOfItems`, e.g. `Shirt_A`, `Pants`, `SimpleShoes`, `IronArmour`), each once. The place on the body comes from the item; what is missing is bare (an empty table: underwear only). Your own character wears them in the game's inventory (seen in first person too), others see them instead of the residents' modules. `false`: the usual look. The picture only: protection and weight are the script's rules |
| `getPlayerOutfit(p)` | a table of rows or `false` (the usual look, or there is no such player) |

The module numbers are positions in the `Male` and `Female` rows of the game's resident table (`DT_NPCMeshesGen`; export:
[`tools/export_data.py`](../tools/export_data.py)). A number outside the table or an empty entry shows nothing. The server
does not know these tables: names and numbers are checked only by the viewer's game, and what is not there it does not
show (an entry in their `client.log`). The item in hand is **only the picture**: it is in no container and nothing can be
done with it. **Your own character** gets it the way it is taken out in the game: the client puts one piece into the
game's empty inventory, pins it to the first quick slot and takes it out with the game's animation, and on a change puts
it away and takes it back. The left button (hitting) and the game's slot keys are blocked. With the `inventory` feature on,
the client does not touch your own hand. The appearance stays while the player is on the server, across resource restarts
too; a script saves it permanently. Example: [`rp_characters`](gamemode.md#appearance-and-name-tag).

## Character creator

```lua
setPlayerCreator(player, { body = "female", age = 30, hair = 4, hairColor = 9 }, "head")
setPlayerCreator(player, false)
```

| Function | Result |
|---|---|
| `setPlayerCreator(p, choices \| false [, camera])` | on the player's screen a preview from **the game's own creator**: the character on a dark background on the left, the server's windows above it. `camera`: `"body"` (default), `"head"`, `"hair"`, `"eyes"`, `"nose"`, `"mouth"`, `"ears"`. `false` takes the preview off; it also disappears when the resource stops. `false` as the result: the player left |

`choices` is `body` and any of the numbers: `age` (18–100; the game shows 18–60), `skinColor`, `skinType`, `face`,
`eyes`, `nose`, `mouth`, `ears`, `iris`, `secondIris`, `eyebrows`, `eyebrowsColor`, `hair`, `hairColor`, `beard`,
`beardColor`, `scars`, `moles`, `freckles`, `eyeMakeup`, `eyeMakeupColor`, `lipsMakeup`, `lipsMakeupColor` (0–63),
`scarsIntensity`, `molesIntensity`, `frecklesIntensity`, `eyeMakeupIntensity`, `lipsMakeupIntensity` (tenths, 0–10),
`scarsFlipped` (0–1) and `voice` (0–15; the game has three voices per body). A missing number is 0, and for age 18.

How many choices each body really has the server does not know: it is the game's data. The ranges measured in game
2.7.0.5, without the hairstyles and beards of paid add-ons, are in
[`looks.lua`](../server/resources/rp_characters/looks.lua). **The character's appearance belongs to the server**: nothing
is chosen in the game's creator, the client gets only what to show, and its "Accept" button is blocked. The character turns
when dragged with the mouse where there is no window.

**On other players** (`setPlayerAppearance` with `creator`) the client briefly creates a hidden creator renderer far below
the world, gives it these choices, copies the head, hairstyle and facial hair with their materials from it onto a character
made of the residents' modules, and removes the renderer. If that fails, `head` and `hair` remain. The **shapes of eyes,
nose, mouth and ears** do not carry over (the game makes them with an animation another's character does not have). The
hands and body are from the residents, so their tone may differ from the face, and hair may stick out from under a cap.

## World: objects, zones, dimensions and time

```lua
local well = createWorldObject(39700, 11560, 6760,
    { label = "Well", prompt = "Draw water", useRange = 250, showRange = 5000 })
addEventHandler("onPlayerInteract", function(object)
    if object == well then outputServerLog(getPlayerName(source) .. " draws water") end
end)

local square = createZone(39419, 12047, 6796, 2500)
addEventHandler("onPlayerEnterZone", function(zone) --[[ ... ]] end)

setWorldTime(8, 0, 48)          -- 8:00, a day lasts 48 real minutes (0 = time stands)
setPlayerDimension(player, 3)    -- sees and reaches only what is in dimension 3
```

| Function | Result |
|---|---|
| `createWorldObject(x, y, z [, { label, prompt, useRange, showRange, dimension, fallback }])` | a number (never given twice) or `false` when there are too many objects (20 000). `showRange` 0–20000 (3000 by default), `useRange` 0–1000 (250 by default, 0 = not usable), `label` and `prompt` up to 64 bytes, `dimension` 0 by default; `fallback = true`: `E` picks this place only when there is no other in reach |
| `destroyWorldObject(number)` | only this resource's object |
| `createZone(x, y, z, radius [, { dimension }])` | a number; a sphere; without `dimension` in all dimensions |
| `destroyZone(number)`, `isPlayerInZone(player, number)` | |
| `setPlayerDimension(player, 0–65535)`, `getPlayerDimension(player)` | |
| `setWorldTime(hour, minute [, minutes_per_day])` | 0 = time stands, from 0.4; without the third: the pace stays (at first it stands) |
| `getWorldTime()` | `hour, minute, minutes_per_day` or `false` when nobody has set the time |
| `setWorldSeason(season [, weather [, day [, year]]])` | `"spring"`, `"summer"`, `"autumn"` or `"winter"`; weather is the number of the kind of day of that season in the game (0–15, 0 by default, without rain); day of the season 1–1000 and year 1–10000 (1 by default). `setWorldSeason(false)` gives the game its own calendar back |
| `getWorldSeason()` | `season, weather, day, year` or `false` when nobody has set it |

**Calendar.** The server does not count it by itself: days, seasons and weather are the gamemode's rules (in Roleplay
`rp_world` does it). Every player's game shows the given season and kind of day (snow, leaves, clouds, rain). The calendar
disappears with the resource that set it.

**Objects.** A player learns about the objects of their dimension within `showRange` (up to the 64 nearest) and sees a
marker with the `label` above them. At an object with a `prompt`, within `useRange`, they see „[E] *prompt*”. After `E`
the client only **asks**. The script gets `onPlayerInteract` only once the server has checked:

- the character is in the world, alive and its movement is not just being corrected;
- the server itself told the player about this object before, and it is in their dimension;
- the distance from the **last position the server accepted** is at most `useRange` + 1 m (the player's game may be a
  fraction of a second ahead);
- at most 5 requests per second (10 at once), and the same object at most once per half second.

Rejected requests are logged by the server (at most once a minute per player). Whether this player is allowed is checked
by the script.

**Zones** are counted five times a second from the accepted positions of living characters in the world. Leaving the game
and removing a zone do not call `onPlayerLeaveZone`.

A **dimension** separates players (they do not see each other), objects and zones. The chat and handing things over in
`rp` check it too.

**Time** is one for everyone: the client keeps the game's clock on the server's time (hour and minute; the day and season
stay from each player's game). As long as no script sets the time, every game has its own.

Objects, zones and time belong to a resource and disappear with it.

## Server characters (NPCs)

The server has no game, so it does not compute their artificial intelligence; instead it can **drive a character like a
player**: it stands in the world, has a name above its head, an appearance, an item in hand and on the shoulder, and others
see it just like a player (smooth movement, clothes from the creator). What it does is said by a script.

```lua
local smith = createNpc("Smith John", 39500, 12100, 6796, 90)   -- a name like a player's; a taken name (a player's too) = false, reason
exports.rp_characters:dress(smith, { body = "male", creator = { age = 45 } })
setPlayerNametag(smith, "Smith John", { color = "#c9b27c", range = 1500 })
walkNpc(smith, 39560, 12100, 6796, 120)   -- straight, 140 cm/s is a walk, 400 a run; then it stands
addEventHandler("onNpcArrive", function() print(getPlayerName(source) .. " arrived") end)
```

- `createNpc`, `destroyNpc`, `walkNpc`, `setNpcPosition`, `stopNpc`, `isNpc`, `getNpcs`; for appearance, name tag, hand,
  shoulder and position the same functions as for players serve (`setPlayerAppearance`, `setPlayerNametag`,
  `setPlayerHeldItem`, `setPlayerCarry`, `getPlayerPosition`, `getPlayerName`).
- They are not in `getPlayers()`, get no player events and hear nothing; at most 200. They disappear with the resource
  that made them.
- `onNpcArrive` (source: the character) is heard only by the resource that made it.
- **Terrain:** without [map terrain](#map-terrain) a character walks **in a straight line through the given heights** (cut a
  long way into short sections). With terrain: `walkNpcTo` finds the path by itself, and `walkNpc` knows only x and y; it
  always stands on the ground.
- A model: the `rp_npc` resource of the `rp` gamemode (three residents of Rozstaje walking routes with breaks).
- **An animal:** `setNpcCreature(character, "doe")` (`"buck"`, `"boar"`, `"hare"`, `"wolf"`) shows the character to
  everyone as the game's animal: it walks, trots or runs depending on how fast you drive it; with a third argument `true`
  it lies dead on its side. Weapon blows ([combat](#combat)) hit a living animal according to its size: the hits go to the
  resource that armed the player, with the character in `player` (`isNpc`). The client takes the model and animations from
  its own copy of the game; it does not make the game's creature itself (its AI). A model: `rp_hunting`.

## Map terrain

The server has no game, so it does not know the terrain. The owner can give it one as a **grid** made from their copy of the
game: the ground's height every 2.5 m and flags "occupied" (building, tree, rock), "steep" (over 40°), "road or river" and
"map edge". The server loads the file `<data>/terrain/<map>.bin` (e.g. `data/terrain/valley.bin`) when resources start; in
the log: `the ground of map valley: 1033 x 833 cells`. It is the game's data, so it never goes into the repository or
packages.

```
python -I tools/make_items.py GAMEDATA SERVER      # copies GAMEDATA/grid_<map>.bin to SERVER/data/terrain/<map>.bin
```

The grid is made from a dump of the research build of the client (`tools/make_terrain_grid.py`, described in
`docs/plan-v2.md`). For `valley` and `oxbow` the game's owner can make it themselves; `backwood` needs the game with that
DLC.

| Function | Result |
|---|---|
| `getGroundZ(x, y)` | the ground's height, or `false` (without map terrain or outside the map); a standing character is **110 higher** |
| `isWalkable(x, y)` | whether one can stand there |
| `findPath(x1, y1, x2, y2)` | a list of `{x, y, z}` points of the path (the goal last), roads (splines) are easier; `false` and a reason when there is none |
| `walkNpcTo(npc, x, y [, speed])` | the character finds the path itself and walks it, `onNpcArrive` at the end |

A spot where one cannot stand is moved to the nearest good one (up to 15 m). Path finding has a limit (300 thousand checked
cells): a very long path, or one that does not exist, ends with `false`. Without the file these functions return `false`,
and characters walk straight, so a resource should cope with that (like `rp_npc`).

### Own map terrain

`setMapTerrain(resource, pieces [, hideGame])` shows every player a terrain made in the [map editor](mapy.md). `pieces` is a
list of `{ file = "terrain/c_0_0.glb", solid = true }`: `.glb` files of the resource `resource` (at most 2048), with
collision when `solid` (water has none). With `hideGame` the game's valley disappears with its collision, sounds and
things, and the game's characters and animals do not appear (a new map). Without it the terrain stands beside the valley.

- A resource with files only (no scripts) is started if it is not running. The editor makes such a one
  (`resources/mapa_<name>/`).
- From then on the server's ground is `data/terrain/<resource>.bin` (`getGroundZ`, `isWalkable`, `findPath`); without that
  file the server knows no ground while the terrain is on.
- A player gets the terrain before entering the world. Their client first places the whole terrain, then hides the valley,
  and only then places the character.
- `setMapTerrain(false)` goes back to the game's valley from the next world load on the player's side (in the world that
  hid it, its ground does not come back), and the server's ground is the game map's grid again.
- The terrain disappears when the resource that switched it on, or the resource with its files, stops.
- A player already in the world gets it at once: their client places the terrain and hides the valley along with the ground
  under the character, so move them to the new terrain then (`spawnPlayer`; the client places them there only once the
  terrain stands). `rp_mapa` does this.
- It needs a client with protocol 24. `rp_mapa` does this by itself for a map file with its own terrain.

## Game world resources

The trees, bushes, stones and mushrooms the game has in the world are **layers** (the game's classes, e.g.
`BP_ResourceFoliage_Pine_c_C`); an object is a layer and X, Y in centimetres. The server does not know their positions:
that is the script's knowledge (the `rp` gamemode has a [catalog from the game's world](gamemode.md#gathering)).

```lua
setResourceKinds({ BP_ResourceFoliage_Pine_c_C = { prompt = "Fell: Spruce", reach = 300 } })

addEventHandler("onPlayerUseResource", function(layer, x, y, z)
    -- whether something really stands there, and whether they may: the script checks
    setResourceTaken(layer, math.floor(x + 0.5), math.floor(y + 0.5))
end)
```

| Function | Result |
|---|---|
| `setResourceKinds({ layer = { prompt, reach } })` | the layers players can ask about, with what the hint says (`[E] …`), and the reach in cm (300 by default, up to 1000); replaces this resource's previous list. Up to 128 layers in total. `false`: too many |
| `setResourceTaken(layer, x, y [, taken [, felled]])` | `true` (default): disappears for all players, also those who join later; `false`: comes back. `felled`: a tree that is disappearing now first falls over in front of those nearby. Only the resource that took it can give it back. Up to 100 000 at once |

The client's game shows a hint at the object the camera looks at, and after `E` only **asks**. The event comes only once
the server has checked: the character is in the world, alive, its movement not being corrected, in dimension 0, the layer
is on the list, the object is not taken yet, **horizontally** no farther than `reach` + 1 m from the accepted position and
no more than 7 m higher or lower, not too often. The list and taken objects belong to the resource and disappear with it.

## Buildings

Buildings are **the game's own buildings**: the name is a row of its building table (`House1`, `Smithy1`, `Well` ...). The
server shows them to all players with what has been built of them; what costs how much and who may place it is the script's
business (the `rp` gamemode has [building](gamemode.md#building)).

```lua
local number = createBuilding("House1", x, y, z, yaw)     -- the foundation only; sixth argument: what already stands
setBuildingBuilt(number, 1 | (2 << 0))                      -- the frame and the module in slot 0
setPlayerPlacing(player, "House1")                          -- the player chooses the spot with the game's ghost

addEventHandler("onPlayerPlace", function(name, x, y, z, yaw)
    -- the game's ghost allowed it (ground, water, obstacles); the rest the script checks: place, other buildings, materials
    createBuilding(name, x, y, z, yaw)
end)
```

| Function | Result |
|---|---|
| `createBuilding(name, x, y, z, yaw [, built])` | the number of the building in the world or `false` (up to 2000 on a server). The number lives while the resource runs |
| `setBuildingBuilt(number, built)` | a mask: bit 0 the frame, bit `1 + s` the module in slot `s` (0–61). `false`: not yours |
| `destroyBuilding(number)` | removes your building |
| `createFurniture(name, x, y, z, yaw)` | **the game's furniture** (a row of the furniture table, e.g. `SimpleChest`) for everyone, or `false`; buildings and furniture together up to 4000 |
| `destroyFurniture(number)` | removes your furniture |
| `setPlayerPlacing(player, name\|false [, options])` | a building ghost for the player (with `{ furniture = true }` a furniture ghost, with `{ field = true }` and the name `"Field"` marking out a [field](#fields)): **R** turns, **Enter** places (when the ghost is green), **Backspace** cancels; `false` ends it. `terrainOnly`: furniture on the ground only. The answer comes once, only to the resource that asked |

`onPlayerPlace` comes only for your request and only from a spot close to the character
([what the server checks](protocol.md#buildings-and-furniture)). The ground and obstacles were judged by the client, so do not treat it as
proof: check protected places and other buildings yourself.

## Fields

Fields are **the game's own fields**: 2 × 2 m squares along the world's axes. The server holds what is in each of them and
shows it to everyone; who may work on them, with what, and what comes out of them is the script's business (the `rp`
gamemode has [farming](gamemode.md#farming)).

```lua
setPlayerPlacing(player, "Field", { field = true })           -- the player marks out a field with the game's ghost: Enter, Enter
addEventHandler("onPlayerPlace", function(name, x, y, z, yaw, width, length)
    if name ~= "Field" then return end
    local field = createField(x, y, z, width, length)         -- all squares unploughed
    setFieldSquare(field, 1, "growing", 1, 1)                  -- square 1: wheat, first stage
end)
setFieldPrompts({ unploughed = "Plough", ready = "Harvest" })  -- only these states can be asked about with the E key
addEventHandler("onPlayerUseField", function(field, square) end)
```

| Function | Result |
|---|---|
| `createField(x, y, z, width, length)` | the field's number or `false` (up to 500 fields and 20 000 squares on a server). `x`, `y`: the corner with the smallest coordinates (to the nearest 50 cm), `z`: ground; sides of 2–16 squares |
| `setFieldSquare(number, square, state [, seed, stage])` | square from 1: `i * length + j + 1` (`i` along x, `j` along y). States: `"uncleared"`, `"unploughed"`, `"fertilized"`, `"ploughed"`, `"growing"`, `"ready"`; seed: the game's `ESeeds` (0–14), stage: `EPlantStage` (0–127) |
| `destroyField(number)` | removes your field |
| `setFieldPrompts({ state = text } \| false)` | the text of the `E` key on a square in the given state (up to 64 bytes); one set for all fields (the last one to set it) |

`onPlayerUseField(field, square)` comes only to the field's owner, once the server has checked that the character is alive,
in the world at that square and the state has a text ([what the server checks](protocol.md#fields)). The marked out spot was
judged by the client (ground, obstacles), as with buildings: check protected places, other fields and buildings yourself.

## Movement checking

The server moves back a character that goes faster than the player's limits allow ([how](protocol.md#movement-checking)).
The limits and what happens next belong to scripts:

```lua
setPlayerMovementLimits(player, { speed = 800, rise = 1000, fall = 6000, check = "enforce" })  -- only the given fields
local l = getPlayerMovementLimits(player)   -- { speed, rise, fall, check }

addEventHandler("onPlayerMoveViolation", function(kind, amount, allowed, correction)
    -- kind: "speed", "rise", "fall", "place" (not where spawnPlayer put them), "ignored" (did not apply the correction)
    if getPlayerName(source) == "Courier" then cancelEvent() end   -- this move stays
end)
```

- Speeds in cm/s, from 0 to 1 000 000. Walking in the game is about 150–380, sprint about 650. `check`: `"enforce"`,
  `"log"` or `"off"`, but no stricter than `movement_check` in `server.cfg`.
- The limits belong to the resource that set them last; when it is stopped, the defaults come back.
- The event comes every time with a correction (corrections are at least half a second apart), and with logging only, at
  most once a second. With `"ignored"` cancelling changes nothing.
- Do your own teleports through `spawnPlayer`: the server then knows where the player is supposed to be.

## Exports

```lua
-- the "bank" resource has <export function="balance" />
local amount = exports.bank:balance(accountId)   -- the same: exports.bank.balance(id), call("bank", "balance", id)
```

Arguments and results are **copied**. These pass: `nil`, booleans, numbers, strings, players and plain tables of such
values. Functions, tables with a metatable and tables containing themselves are rejected. An error in an export is an error
for the caller. Events and exports can nest up to 16 levels.

## Settings

`get("startMoney")` (or `get("resource.name")`) returns a number, `true`/`false` or a string. The value from `meta.xml` is
overridden by: `setting resource.name value` in `server.cfg`, the `set` command in the console and `set(name, value)` in a
script (your own only). Changes from the console and scripts last until the server is turned off.

## Waiting: async and await

```lua
addCommandHandler("countdown", function(player)
    async(function()
        for i = 3, 1, -1 do
            print(i .. "...")
            sleep(1000)                      -- the server keeps running meanwhile
        end
        if isElement(player) then print("start for " .. getPlayerName(player)) end
    end)
end)
```

- `createPromise()` returns `promise, resolve(...), reject(reason)`; `await(promise)` waits for the result.
- `sleep` and `await` work only inside `async`. After waiting check whether the player is still there (`isElement`).
- A stopped resource is no longer woken. You cannot wait inside a function called through an export.

## JSON and files

- `toJSON(value)` → a string. A table with keys 1..n becomes an array, an empty table `{}`.
- `fromJSON(text)` → a value or `nil, error`. The reader is strict. Limit 4 MB.
- `fileExists(path)`, `fileRead(path)` (the content or `false, reason`), `fileWrite(path, content)`, `fileDelete(path)`.
- Files lie in `data/<resource>/` (`data` in `server.cfg`). A new version of the resource does not touch them; other
  resources do not see them.
- Paths: lower case letters, digits, `_ - . /`, without `..` and names reserved in Windows. Up to 4 MB per file and 64 MB
  per resource.
- `fileWrite` replaces the file in one step. It is not a database: for characters and money use the database below.

## Database

One database for scripts (SQLite in `data/game.db`, `database` in `server.cfg`, or [MariaDB](database.md)), shared by all
resources, so that one transaction can cover e.g. the bank and cash. For a script to work in both, keep to the
[common SQL](database.md#common-sql). Queries go on a separate thread **one after another**; the server does not wait for
them.

```lua
dbMigrate({ "CREATE TABLE bank(owner VARCHAR(64) PRIMARY KEY, money INTEGER NOT NULL CHECK(money >= 0))" })

dbQuery("SELECT money FROM bank WHERE owner = ?", { account }, function(ok, rows, info)
    if ok and rows[1] then setUIData(player, "ui/bank.rml", { money = rows[1].money }) end
end)

async(function()
    -- all or nothing: when any statement fails, none stays
    dbBatchAwait({
        { "UPDATE bank SET money = money - ? WHERE owner = ?", { 10, from } },
        { "UPDATE bank SET money = money + ? WHERE owner = ?", { 10, to } },
    })
end)
```

| Function | Description |
|---|---|
| `dbQuery(sql [, params] [, fn(ok, rows\|error, info)])` | one statement; `info` = `{ changes, lastId }` |
| `dbBatch({ {sql, params}, ... } [, fn])` | one transaction |
| `dbMigrate({ step1, step2, ... } [, fn])` | the resource's tables; step *n* runs once in the database's life. **Add new changes at the end** |
| `dbAwait`, `dbBatchAwait`, `dbMigrateAwait` | inside `async`: return `rows, info`; an error becomes a Lua error |

- **Values from players always through `?` parameters**, never by gluing SQL text together.
- The parameters are a list. When the last ones are `nil`, give their count: `table.pack(a, nil)` or `{ n = 2, a }`.
- A row is a table `{ column = value }`; an empty value (`NULL`) is not in it.
- A query without a callback that failed goes to the log as a script error.
- A stopped resource gets no more replies, but the writes it ordered (also from `onResourceStop`) are carried out.
- **SQL sandbox:** `ATTACH`, `VACUUM INTO`, `PRAGMA`, `BEGIN`/`COMMIT`, the `mdmp_*` tables and virtual tables do not work
  (on MariaDB [like this](database.md#sql-sandbox-on-the-server)). A query longer than 5 s is interrupted; a result can
  have up to 100 000 rows and 16 MB.
- Resources see each other's tables. There are no accounts in this database.

## Items and containers

Items are held by the **server**, in the `mdmp_*` tables of the same database (scripts' SQL does not reach them). An item is
a **stack**: a number (never given twice), type, count and container. Everything changes only through **transactions**: all
the operations happen together with your SQL statements or none does, also when two requests want the same stack at once or
the server is killed in the middle. Transactions go one after another, and each checks within itself what is in the
container.

```lua
defineItem("bread", { stack = 10, weight = 400, stamped = true })  -- at most 10 in a stack, one weighs 400 g
defineItem("waterskinwithwater", { weight = 500, uses = 4 })       -- four portions
createContainer("rp:character:12", { slots = 20, capacity = 30000 })  -- 20 stacks, 30 kg

inventoryTransaction({ { "add", "rp:character:12", "bread", 3 } })

getContainerItems("rp:character:12", function(ok, stacks, info)
    -- stacks = { { id = 7, item = "bread", amount = 3 } }, info = { slots, capacity, weight }
end)

-- a purchase: goods and money in one database transaction
inventoryTransaction(
    { { "move", "shop:1", 41, "rp:character:12", 2 } },
    { { "UPDATE bank SET money = money - ? WHERE owner = ?", { 10, account } } },
    function(ok, done) --[[ done[1] = { item = "bread", amount = 2 } or ok == false and done == "not-enough" ]] end)
```

| Function | Description |
|---|---|
| `defineItem(name [, { stack, weight, uses, stamped }])` | an item type: how many in a stack (1 by default, up to 10⁹), weight of one in grams (0 by default, up to 10⁶), how much **is left in a new one** (`uses`, 0 by default: does not wear out) and whether new ones get a stamp of the moment (`stamped`). Name: 1–48 characters `a-z 0-9 _ . -`. It belongs to the resource that defined it |
| `setItemStamp(number)` / `getItemStamp()` | the stamp that new pieces of `stamped` types get from now on (e.g. the day of the world); it stays until the next change |
| `createContainer(key, { slots, capacity } [, fn(ok, error)])` | a new container or new limits for an existing one: `slots` 1–1000 stacks, `capacity` in grams (0 = no limit). Key: 1–96 ASCII characters without spaces; the contents stay |
| `getContainerItems(key, fn(ok, stacks\|error, info))` | the stacks in the order of their numbers |
| `countItems(item, fn(ok, count\|error))` | how many pieces are in **all** containers together. Questions to the database go one after another, so `countItems` and a `dbQuery` right after it see the same state (that is how [`rp`](gamemode.md#money) checks its money) |
| `inventoryTransaction(operations [, statements] [, fn(ok, done\|error)])` | 1–64 operations and up to 32 SQL statements (as in `dbBatch`) |

| Operation | Meaning |
|---|---|
| `{ "add", container, item, count [, { uses, stamp }] }` | new pieces (by default with the type's `uses` and the current stamp); they top up stacks with room, the rest are new stacks |
| `{ "remove", container, item, count }` | that many pieces disappear, from any stacks (from the newest) |
| `{ "take", container, number, count }` | that many disappear from a stack that **must be in this container** |
| `{ "move", from, number, to [, count] }` | the whole stack or part of it to another container; a whole moved one keeps its number (unless it was used up entirely topping up others) |
| `{ "spend", container, number, by [, { { item, count }, ... }] }` | **one** piece of the stack loses `by` of its `uses`; when nothing is left, it disappears and what is in the list takes its place (up to 4). The result has `uses` (0 = used up). Without `uses`: `no-uses` |
| `{ "destroy", container }` | removes an empty container (e.g. a pile after the things are picked up); not empty: `not-empty`. The result of this operation is an empty table |

- **`uses` and `stamp`** are numbers of a stack, the same for all its pieces (`getContainerItems` gives them when they are
  not zero). What they mean is said by the script: a tool's durability, portions in a waterskin, the day an apple was
  picked. Only stacks equal in both merge. One piece used from a bigger stack becomes a separate stack. A stack from before
  `uses` was defined counts as new.
- **A number from a player is checked by the operation:** `take` and `move` work only on a stack of the given container.
  Which container belongs to whom your script knows: never take the key from a player's window.
- Errors: `no-container`, `no-item` (there is no such stack in this container), `not-enough`, `full`, `too-heavy`,
  `unknown-item`, `same-container`, `not-empty`, `no-uses`, `bad-operation`, and from your statements `statement: ...` (e.g.
  `statement: UNIQUE constraint failed: ...`). An error without a callback goes to the log.
- The limits are counted **after all operations** (two things can swap places). A container over its limit (e.g. after the
  limit was lowered) keeps what it has, but nothing can be added to it; taking out is allowed.
- **A thing only once** (a starter kit, a reward): add to the transaction an `INSERT` into a table with a `PRIMARY KEY`. A
  second attempt fails, and the items with it.
- Types live as long as the resource. While a type does not exist, its stacks cannot be added to (`add`), do not merge when
  moved and weigh nothing.
- Statements in a transaction do not see the item tables and cannot end transactions. A statement that changed 0 rows is
  **not** an error: guard it with conditions in the table (`CHECK`, `UNIQUE`). **Careful with money:** an `UPDATE` of a row
  that does not exist changes nothing and succeeds; before `UPDATE balance - ?` add an `INSERT OR IGNORE` of that row in the
  same transaction, or a payout creates coins out of nothing.
- Items are not in the game's memory: the game has an empty inventory, and the window shows what the server sends.

## Accounts, permissions, bans

Accounts are kept by the server's core in a separate file (`accounts` in `server.cfg`) scripts have no access to. Passwords
are there only as Argon2id hashes. Example: the [`login`](../server/resources/login/main.lua) resource, which works beside
any gamemode (`start login` in the console; with `set welcome.requireLogin true` the example gamemode lets players into the
world after logging in).

**The login window** is an ordinary window shown with `auth = true`:

```lua
showUI(player, "ui/login.rml", { auth = true })
```

The `login` and `register` actions of such a window, with the fields `name` and `password`, **do not reach
`onPlayerUIEvent`**: the core handles them. From no window and under no action will a script get a field whose name starts
with `password`. It will get a field with another name, so do not collect passwords under other names. The script sees the
value of the `name` field.

| Event | Arguments | Notes |
|---|---|---|
| `onPlayerAuthRequest` | `"login"`/`"register"`, name | `cancelEvent(reason)` refuses (e.g. registration closed) |
| `onPlayerRegister`, `onPlayerLogin` | name | after registering the player is logged in at once |
| `onPlayerAuthFailed` | action, code, name, reason | codes: `wrong-credentials name-taken bad-name bad-password banned already-logged-in already-signed-in too-many-attempts busy refused unavailable failed` |
| `onPlayerLogout` | name | after `logoutPlayer` (not on leaving the server) |

| Function | Result |
|---|---|
| `getPlayerAccount(p)`, `getAccountPlayer(name)` | the account name / the player, or `false` |
| `logoutPlayer(p)` | |
| `hasPermission(p, "admin.kick")` | whether any group of the account (or `everyone`) has the permission; a guest: always `false` |
| `getPlayerGroups(p)` | the logged in player's groups |
| `addAccountGroup(account, group [, fn])`, `removeAccountGroup(...)` | `fn(ok, groups\|error)`; an online player gets them at once |
| `setGroupPermission(group, permission, true\|false)`, `getGroupPermissions(group)` | `admin.*` covers `admin.kick`; `*` everything |
| `banPlayer(p, minutes, reason [, { address = true }])` | the account, and with `address` also the IP address; 0 minutes = forever |
| `banAccount(account, minutes, reason)`, `unban(account\|address)` | |
| `getBans()` | `{ account, address, reason, author, until_ }`; contains IP addresses |

Every running resource can ban and change groups. Install only resources you trust.

## Other functions

| Function | Result |
|---|---|
| `addCommandHandler(name, fn)`, `removeCommandHandler(name [, fn])` | `fn(player, command, arg1, ...)`; `executeCommand` runs it |
| `setTimer(fn, ms, times, ...)` | an id; `times` 0 = endless, 1 by default; minimum 10 ms |
| `killTimer(id)` | |
| `outputServerLog(text)`, `print(...)` | |
| `getPlayers()` | an array of players |
| `isElement(x)` | whether it is a player still on the server |
| `getPlayerName(p)`, `getPlayerID(p)` | `false` when the player left |
| `getPlayerPosition(p)` | `x, y, z` or `false` when the client has not sent a position; this is the last accepted place |
| `getPlayerRotation(p)` | the character's direction in degrees (like `yaw` in `spawnPlayer`) or `false` |
| `isPlayerReady(p)` | whether they have the current files |
| `kickPlayer(p [, reason])` | |
| `showUI(p, file [, {modal=, data=}])` | `modal` is `true` by default |
| `bindKey`, `unbindKey` | [keys](#keys) |
| `setPlayerMovementLimits`, `getPlayerMovementLimits` | [movement checking](#movement-checking) |
| `setPlayerStat`, `getPlayerStat`, `killPlayer`, `isPlayerDead` | [stats and death](#stats-and-death) |
| `defineItem`, `setItemStamp`, `getItemStamp`, `createContainer`, `getContainerItems`, `countItems`, `inventoryTransaction` | [items](#items-and-containers) |
| `createWorldObject`, `destroyWorldObject`, `createZone`, `destroyZone`, `isPlayerInZone`, `setPlayerDimension`, `getPlayerDimension`, `setWorldTime`, `getWorldTime`, `setWorldSeason`, `getWorldSeason` | [world](#world-objects-zones-dimensions-and-time) |
| `hideUI(p, file)` | |
| `setUIData(p, file, table)` | only for a shown document |
| `getResourceName()` | |

**Not there yet** (later stages of the plan): HTTP requests and the appearance of world objects (there are markers).

## Interface

A resource shows only its own files. A document has the identifier `resource_name:path`.

`data` and `setUIData` are sent as JSON (limit 256 KB). `setUIData` replaces only the given names.

The JSON feeds the window's data model (`data-model="server"`, `{{ field }}`, `data-for`), and clicking an element with
`data-action="x"` (or Enter in a field under `data-submit="x"`, or Esc under `data-cancel="x"`) calls
`onPlayerUIEvent(file, "x", field_values)`. How to write windows and look at them without the game:
[server windows](ui.md).

The server accepts events only from documents it showed to that player itself. Values from a player are always untrusted: a
script must check them. Passwords are collected only by the login window (`auth = true`, see above).

Example: [`server/resources/welcome`](../server/resources/welcome/main.lua).
