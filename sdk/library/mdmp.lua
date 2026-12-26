---@meta
-- The functions and events an MDMP server gives its scripts, for the Lua Language Server (sdk/README.md). Nothing here
-- runs. The whole story of each is in docs/lua.md; test_coverage keeps this file in step with the server.

---A player on the server. Compare with `==`, use as a table key; after they leave, `isElement` says false.
---@class mdmp.Player: userdata
---In an event of a player: that player.
---@type mdmp.Player
source = nil

---@alias mdmp.Event
---| "onResourceStart"          # (name) only for the resource itself
---| "onResourceStop"           # (name) only for the resource itself
---| "onSettingChange"          # (name, old, new) only for the resource itself
---| "onPlayerConnect"          # (nick, address, clientVersion, gameHash) before they come in; cancelEvent(why) keeps them out
---| "onPlayerJoin"             # () their files may still be downloading
---| "onPlayerReady"            # () in every resource, once they have its files
---| "onPlayerSpawn"            # (map) in the world where the latest spawnPlayer said
---| "onPlayerQuit"             # (reason) the player still exists
---| "onPlayerUIEvent"          # (file, action, values) only the resource that showed the window
---| "onPlayerWasted"           # (reason) the character died
---| "onPlayerMoveViolation"    # (kind, moved, allowed, corrects) cancelEvent() lets the movement stand
---| "onPlayerInteract"         # (object) used an object of this resource, and was allowed to
---| "onPlayerUseResource"      # (layer, x, y, z) asks for a tree, plant or stone of this resource's kinds, near it
---| "onPlayerEnterZone"        # (zone) came into a zone of this resource
---| "onPlayerLeaveZone"        # (zone) went out of a zone of this resource
---| "onPlayerPlace"            # (row, x, y, z, yaw[, across, along]) placed with the game's ghost what setPlayerPlacing asked for
---| "onPlayerUseField"         # (field, square) asks to work on a square (from 1) of this resource's field, near it
---| "onPlayerPlaceCancel"      # (row) gave that placing up
---| "onNpcArrive"              # () source: the figure (createNpc) that walked to the place it was sent to; only its resource hears
---| "onPlayerSwing"            # (hits, blow, heldMs, ranged, power, speed) a blow of the weapon this resource gave it landed, or its arrow hit: { { player, distance, blocked }, ... }, nearest first; blow: mdmp.Blow; heldMs: how long it was wound up; ranged: an arrow's hit (distance: how far it flew), power: how far the bow was drawn 0..1, speed: the arrow's cm/s
---| "onPlayerShoot"            # (power) a bow of this resource's is let go: cancelEvent() = no arrow (the player has none)
---| "onPlayerAuthRequest"      # ("login"|"register", account) cancelEvent(why) refuses
---| "onPlayerRegister"         # (account)
---| "onPlayerLogin"            # (account)
---| "onPlayerAuthFailed"       # (action, code, account, reason)
---| "onPlayerLogout"           # (account)

-- ---- events and commands ----

---Adds a listener. Your own events have to be declared with addEvent first; several listeners run in the order added.
---@param name mdmp.Event|string
---@param handler fun(...: any)
---@return boolean
function addEventHandler(name, handler) end

---Removes this resource's listeners of that name, or only those of `handler`.
---@param name mdmp.Event|string
---@param handler? fun(...: any)
---@return boolean removed
function removeEventHandler(name, handler) end

---Declares an event of your own, which any resource may then listen to and trigger.
---@param name string letters, digits and _ : . -
---@return boolean
function addEvent(name) end

---@param name string declared with addEvent
---@param player mdmp.Player|nil becomes `source` in the listeners
---@param ... any copied to every listener
---@return boolean notCancelled
---@return string? reason when a listener cancelled it
function triggerEvent(name, player, ...) end

---Cancels the event being handled, where that means something (a join, a login, your own events, a move violation).
---@param reason? string
---@return boolean cancelled false when this event cannot be cancelled
function cancelEvent(reason) end

---@return boolean
function wasEventCancelled() end

---@return string
function getCancelReason() end

