-- The characters of the accounts, and the way into the world. As soon as a player has the files, their game loads the
-- world into a waiting room: a dimension of their own, where nobody sees them and nothing of the world can be reached.
-- There they log in (rp_auth) and choose a character or make one; then it goes where it was last, or where the game
-- starts a new one. While it plays, its place is looked at twice a second and saved every few seconds, when the player
-- leaves and when this resource stops.
local WINDOW = "ui/characters.rml"
local LOOK = "ui/look.rml"

local playing = {}   -- player -> { id, name, map, entered, look, place = { x, y, z, yaw }, stored }
local looking = {}   -- player -> { id, name, look, world = chosen in the world }: whose look the window is about
local lists = {}     -- player -> the account's characters, in the order the window shows them
local busy = {}      -- player -> a new character is being written

addEvent("rp:characterEntered")

dbMigrate({
    [[
    CREATE TABLE rp_characters(
        id INTEGER PRIMARY KEY,
        account VARCHAR(64) NOT NULL,
        name TEXT NOT NULL,
        name_key VARCHAR(128) NOT NULL UNIQUE,
        map TEXT, x REAL, y REAL, z REAL, yaw REAL,
        created INTEGER NOT NULL,
        used INTEGER NOT NULL DEFAULT 0);
    CREATE INDEX rp_characters_account ON rp_characters(account);
    ]],
    -- start places said while the server runs (setStart), instead of the settings
    "CREATE TABLE rp_starts(map VARCHAR(32) PRIMARY KEY, x REAL NOT NULL, y REAL NOT NULL, z REAL NOT NULL, yaw REAL NOT NULL)",
    "ALTER TABLE rp_characters ADD COLUMN look TEXT",   -- as JSON; NULL: the look of a new man
})

local starts = {}    -- map -> { x, y, z, yaw }, from rp_starts

dbQuery("SELECT map, x, y, z, yaw FROM rp_starts", function(ok, rows)
    if not ok then return print("cannot read the start places: " .. rows) end
    for _, row in ipairs(rows) do starts[row.map] = { x = row.x, y = row.y, z = row.z, yaw = row.yaw } end
end)

-- ---- names ----
-- Each part of a name: 2 to 16 letters, also Polish ones, written with a capital first. Two characters cannot have names
-- that differ only in capitals.
local LOWER = { ["Ą"] = "ą", ["Ć"] = "ć", ["Ę"] = "ę", ["Ł"] = "ł", ["Ń"] = "ń", ["Ó"] = "ó", ["Ś"] = "ś", ["Ź"] = "ź", ["Ż"] = "ż" }
local UPPER = {}
for upper, lower in pairs(LOWER) do UPPER[lower] = upper end

local function lowerLetter(letter) return LOWER[letter] or letter:lower() end
local function upperLetter(letter) return UPPER[letter] or letter:upper() end
local function isLetter(letter) return letter:match("^[A-Za-z]$") ~= nil or LOWER[letter] ~= nil or UPPER[letter] ~= nil end