---A command is run by executeCommand (the gamemode's chat calls it for lines starting with "/").
---@param name string
---@param handler fun(player: mdmp.Player, command: string, ...: string)
---@return boolean
function addCommandHandler(name, handler) end

---@param name string
---@param handler? function
---@return boolean removed
function removeCommandHandler(name, handler) end

---Runs a command as if the player had typed it.
---@param player mdmp.Player
---@param line string "/kick 2 because" (the slash is not needed), at most 256 words
---@return boolean ran false when there is no such command
function executeCommand(player, line) end

-- ---- timers and output ----

---@param handler fun(...: any)
---@param milliseconds integer 10 ms to 24 h
---@param times? integer 1 by default; 0 for ever
---@param ... any given to the handler
---@return integer id
function setTimer(handler, milliseconds, times, ...) end

---@param id integer
---@return boolean
function killTimer(id) end

---@param text any
function outputServerLog(text) end

---Into the server's log, with tabs between the values.
---@param ... any
function print(...) end

-- ---- the way into the world and the game's features ----

---Puts the player's character in the world there; onPlayerSpawn comes once their game says it is there.
---@param player mdmp.Player
---@param place? { x?: number, y?: number, z?: number, yaw?: number, map?: "valley"|"oxbow"|"backwood" } x, y, z together or not at all; without them: where a new game starts
---@return boolean
function spawnPlayer(player, place) end

---@param player mdmp.Player
---@return boolean
function isPlayerSpawned(player) end

---@return "valley"|"oxbow"|"backwood" map of server.cfg
function getServerMap() end

---@alias mdmp.Feature "hud"|"sprint"|"inventory"|"interaction"|"building"|"combat"|"pause"|"npcs"|"animals"|"uierrors"
---@alias mdmp.Activity "swing"|"craft"|"cook"|"campfire"|"stove"|"forge"|"anvil"|"tailor"|"loom"|"spin"|"thresh"|"quern"|"carpenter"|"wicker"|"pottery"|"brew"|"herbs"|"well"|"lumberjack"|"sit_ground"|"sit"|"sleep"|"hurt"|"emote_thanks"|"emote_goodjob"|"emote_bravo"|"emote_lovely"|"emote_love"|"emote_sorry"|"emote_hello"|"emote_goodbye"|"emote_help"|"emote_here"|"emote_follow"|"emote_protect"|"emote_stay"|"emote_aside"|"emote_attack"|"emote_fight"|"emote_yes"|"emote_no"|"emote_hurt"|"emote_hungry"|"emote_thirsty"|"emote_rock"|"emote_paper"|"emote_scissors"|"emote_damn"|"emote_party"|"emote_partyhard"|"emote_chicken"|"emote_peekaboo"
---@alias mdmp.Creature "doe"|"buck"|"boar"|"hare"|"wolf"|"horse"

---Turns a feature of the game on for a player, or takes that back. All are off until turned on; a feature is on while
---any resource keeps it on. These happen in the player's game, so they do not stop a cheat.
---@param player mdmp.Player
---@param name mdmp.Feature
---@param on boolean
---@return boolean
function setPlayerFeature(player, name, on) end

---@param player mdmp.Player
---@return mdmp.Feature[]|false
function getPlayerFeatures(player) end

-- ---- players ----

---@return mdmp.Player[]
function getPlayers() end

---@param value any
---@return boolean isThere a player who is still on the server
function isElement(value) end

---@param player mdmp.Player
---@return string|false
function getPlayerName(player) end

---@param player mdmp.Player
---@return integer|false id the short number others see
function getPlayerID(player) end

---The latest place the server accepted.
---@param player mdmp.Player
---@return number|false x
---@return number y
---@return number z
function getPlayerPosition(player) end

---The velocity the server last accepted, cm/s.
---@param player mdmp.Player
---@return number|false vx
---@return number vy
---@return number vz
function getPlayerVelocity(player) end

---@param player mdmp.Player
---@return number|false yaw in degrees, as spawnPlayer takes it
function getPlayerRotation(player) end

---@param player mdmp.Player
---@return boolean hasFiles
function isPlayerReady(player) end

---@param player mdmp.Player
---@param reason? string shown to them
---@return boolean
function kickPlayer(player, reason) end

-- ---- the interface (RmlUi windows, docs/ui.md) ----

---Shows one of this resource's <file> documents. With auth = true its "login" and "register" go to the accounts, and
---no field whose name starts with "password" ever reaches a script.
---@param player mdmp.Player
---@param file string e.g. "ui/bank.rml"
---@param options? { modal?: boolean, data?: table, auth?: boolean } modal is true by default
---@return boolean
function showUI(player, file, options) end

---@param player mdmp.Player
---@param file string
---@return boolean
function hideUI(player, file) end

---Replaces the given names of the window's data; the others stay. At most 256 KB as JSON.
---@param player mdmp.Player
---@param file string a window this resource has shown them
---@param data table
---@return boolean
function setUIData(player, file, data) end

---The client tells about a key only while a resource has it bound. While a window takes typing, only F keys are heard.
---@param player mdmp.Player
---@param key string "a".."z", "0".."9", "f1".."f12" (not f10), "enter", "tab", "space", ... (docs/lua.md)
---@param state "down"|"up"|"both"
---@param handler fun(player: mdmp.Player, key: string, state: "down"|"up", ...: any)
---@param ... any given to the handler
---@return boolean
function bindKey(player, key, state, handler, ...) end

---@param player mdmp.Player
---@param key string
---@param state? "down"|"up"|"both"
---@param handler? function
---@return boolean hadSuchABind
function unbindKey(player, key, state, handler) end

-- ---- movement ----

---Speeds in cm a second, 0 to 1000000; what is not named stays. "enforce" is never stricter than server.cfg allows.
---@param player mdmp.Player
---@param limits { speed?: number, rise?: number, fall?: number, check?: "enforce"|"log"|"off" }
---@return boolean
function setPlayerMovementLimits(player, limits) end

---@param player mdmp.Player
---@return { speed: number, rise: number, fall: number, check: "enforce"|"log"|"off" }|false
function getPlayerMovementLimits(player) end

-- ---- stats and life: the server keeps them until the player leaves ----

---@param player mdmp.Player
---@param name string 1 to 32 of a-z 0-9 _
---@param value number kept from 0 to max
---@param max? number the one before, or 100
---@return boolean
function setPlayerStat(player, name, value, max) end

---@param player mdmp.Player
---@param name string
---@return number|false value
---@return number max
function getPlayerStat(player, name) end

---The character dies (onPlayerWasted); spawnPlayer brings it back.
---@param player mdmp.Player
---@param reason? string
---@return boolean
function killPlayer(player, reason) end

---@param player mdmp.Player
---@return boolean
function isPlayerDead(player) end

---Holds the character where it stands (it may look about, but not walk or jump) while any resource keeps it so; this
---resource's hold goes with it. It is what the player's game does: check yourself what depends on it.
---@param player mdmp.Player
---@param frozen boolean
---@param swing? boolean it swings the tool in its hand meanwhile, as in the game
---@return boolean
function setPlayerFrozen(player, frozen, swing) end

---@param player mdmp.Player
---@return boolean
function isPlayerFrozen(player) end

-- ---- fighting ----

---@class mdmp.Weapon
---@field reach? number cm from the attacker's middle to the edge of the one hit, up to 500
---@field angle? number the arc it sweeps in front, degrees 1 to 360
---@field cooldown number the least between two swings, ms 200 to 10000
---@field targets? integer the most one swing hits, the nearest first, 1 (default) to 8
---@field windup? number the least wind-up: a blow let go sooner goes when it is over, ms 0 (default) to 3000
---@field strike? number from the blow going until it lands (and what it reaches is judged), ms 0 (default) to 1000
---@field ranged? number a bow: the speed of its arrow at a full draw, cm/s; then `draw` and `cooldown` are needed, `reach`, `angle` and `strike` mean nothing
---@field draw? number a bow: the draw that is a full one, ms 100 to 10000 (`windup`: the least draw; a shot let go sooner is not loosed)

---@alias mdmp.Blow "right"|"left"|"overhead"|"thrust"

---The player fights with what is in its hand, in four directions: the left mouse button held winds a blow up in the
---direction the mouse goes meanwhile (right, left, up: overhead, down: thrust), let go it swings; the right one holds
---the weapon up to block on the side the mouse went (a block on the left keeps off a blow from the right, an overhead
---block an overhead blow, a low one a thrust). The server finds whom a blow reaches, where the attacker saw them, and
---this resource hears onPlayerSwing(hits, blow, heldMs). What a hit takes is the script's. It goes when this resource
---stops.
---@param player mdmp.Player
---@param weapon mdmp.Weapon|false
---@return boolean
function setPlayerWeapon(player, weapon) end

---@param player mdmp.Player
---@return mdmp.Weapon|false
function getPlayerWeapon(player) end

---Whether the player holds its weapon up to block now, and on which side.
---@param player mdmp.Player
---@return boolean
---@return mdmp.Blow? side
function isPlayerGuarding(player) end

---A wind-up, or a blow let go that has not landed yet, ends without a hit (a blow taken broke it, say); everyone near
---sees it stop. false: the player was doing neither.
---@param player mdmp.Player
---@return boolean
function stopPlayerSwing(player) end

---The player's own character shows it was hit: the game's flinch, or the blow taken on its weapon. Only a picture.
---@param player mdmp.Player
---@param blocked? boolean
---@param amount? number
---@return boolean
function showPlayerHurt(player, blocked, amount) end

-- ---- how the others see a player ----

---@class mdmp.Appearance
---@field body? "male"|"female"
---@field head? integer|false a module of the game's villagers, 0 to 63
---@field torso? integer|false
---@field legs? integer|false
---@field feet? integer|false
---@field hat? integer|false
---@field neck? integer|false
---@field hair? integer|false
---@field creator? mdmp.Creator the face of the game's character creator, in place of head and hair

---A face and body of the game's character creator: whole numbers from 0 (age from 18 to 100; the intensities and
---their like in tenths, 0 to 10; scarsFlipped 0 or 1). A number left out is 0, the age 18.
---@class mdmp.Creator
---@field body? "male"|"female"
---@field age? integer
---@field skinColor? integer
---@field skinType? integer
---@field face? integer
---@field eyes? integer
---@field nose? integer
---@field mouth? integer
---@field ears? integer
---@field iris? integer
---@field secondIris? integer
---@field eyebrows? integer
---@field eyebrowsColor? integer
---@field hair? integer
---@field hairColor? integer
---@field beard? integer
---@field beardColor? integer
---@field scars? integer
---@field scarsIntensity? integer
---@field scarsFlipped? integer
---@field moles? integer
---@field molesIntensity? integer
---@field freckles? integer
---@field frecklesIntensity? integer
---@field eyeMakeup? integer
---@field eyeMakeupColor? integer
---@field eyeMakeupIntensity? integer
---@field lipsMakeup? integer
---@field lipsMakeupColor? integer
---@field lipsMakeupIntensity? integer
---@field voice? integer