local function namePart(text)
    if type(text) ~= "string" or #text > 64 or not utf8.len(text) then return nil end
    text = text:match("^%s*(.-)%s*$")
    local letters = {}
    for _, code in utf8.codes(text) do
        local letter = utf8.char(code)
        if not isLetter(letter) or #letters == 16 then return nil end
        letters[#letters + 1] = #letters == 0 and upperLetter(letter) or lowerLetter(letter)
    end
    if #letters < 2 then return nil end
    return table.concat(letters)
end

local function keyOf(name)
    local out = {}
    for _, code in utf8.codes(name) do out[#out + 1] = lowerLetter(utf8.char(code)) end
    return table.concat(out)
end

-- ---- how a character looks ----
local function choice(body, part, value)
    for i, option in ipairs(LOOKS[body][part]) do
        if option[1] == value then return i end
    end
end

-- A look as it may be: every part one that its body has (else the body's usual one). Takes whatever the database holds.
local function asLook(wanted)
    if type(wanted) ~= "table" then wanted = {} end
    local body = wanted.body == "female" and "female" or "male"
    local look = { body = body }
    for _, part in ipairs(PART_ORDER) do
        local value = wanted[part]
        if value == nil or not choice(body, part, value) then value = DEFAULT_LOOKS[body][part] end
        look[part] = value
    end
    return look
end

local function readLook(text)
    return asLook(type(text) == "string" and fromJSON(text) or nil)
end

local function wear(player, look)
    setPlayerAppearance(player, look)
end

local function lookData(state)
    local parts = {}
    for _, part in ipairs(PART_ORDER) do
        local options = LOOKS[state.look.body][part]
        -- only what there is a choice of
        if #options > 1 then
            parts[#parts + 1] = { id = part, label = PART_NAMES[part],
                value = options[choice(state.look.body, part, state.look[part])][2] }
        end
    end
    return { name = state.name, body = state.look.body, parts = parts }
end

local function saveLook(state)
    dbQuery("UPDATE rp_characters SET look = ? WHERE id = ?", { toJSON(state.look), state.id }, function(ok, why)
        if not ok then print("cannot save how a character looks: " .. tostring(why)) end
    end)
end

local function openLook(player, id, name, look, world)
    looking[player] = { id = id, name = name, look = look, world = world }
    showUI(player, LOOK, { data = lookData(looking[player]) })
end

-- the window asks for a change: only to what looks.lua offers; in the world the others see it at once
local function changeLook(player, state, action)
    local look = state.look
    local body = action:match("^body_(%a+)$")
    if body and LOOKS[body] then
        if look.body == body then return end
        state.look = asLook(DEFAULT_LOOKS[body])
    elseif action == "random" then
        local next = { body = look.body }
        for _, part in ipairs(PART_ORDER) do
            local options = LOOKS[look.body][part]
            next[part] = options[math.random(#options)][1]
        end
        state.look = next
    else
        local way, part = action:match("^(%a+)_(%a+)$")
        local step = way == "next" and 1 or way == "prev" and -1
        local options = step and LOOKS[look.body][part]
        if not options then return end
        look[part] = options[(choice(look.body, part, look[part]) - 1 + step) % #options + 1][1]
    end
    setUIData(player, LOOK, lookData(state))
    if state.world and playing[player] and playing[player].id == state.id then
        playing[player].look = state.look
        wear(player, state.look)
    end
end

-- ---- the name over the head ----
local function nametag(player, character, color)
    local range = math.max(0, math.min(10000, tonumber(get("nametagRange")) or 1500))
    character.color = color
    setPlayerNametag(player, range > 0 and character.name or false, range > 0 and { color = color, range = range } or nil)
end

-- ---- choosing ----
local function limit()
    return math.max(1, math.min(3, math.tointeger(tonumber(get("maxCharacters"))) or 3))
end

local function showList(player, message)
    local account = getPlayerAccount(player)
    if not account or looking[player] then return end
    dbQuery("SELECT id, name, look, map, x, y, z, yaw FROM rp_characters WHERE account = ? ORDER BY used DESC, id LIMIT 3",
        { account:lower() }, function(ok, rows)
            if not ok then return print("cannot read the characters: " .. rows) end
            -- the answer comes later: the player may be gone, on another account, or playing already
            if not isElement(player) or getPlayerAccount(player) ~= account or playing[player] then return end
            lists[player] = rows
            showUI(player, WINDOW, { data = {
                name1 = rows[1] and rows[1].name or "",
                name2 = rows[2] and rows[2].name or "",
                name3 = rows[3] and rows[3].name or "",
                canCreate = #rows < limit(),
                message = message or "",
            } })
        end)
end

local function say(player, message)
    setUIData(player, WINDOW, { message = message })   -- what was typed stays
end

local function create(player, values)
    if busy[player] or #lists[player] >= limit() then return end
    local first, last = namePart(values.firstname), namePart(values.lastname)
    if not first or not last then return say(player, "Imię i nazwisko: po 2–16 liter.") end
    local name = first .. " " .. last
    local account = getPlayerAccount(player):lower()
    busy[player] = true
    -- the count is checked in the same statement: two quick requests cannot pass the limit
    dbQuery("INSERT INTO rp_characters(account, name, name_key, created) SELECT ?, ?, ?, ? " ..
        "WHERE (SELECT COUNT(*) FROM rp_characters WHERE account = ?) < ?",
        { account, name, keyOf(name), os.time(), account, limit() }, function(ok, result, info)
            busy[player] = nil
            if not isElement(player) or not lists[player] then return end
            if not ok then
                local taken = tostring(result):find("UNIQUE", 1, true)
                if not taken then print("cannot make a character: " .. tostring(result)) end
                return say(player, taken and "Taka postać już istnieje." or "Nie udało się stworzyć postaci.")
            end
            if info.changes ~= 1 then return showList(player, "Więcej postaci się nie zmieści.") end
            -- the new one is to be dressed; the list comes back after
            lists[player] = nil
            hideUI(player, WINDOW)
            openLook(player, info.lastId, name, asLook(nil), false)
        end)
end

-- where new characters and those who come back start on a map: as said with setStart, else the setting
-- (startValley, startOxbow, startBackwood), else nil
local function startOf(map)
    if starts[map] then return starts[map] end
    local x, y, z, yaw = tostring(get("start" .. map:sub(1, 1):upper() .. map:sub(2)) or ""):match(
        "^%s*(%S+)%s+(%S+)%s+(%S+)%s+(%S+)%s*$")
    x, y, z, yaw = tonumber(x), tonumber(y), tonumber(z), tonumber(yaw)
    if x and y and z and yaw then return { x = x, y = y, z = z, yaw = yaw } end
end

-- ---- the waiting room ----
local LOBBY = 60000   -- the dimensions from here up are waiting rooms, one for each player

local function inLobby(player)
    return (getPlayerDimension(player) or 0) >= LOBBY
end

-- where the waiting room is: the setting lobbyValley (lobbyOxbow, lobbyBackwood), else the map's start place
local function lobbyPlace()
    local map = getServerMap()
    local x, y, z, yaw = tostring(get("lobby" .. map:sub(1, 1):upper() .. map:sub(2)) or ""):match(
        "^%s*(%S+)%s+(%S+)%s+(%S+)%s+(%S+)%s*$")
    x, y, z, yaw = tonumber(x), tonumber(y), tonumber(z), tonumber(yaw)
    if x and y and z and yaw then return { x = x, y = y, z = z, yaw = yaw } end
    return startOf(map)
end

local function enterLobby(player)
    setPlayerDimension(player, LOBBY + getPlayerID(player))
    spawnPlayer(player, lobbyPlace())
end

local function play(player, row)
    local map = getServerMap()
    playing[player] = { id = row.id, name = row.name, map = map, look = readLook(row.look) }
    lists[player] = nil
    hideUI(player, WINDOW)
    wear(player, playing[player].look)
    dbQuery("UPDATE rp_characters SET used = ? WHERE id = ?", { os.time(), row.id })
    setPlayerDimension(player, 0)   -- out of the waiting room, before the way there
    if row.map == map and row.x then
        spawnPlayer(player, { x = row.x, y = row.y, z = row.z, yaw = row.yaw })
    else
        spawnPlayer(player, startOf(map))   -- new, or last seen on another map
    end
end

addEventHandler("onPlayerUIEvent", function(file, action, values)
    local state = file == LOOK and looking[source]
    if state then
        if action ~= "done" then return changeLook(source, state, action) end
        looking[source] = nil
        hideUI(source, LOOK)
        saveLook(state)
        if not state.world then showList(source, "Nowa postać: " .. state.name .. ".") end
        return
    end
    if file ~= WINDOW or not lists[source] or playing[source] then return end
    local place = action:match("^pick([1-3])$")
    if place then
        local row = lists[source][tonumber(place)]
        if row then play(source, row) end
    elseif action == "create" then
        create(source, values)
    end
end)

local function entered(player)
    local character = playing[player]
    character.entered = true
    nametag(player, character, character.color)
    triggerEvent("rp:characterEntered", player, character.name)
end

addCommandHandler("wyglad", function(player)
    local character = playing[player]
    if not character or not character.entered or looking[player] then return end
    if isPlayerDead(player) then return end
    openLook(player, character.id, character.name, asLook(character.look), true)
end)

addEventHandler("onPlayerWasted", function()
    local state = looking[source]
    if state and state.world then
        looking[source] = nil
        hideUI(source, LOOK)
        saveLook(state)
    end
end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "/wyglad — jak widzą cię inni")
end)

addEventHandler("onPlayerSpawn", function(map)
    local character = playing[source]
    if not character then return end
    character.map = map
    if not character.entered then entered(source) end
end)

addEventHandler("onPlayerLogin", function() showList(source) end)

-- A character belongs to its account, and nothing takes a character out of the world yet: logging out ends the session.
-- onPlayerQuit then saves it.
addEventHandler("onPlayerLogout", function() kickPlayer(source, "Wylogowano z konta.") end)

-- The player has the files: into the waiting room. Also after this resource was restarted: who is waiting goes on
-- waiting (and gets the list again), who is in the world goes on with the character they played last.
addEventHandler("onPlayerReady", function()
    local player = source
    if playing[player] then return end
    local account = getPlayerAccount(player)
    if inLobby(player) then
        if account then showList(player) end
        return
    end
    if not (account and isPlayerSpawned(player)) then
        enterLobby(player)
        if account then showList(player) end
        return
    end
    dbQuery("SELECT id, name, look FROM rp_characters WHERE account = ? ORDER BY used DESC, id LIMIT 1", { account:lower() },
        function(ok, rows)
            if not ok or not isElement(player) or playing[player] then return end
            if not rows[1] then return showList(player) end
            playing[player] = { id = rows[1].id, name = rows[1].name, map = getServerMap(), look = readLook(rows[1].look) }
            wear(player, playing[player].look)
            entered(player)
        end)
end)

-- ---- where they are ----
local function watchPlace(player, character)
    if not character.entered or not isPlayerSpawned(player) then return end
    local x, y, z = getPlayerPosition(player)
    if x then character.place = { x, y, z, getPlayerRotation(player) or 0 } end
end

local function save(character)
    local place = character.place
    if not place or place == character.stored then return end
    local before = character.stored
    if before and before[1] == place[1] and before[2] == place[2] and before[3] == place[3] and before[4] == place[4] then
        return
    end
    character.stored = place
    dbQuery("UPDATE rp_characters SET map = ?, x = ?, y = ?, z = ?, yaw = ? WHERE id = ?",
        { character.map, place[1], place[2], place[3], place[4], character.id })
end

setTimer(function()
    for player, character in pairs(playing) do watchPlace(player, character) end
end, 500, 0)

setTimer(function()
    for _, character in pairs(playing) do save(character) end
end, math.max(5, math.min(600, math.tointeger(tonumber(get("saveSeconds"))) or 15)) * 1000, 0)

-- A player who goes back to the game's menu is no longer in the world when this runs: the last place seen is saved.
addEventHandler("onPlayerQuit", function()
    local character = playing[source]
    if character then
        watchPlace(source, character)
        save(character)
    end
    if looking[source] then saveLook(looking[source]) end
    playing[source], lists[source], busy[source], looking[source] = nil, nil, nil, nil
end)

addEventHandler("onResourceStop", function()
    for player, character in pairs(playing) do
        watchPlace(player, character)
        save(character)
    end
    for _, state in pairs(looking) do saveLook(state) end
end)

-- the name of the character somebody plays, once it is in the world; false otherwise
function getCharacterName(player)
    local character = playing[player]
    return character and character.entered and character.name or false
end

-- its id in the database, once it is in the world; false otherwise
function getCharacterId(player)
    local character = playing[player]
    return character and character.entered and character.id or false
end

-- the player who plays the character with this number on the server (getPlayerID), once in the world; false otherwise
function findPlayer(number)
    number = math.tointeger(tonumber(number))
    if not number then return false end
    for player, character in pairs(playing) do
        if character.entered and getPlayerID(player) == number then return player end
    end
    return false
end

-- a name as the database compares them, or false when no character can have it
function keyOfName(name)
    if type(name) ~= "string" or #name > 64 or not utf8.len(name) then return false end
    local first, last = name:match("^%s*(%S+)%s+(%S+)%s*$")
    first, last = namePart(first), namePart(last)
    return first and last and keyOf(first .. " " .. last) or false
end

-- the colour of the name over a character's head, "#rrggbb" or nil for the usual one (rp_factions colours its own)
function setNametagColor(player, color)
    local character = playing[player]
    if not character or not character.entered then return false end
    nametag(player, character, type(color) == "string" and color or nil)
    return true
end

-- from now on characters start here on this map (also after a restart)
function setStart(map, place)
    if type(map) ~= "string" or map == "" or type(place) ~= "table" then return false end
    local x, y, z, yaw = tonumber(place.x), tonumber(place.y), tonumber(place.z), tonumber(place.yaw)
    if not (x and y and z and yaw) then return false end
    starts[map] = { x = x, y = y, z = z, yaw = yaw }
    dbQuery("INSERT INTO rp_starts(map, x, y, z, yaw) VALUES(?, ?, ?, ?, ?) ON CONFLICT(map) DO UPDATE SET " ..
        "x = excluded.x, y = excluded.y, z = excluded.z, yaw = excluded.yaw", { map, x, y, z, yaw })
    return true
end

-- brings the character back at the map's start (after it died); it is saved there from now on
function respawn(player)
    local character = playing[player]
    if not character then return false end
    local map = getServerMap()
    local place = startOf(map)
    character.map = map
    if place then
        character.place = { place.x, place.y, place.z, place.yaw }
        save(character)
    else
        character.place, character.stored = nil, nil
        dbQuery("UPDATE rp_characters SET x = NULL, y = NULL, z = NULL, yaw = NULL WHERE id = ?", { character.id })
    end
    return spawnPlayer(player, place)
end