---@param player mdmp.Player
---@param look mdmp.Appearance|false false: their game shows its usual look
---@return boolean
function setPlayerAppearance(player, look) end

---The game's character creator's preview on the player's screen, behind the server's windows; false takes it away.
---It goes with the resource that shows it.
---@param player mdmp.Player
---@param creator mdmp.Creator|false
---@param camera? "body"|"head"|"hair"|"eyes"|"nose"|"mouth"|"ears"
---@return boolean
function setPlayerCreator(player, creator, camera) end

---@param player mdmp.Player
---@return mdmp.Appearance|false
function getPlayerAppearance(player) end

---@param player mdmp.Player
---@param text string|false at most 64 bytes
---@param options? { color?: string, range?: number } color "#rrggbb"; range 0 to 10000 cm, 1500 by default
---@return boolean
function setPlayerNametag(player, text, options) end

---@param player mdmp.Player
---@return string|false text
---@return string color
---@return number range
function getPlayerNametag(player) end

---Only a picture in the others' eyes: it is in no container and does nothing.
---@param player mdmp.Player
---@param gameItem string|false a row of the game's DT_ListOfItems, e.g. "StoneAxe"
---@return boolean
function setPlayerHeldItem(player, gameItem) end

---@param player mdmp.Player
---@return string|false
function getPlayerHeldItem(player) end

---Only a picture, as the held item is: what the character carries on its shoulder (a log), seen with the arm that holds it.
---Whether, how many and what it does to the hands and the legs is the script's rule.
---@param player mdmp.Player
---@param gameItem string|false a row of the game's DT_ListOfItems, e.g. "log"; false: nothing
---@param count? integer 1 (default 1)
---@return boolean
function setPlayerCarry(player, gameItem, count) end

---@param player mdmp.Player
---@return string|false item
---@return integer? count
function getPlayerCarry(player) end

---Only a picture: what the others see the character doing, one of the game's own animations by a key of the platform's
---list (docs/gamemode.md, "Czynności widziane przez innych"). A looping one lasts until it is changed or false; one that
---plays once plays when it is set.
---@param player mdmp.Player
---@param key mdmp.Activity|false
---@return boolean
function setPlayerActivity(player, key) end

---@param player mdmp.Player
---@return mdmp.Activity|false
function getPlayerActivity(player) end

---Only a picture: models of the server's own worn over the body (clothes, armour), seen by the player and everyone who
---sees them, drawn in this order. Each is a .glb <file> of this resource made in Blender on the template of the
---character's skeleton (docs/clothes.md). They come off when this resource stops.
---@param player mdmp.Player
---@param files string[]|false up to 4 file names of this resource, e.g. { "models/kirys.glb" }; false or {}: nothing
---@return boolean
function setPlayerClothing(player, files) end

---@param player mdmp.Player
---@return string[]|false paths "resource/file.glb" (empty when nothing is worn); false when the player left
function getPlayerClothing(player) end

---Only a picture: the character is dressed in the game's own clothes, as the game dresses its own character: each a row
---of the game's table of items, put on the place of the body the game wears it on (feet, legs, chest, hands, hood,
---head), the body bare where nothing is. In place of the clothes of setPlayerAppearance (the head stays theirs).
---@param player mdmp.Player
---@param items string[]|false up to 6 names of the game's items, e.g. { "Shirt_A", "Pants", "SimpleShoes" }; {}: bare;
---false: the clothes of setPlayerAppearance again
---@return boolean
function setPlayerOutfit(player, items) end

---@param player mdmp.Player
---@return string[]|false items the game's clothes (empty: bare); false when not dressed so, or the player left
function getPlayerOutfit(player) end

-- ---- figures the server moves (NPCs): seen as players, with no game behind them ----

---A figure that stands in the world: the players see it as a player with that name. Use it like a player in
---setPlayerAppearance, setPlayerNametag, setPlayerHeldItem, setPlayerCarry, setPlayerActivity, setPlayerClothing,
---getPlayerPosition and
---getPlayerName; it is
---not in getPlayers() and hears nothing. It goes when this resource stops. At most 200.
---@param name string 1 to 24 characters; not the name of a player or another figure
---@param x number
---@param y number
---@param z number
---@param yaw? number
---@param dimension? integer
---@return mdmp.Player|false npc
---@return string? why
function createNpc(name, x, y, z, yaw, dimension) end

---@param npc mdmp.Player
---@return boolean
function destroyNpc(npc) end

---@param element mdmp.Player
---@return boolean
function isNpc(element) end

---@return mdmp.Player[]
function getNpcs() end

---It walks in a straight line and stands where it ends (onNpcArrive). With the ground of the map (getGroundZ) only x and y
---count and it stands on the ground; without it the height is the one given, so cut a long way into short ones.
---@param npc mdmp.Player
---@param x number
---@param y number
---@param z number
---@param speed? number units of the game a second, 140 (default) walks, 400 runs; at most 1000
---@return boolean
function walkNpc(npc, x, y, z, speed) end

---The figure finds its own way over the ground of the map (findPath) and walks it, standing on the ground all along; onNpcArrive
---comes when it is there. Needs the ground of the map.
---@param npc mdmp.Player
---@param x number
---@param y number
---@param speed? number units of the game a second, 140 (default) walks; at most 1000
---@return boolean ok
---@return string? why
function walkNpcTo(npc, x, y, speed) end

---The height of the ground there, or false when the server has no ground of this map (<data>/terrain/<map>.bin) or the place is
---off the map. A standing character is 110 above it.
---@param x number
---@param y number
---@return number|false
function getGroundZ(x, y) end

---@class mdmp.TerrainPiece
---@field file string a client file (.glb, no skeleton) of the terrain's resource, e.g. "terrain/c_0_0.glb"
---@field solid? boolean with collision (water: not)

---The map's own terrain, made by the map editor (docs/mapy.md): its pieces stand in every player's world where they are.
---hideGame: the game's own world goes out of sight and out of reach (a new map). A resource of client files alone is started
---when it is not running. The server's ground becomes data/terrain/<resource>.bin (getGroundZ, isWalkable, findPath).
---setMapTerrain(false): the game's world again (from the next time a player's world is loaded) and the game's map's ground.
---It goes when the resource that set it stops, or the one with its pieces.
---@param resource string|false
---@param pieces? mdmp.TerrainPiece[] at most 2048
---@param hideGame? boolean
---@return boolean ok
---@return string? why
function setMapTerrain(resource, pieces, hideGame) end

---editTerrain(stroke): one brush stroke on the map's own terrain (setMapTerrain), for every player, with the server's
---ground. Raise by `amount` cm in the middle (negative lowers), or flatten towards the height `amount`; radius 1..50 m.
---`paint` gives the circle one of the game's grounds, `cover` the whole terrain: BirchGrass, BirchForest, MapleGrass,
---MapleForest, PineGrass, PineForest, Mud, Soil, PlowedSand, Sand, Snow_A, Snow_B.
---@param stroke { op: "raise"|"flatten"|"paint"|"cover", x: number?, y: number?, radius: number?, amount: number?, ground: string? }
---@return boolean done
---@return string? why
function editTerrain(stroke) end

---setTerrainEdits(strokes): these strokes, in order, instead of all before; {} leaves the terrain as its pieces are.
---@param strokes { op: "raise"|"flatten"|"paint"|"cover", x: number?, y: number?, radius: number?, amount: number?, ground: string? }[]
---@return boolean done
---@return string? why
function setTerrainEdits(strokes) end

---Whether a person can stand there: ground, not steep, nothing built or grown on it. False also without the ground of the map.
---@param x number
---@param y number
---@return boolean
function isWalkable(x, y) end

---The places to walk through from one place to another (the goal last, z is the ground's height), found over the ground of the
---map; roads are preferred. A place that cannot be stood on is moved to the nearest one that can (within 15 m).
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@return table[]|false path { {x=, y=, z=}, ... }
---@return string? why
function findPath(x1, y1, x2, y2) end

---At once, standing.
---@param npc mdmp.Player
---@param x number
---@param y number
---@param z number
---@param yaw? number
---@return boolean
function setNpcPosition(npc, x, y, z, yaw) end

---@param npc mdmp.Player
---@return boolean
function stopNpc(npc) end

---Everyone sees the figure as one of the game's animals, walking, trotting or running as fast as it moves; dead, it
---lies on its side. Swings of weapons (onPlayerSwing) reach it while it lives. false: a figure as before.
---@param npc mdmp.Player
---@param key mdmp.Creature|false
---@param dead? boolean
---@return boolean
function setNpcCreature(npc, key, dead) end

---@param npc mdmp.Player
---@return mdmp.Creature|false key
---@return boolean dead
function getNpcCreature(npc) end

---The player sits on that figure, an animal that can be ridden ("horse"), alive and with no rider, and everyone sees
---it so. The animal goes where its rider goes, at the rider's pace; the rider moves as before (a gamemode that lets a
---horse go faster than a man sets the movement limits). A rider is taken off by dismountPlayer, by death, by entering
---the world again, by leaving, and when the animal goes. Only a picture: who may ride what is the script's.
---@param player mdmp.Player
---@param npc mdmp.Player
---@return boolean
---@return string? why
function mountPlayer(player, npc) end

---@param player mdmp.Player
---@return boolean false when it sat on none
function dismountPlayer(player) end

---@param player mdmp.Player
---@return mdmp.Player|false npc the figure it sits on
function getPlayerMount(player) end

---@param npc mdmp.Player
---@return mdmp.Player|false player who sits on it
function getNpcRider(npc) end

-- ---- the world: places, zones, dimensions and time; what a resource put there goes with it ----

---@param x number
---@param y number
---@param z number
---@param options? { label?: string, prompt?: string, useRange?: number, showRange?: number, dimension?: integer, fallback?: boolean } fallback: used only when no other place is in reach
---@return integer|false id
function createWorldObject(x, y, z, options) end

---@param id integer
---@return boolean
function destroyWorldObject(id) end

---@param x number
---@param y number
---@param z number
---@param radius number
---@param options? { dimension?: integer } without one: in every dimension
---@return integer|false id
function createZone(x, y, z, radius, options) end

---@param id integer
---@return boolean
function destroyZone(id) end

---The calendar of everybody's world; false gives the players' games theirs back. It goes with this resource.
---@param season "spring"|"summer"|"autumn"|"winter"|false
---@param weather? integer one of the season's day presets in the game, 0 (a clear sky) by default
---@param day? integer of the season, from 1
---@param year? integer from 1
---@return boolean
function setWorldSeason(season, weather, day, year) end

---@return "spring"|"summer"|"autumn"|"winter"|false season false while no script has set it
---@return integer? weather
---@return integer? day of the season
---@return integer? year
function getWorldSeason() end

---The layers of the game's trees, plants and stones the players may use, in place of this resource's before. Their
---asking comes as onPlayerUseResource; the platform checks that they are near, not what stands there.
---@param kinds table<string, { prompt: string, reach?: integer }> layer -> what the prompt says, reach in cm (300)
---@return boolean ok false: too many all together
function setResourceKinds(kinds) end

---Takes that tree, plant or stone out of every player's world, or puts it back (only what this resource took).
---@param layer string the game's class of the layer
---@param x number
---@param y number
---@param taken? boolean true by default
---@param fell? boolean a tree taken now falls before those who see it
---@return boolean
function setResourceTaken(layer, x, y, taken, fell) end

---One of the game's buildings in every player's world, with what is built of it; it goes with this resource.
---@param row string a row of the game's table of buildings ("House1")
---@param x number
---@param y number
---@param z number
---@param yaw number degrees
---@param built? integer bit 0 the skeleton, bit 1 + s the module in socket s; 0: only the foundation
---@return integer|false id false: too many on the server
function createBuilding(row, x, y, z, yaw, built) end

---What is built of this resource's building now.
---@param id integer
---@param built integer
---@return boolean ok
function setBuildingBuilt(id, built) end

---Only this resource's.
---@param id integer
---@return boolean
function destroyBuilding(id) end

---One of the game's pieces of furniture in every player's world, as it is when built; it goes with this resource.
---@param row string a row of the game's table of furniture ("SimpleChest")
---@param x number
---@param y number
---@param z number
---@param yaw number degrees
---@return integer|false id false: too many on the server
function createFurniture(row, x, y, z, yaw) end

---Only this resource's.
---@param id integer
---@return boolean
function destroyFurniture(id) end

---One of the game's fields in every player's world, along the world's axes: squares of 2 x 2 m, all unploughed. It
---goes with this resource.
---@param x number the corner with the least x ...
---@param y number ... and y
---@param z number the ground there
---@param across integer squares along x, 2 to 16
---@param along integer squares along y, 2 to 16
---@return integer|false id false: too many on the server
function createField(x, y, z, across, along) end

---What is in a square of this resource's field now.
---@param id integer
---@param square integer from 1: i * along + j + 1, i along x and j along y
---@param state "uncleared"|"unploughed"|"fertilized"|"ploughed"|"growing"|"ready"
---@param seed? integer the game's ESeeds, 0 none
---@param stage? integer the plants' EPlantStage, 0 none
---@return boolean ok false: not this resource's field, or it has no such square
function setFieldSquare(id, square, state, seed, stage) end

---Only this resource's.
---@param id integer
---@return boolean
function destroyField(id) end

---What the players' interaction key says on a square in each state; a state without a prompt cannot be asked for. Asked
---for on a square, this resource hears onPlayerUseField(field, square). One set serves all fields (the latest
---resource's); it goes when the resource stops.
---@param prompts { uncleared?: string, unploughed?: string, fertilized?: string, ploughed?: string, growing?: string, ready?: string }|false
function setFieldPrompts(prompts) end

---The player places a building of that row with the game's own ghost, with `furniture` a piece of furniture with the
---game's furniture ghost, or with `field` (row "Field") marks out a field with the game's field ghost. The answer comes
---once, to this resource: onPlayerPlace(row, x, y, z, yaw) - for a field its corner and onPlayerPlace(row, x, y, z, 0,
---across, along) - or onPlayerPlaceCancel(row) when given up (also by dying or a new spawn). The player's game judges
---the ground, the walls and the world's things; the server only that the place is near the character.
---@param player mdmp.Player
---@param row string|false false: no longer
---@param options? { furniture?: boolean, terrainOnly?: boolean, field?: boolean } terrainOnly: furniture only on the terrain
---@return boolean
function setPlayerPlacing(player, row, options) end

---@param player mdmp.Player
---@param zone integer
---@return boolean
function isPlayerInZone(player, zone) end

---@param player mdmp.Player
---@param dimension integer 0 to 65535
---@return boolean
function setPlayerDimension(player, dimension) end

---@param player mdmp.Player
---@return integer|false
function getPlayerDimension(player) end

---@param hour integer 0 to 23
---@param minute integer 0 to 59
---@param minutesPerDay? number real minutes a whole day takes; 0: time stands; left out: as before
---@return boolean
function setWorldTime(hour, minute, minutesPerDay) end

---@return integer|false hour false while no script has set the time
---@return integer minute
---@return number minutesPerDay
function getWorldTime() end

-- ---- resources and settings ----

---@return string
function getResourceName() end

---Calls a function another resource exports; arguments and results are copied.
---@param resource string
---@param name string
---@param ... any
---@return any ...
function call(resource, name, ...) end

---exports.name:function(...) is the same as call("name", "function", ...).
---@type table<string, table<string, fun(...: any): ...>>
exports = nil

---@param name string a setting of this resource, or "resource.setting"
---@return number|boolean|string|nil
function get(name) end

---Changes a setting of this resource until the server stops.
---@param name string
---@param value string|number|boolean
---@return boolean ok
---@return string? why
function set(name, value) end

-- ---- waiting ----

---@class mdmp.Promise

---Runs `body` so that it may wait (sleep, await, dbAwait) without stopping the server.
---@param body fun(...: any)
---@param ... any
function async(body, ...) end

---@return mdmp.Promise promise
---@return fun(...: any): boolean resolve
---@return fun(why: any): boolean reject
function createPromise() end

---Only inside async().
---@param promise mdmp.Promise
---@return any ...
function await(promise) end

---Only inside async().
---@param milliseconds integer
function sleep(milliseconds) end

-- ---- JSON and files (data/<resource>/) ----

---@param value any
---@return string
function toJSON(value) end

---@param text string
---@return any value nil when the text is not JSON
---@return string? why
function fromJSON(text) end

---@param path string lower case, relative, without ".."
---@return boolean
function fileExists(path) end

---@param path string
---@return string|false content
---@return string? why
function fileRead(path) end

---Replaces the file in one step.
---@param path string
---@param content string at most 4 MB; 64 MB for a resource
---@return boolean ok
---@return string? why
function fileWrite(path, content) end

---@param path string
---@return boolean
function fileDelete(path) end

-- ---- the database of the scripts: SQLite, or MariaDB (docs/database.md); values only through ? ----

---@alias mdmp.Row table<string, string|integer|number>
---@class mdmp.QueryInfo
---@field changes integer
---@field lastId integer

---@param sql string one statement
---@param parameters? any[] with n = count when the last ones are nil
---@param callback? fun(ok: boolean, rows: mdmp.Row[]|string, info?: mdmp.QueryInfo)
---@return boolean
function dbQuery(sql, parameters, callback) end

---All of the statements, or none.
---@param statements { [1]: string, [2]?: any[] }[]
---@param callback? fun(ok: boolean, result: mdmp.Row[]|string, info?: mdmp.QueryInfo)
---@return boolean
function dbBatch(statements, callback) end

---The resource's own tables: step n runs once in the database's life. Add new steps at the end.
---@param steps string[]
---@param callback? fun(ok: boolean, result: mdmp.Row[]|string, info?: mdmp.QueryInfo)
---@return boolean
function dbMigrate(steps, callback) end

---Inside async(): waits for the answer; a failure becomes an error.
---@param sql string
---@param parameters? any[]
---@return mdmp.Row[] rows
---@return mdmp.QueryInfo info
function dbAwait(sql, parameters) end

---@param statements { [1]: string, [2]?: any[] }[]
---@return mdmp.Row[] rows
---@return mdmp.QueryInfo info
function dbBatchAwait(statements) end

---@param steps string[]
---@return mdmp.Row[] rows
---@return mdmp.QueryInfo info
function dbMigrateAwait(steps) end

-- ---- items and containers: kept by the server, changed only by transactions ----

---@param name string 1 to 48 of a-z 0-9 _ . -
---@param options? { stack?: integer, weight?: integer, uses?: integer, stamped?: boolean } the most in one stack (1), grams of one (0), what a new one has left (0: not used up), whether new ones get the stamp of the moment
---@return boolean
function defineItem(name, options) end

---What new items of stamped types get from now on, such as the world's day (kept until set again).
---@param stamp integer from 0
---@return boolean
function setItemStamp(stamp) end

---@return integer
function getItemStamp() end

---A new container, or new limits for one that exists.
---@param key string 1 to 96 characters without spaces
---@param limits { slots: integer, capacity?: integer } 1 to 1000 stacks; capacity in grams, 0 = no limit
---@param callback? fun(ok: boolean, why?: string)
---@return boolean
function createContainer(key, limits, callback) end

---@class mdmp.Stack
---@field id integer never given a second time
---@field item string
---@field amount integer
---@field uses? integer what is left of each of them (nil: not used up)
---@field stamp? integer set when they were made (nil: none)

---@param key string
---@param callback fun(ok: boolean, stacks: mdmp.Stack[]|string, info?: { slots: integer, capacity: integer, weight: integer })
---@return boolean
function getContainerItems(key, callback) end

---How many there are in all containers together.
---@param item string
---@param callback fun(ok: boolean, amount: integer|string)
---@return boolean
function countItems(item, callback) end

---All of the operations and statements, or none. Operations:
---{"add", container, item, amount, { uses?, stamp? }?}, {"remove", container, item, amount},
---{"take", container, id, amount}, {"move", from, id, to, amount?}, {"destroy", container},
---{"spend", container, id, by, { {item, amount}, ... }?}: one item of the stack loses `by` of its uses; with none left
---it is gone and what the list says takes its place
---@param operations any[][] 1 to 64
---@param statements? { [1]: string, [2]?: any[] }[] up to 32, in the same transaction
---@param callback? fun(ok: boolean, done: { item?: string, amount?: integer, uses?: integer }[]|string)
---@return boolean
function inventoryTransaction(operations, statements, callback) end

-- ---- accounts, permissions and bans: scripts never see a password ----

---@param player mdmp.Player
---@return string|false
function getPlayerAccount(player) end

---@param account string
---@return mdmp.Player|false
function getAccountPlayer(account) end

---@param player mdmp.Player
---@return boolean
function logoutPlayer(player) end

---By the groups of their account and "everyone"; a guest never.
---@param player mdmp.Player
---@param permission string e.g. "admin.kick"
---@return boolean
function hasPermission(player, permission) end

---@param player mdmp.Player
---@return string[]
function getPlayerGroups(player) end

---@param account string
---@param group string
---@param callback? fun(ok: boolean, groups: string[]|string)
---@return boolean
function addAccountGroup(account, group, callback) end

---@param account string
---@param group string
---@param callback? fun(ok: boolean, groups: string[]|string)
---@return boolean
function removeAccountGroup(account, group, callback) end

---@param group string
---@param permission string "admin.kick", "admin.*" or "*"
---@param allowed boolean
---@return boolean
function setGroupPermission(group, permission, allowed) end

---@param group string
---@return string[]
function getGroupPermissions(group) end

---@param player mdmp.Player
---@param minutes integer 0: for ever
---@param reason string
---@param options? { address?: boolean } also their IP address
---@return boolean
function banPlayer(player, minutes, reason, options) end

---@param account string
---@param minutes integer
---@param reason string
---@return boolean
function banAccount(account, minutes, reason) end

---@param accountOrAddress string
---@return boolean removed
function unban(accountOrAddress) end

---@return { account?: string, address?: string, reason?: string, author?: string, until_: integer }[]
function getBans() end
