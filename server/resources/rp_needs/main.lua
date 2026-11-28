-- The characters' needs. Hunger and thirst fall while a character is in the world; with one of them empty it loses
-- health, with both over a half it gains it back. At no health it dies, lies where it was, and may come back after a
-- while at the map's start, half fed. The numbers are the server's (setPlayerStat) and are saved with the character.
-- Food and drink are rp_inventory's: what a meal gives is written in the same transaction that takes the food, so a
-- meal is never half had, also when the server is killed.
local NEEDS, DEATH = "ui/needs.rml", "ui/death.rml"
local NAMES = { "health", "hunger", "thirst" }

local playing = {}   -- player -> { id, loaded, shown, wait, reason }

dbMigrate({
    [[CREATE TABLE rp_needs(
        `character` INTEGER PRIMARY KEY,
        health REAL NOT NULL, hunger REAL NOT NULL, thirst REAL NOT NULL,
        dead INTEGER NOT NULL DEFAULT 0)]],
    -- what meals give that the saved numbers do not hold yet
    [[ALTER TABLE rp_needs ADD COLUMN ate_hunger REAL NOT NULL DEFAULT 0;
    ALTER TABLE rp_needs ADD COLUMN ate_thirst REAL NOT NULL DEFAULT 0]],
    "ALTER TABLE rp_needs ADD COLUMN ate_health REAL NOT NULL DEFAULT 0",
})

local function value(player, name)
    return getPlayerStat(player, name) or 0
end

local function numbers(player)
    return {
        health = math.ceil(value(player, "health")),
        hunger = math.ceil(value(player, "hunger")),
        thirst = math.ceil(value(player, "thirst")),
    }
end

local function refresh(player, character)
    local now = numbers(player)
    local shown = character.shown
    if shown and shown.health == now.health and shown.hunger == now.hunger and shown.thirst == now.thirst then return end
    character.shown = now
    setUIData(player, NEEDS, now)
end

local function save(player, character)
    if not character.loaded then return end
    dbQuery("INSERT INTO rp_needs(`character`, health, hunger, thirst, dead) VALUES(?, ?, ?, ?, ?) " ..
        "ON CONFLICT(`character`) DO UPDATE SET health = excluded.health, hunger = excluded.hunger, " ..
        "thirst = excluded.thirst, dead = excluded.dead",
        { character.id, value(player, "health"), value(player, "hunger"), value(player, "thirst"),
            isPlayerDead(player) and 1 or 0 })
end

local function showDeath(player, character)
    showUI(player, DEATH, { data = {
        reason = character.reason or "",
        seconds = character.wait or 0,
        ready = (character.wait or 0) <= 0,
    } })
end

local function lie(player, character, reason)
    character.reason = reason or ""
    character.wait = math.max(0, math.tointeger(tonumber(get("respawnSeconds"))) or 10)
    showDeath(player, character)
end

-- also deaths that another resource causes
addEventHandler("onPlayerWasted", function(reason)
    local character = playing[source]
    if not character or not character.loaded then return end
    setPlayerStat(source, "health", 0)   -- whatever killed it
    lie(source, character, reason)
    refresh(source, character)
    save(source, character)
end)

local function start(player, id)
    if not id or (playing[player] and playing[player].id == id) then return end
    local character = { id = id }
    playing[player] = character
    -- first what was eaten and not saved (the server stopped in between), then what the character has
    dbBatch({
        { "UPDATE rp_needs SET health = MIN(100, health + ate_health), " ..
            "hunger = MAX(0, MIN(100, hunger + ate_hunger)), thirst = MAX(0, MIN(100, thirst + ate_thirst)), " ..
            "ate_health = 0, ate_hunger = 0, ate_thirst = 0 WHERE `character` = ?", { id } },
        { "SELECT health, hunger, thirst, dead FROM rp_needs WHERE `character` = ?", { id } },
    }, function(ok, rows)
        if not ok then return print("cannot read the needs: " .. rows) end
        if playing[player] ~= character or not isElement(player) then return end
        local row = rows[1] or { health = 100, hunger = 100, thirst = 100, dead = 0 }
        for _, name in ipairs(NAMES) do setPlayerStat(player, name, row[name], 100) end
        character.loaded = true
        character.shown = numbers(player)
        showUI(player, NEEDS, { modal = false, data = character.shown })
        if isPlayerDead(player) then
            lie(player, character, "")           -- dead already: this resource was restarted
        elseif row.dead == 1 or row.health <= 0 then
            killPlayer(player, "")               -- left the server while dead: still dead
        end
    end)
end

-- ---- meals (for rp_inventory) ----
-- The statement that writes down what a meal gives, for the transaction that takes the food: { sql, parameters }, or
-- false while this character's needs are not there. meal = { hunger = ..., thirst = ..., health = ... }
function mealStatement(player, meal)
    local character = playing[player]
    if not character or not character.loaded then return false end
    return { "INSERT INTO rp_needs(`character`, health, hunger, thirst, dead, ate_hunger, ate_thirst, ate_health) " ..
        "VALUES(?, ?, ?, ?, 0, ?, ?, ?) ON CONFLICT(`character`) DO UPDATE SET " ..
        "ate_hunger = ate_hunger + excluded.ate_hunger, ate_thirst = ate_thirst + excluded.ate_thirst, " ..
        "ate_health = ate_health + excluded.ate_health",
        { character.id, value(player, "health"), value(player, "hunger"), value(player, "thirst"),
            meal.hunger or 0, meal.thirst or 0, meal.health or 0 } }
end

-- The meal's transaction is done: the character has it now, and the saved numbers will hold it. When the character is
-- gone, what was written down waits for its next visit.
function ate(player, id, meal)
    local character = playing[player]
    if not character or character.id ~= id or not character.loaded or not isElement(player) then return false end
    setPlayerStat(player, "hunger", value(player, "hunger") + (meal.hunger or 0))
    setPlayerStat(player, "thirst", value(player, "thirst") + (meal.thirst or 0))
    if not isPlayerDead(player) then
        setPlayerStat(player, "health", value(player, "health") + (meal.health or 0))
    end
    refresh(player, character)
    dbQuery("UPDATE rp_needs SET health = ?, hunger = ?, thirst = ?, dead = ?, ate_hunger = ate_hunger - ?, " ..
        "ate_thirst = ate_thirst - ?, ate_health = ate_health - ? WHERE `character` = ?",
        { value(player, "health"), value(player, "hunger"), value(player, "thirst"), isPlayerDead(player) and 1 or 0,
            meal.hunger or 0, meal.thirst or 0, meal.health or 0, id })
    return true
end

addEventHandler("rp:characterEntered", function() start(source, exports.rp_characters:getCharacterId(source)) end)

-- after a restart of this resource: those already in the world
addEventHandler("onPlayerReady", function() start(source, exports.rp_characters:getCharacterId(source)) end)

local function perSecond(setting)
    local minutes = tonumber(get(setting)) or 0
    return minutes > 0 and 100 / (minutes * 60) or 0
end

local function live(player, character)
    local hunger = value(player, "hunger") - perSecond("hungerMinutes")
    local thirst = value(player, "thirst") - perSecond("thirstMinutes")
    local health = value(player, "health")
    local empty = (hunger <= 0 and 1 or 0) + (thirst <= 0 and 1 or 0)
    if empty > 0 then
        health = health - empty * perSecond("starveMinutes")
    elseif hunger > 50 and thirst > 50 then
        health = health + perSecond("regenMinutes")
    end
    setPlayerStat(player, "hunger", hunger)
    setPlayerStat(player, "thirst", thirst)
    setPlayerStat(player, "health", health)
    refresh(player, character)
    if value(player, "health") <= 0 then killPlayer(player, thirst <= 0 and "pragnienie" or "głód") end
end

setTimer(function()
    for player, character in pairs(playing) do
        if character.loaded then
            if isPlayerDead(player) then
                if character.wait and character.wait > 0 then
                    character.wait = character.wait - 1
                    setUIData(player, DEATH, { seconds = character.wait, ready = character.wait <= 0 })
                end
            elseif isPlayerSpawned(player) then
                live(player, character)
            end
        end
    end
end, 1000, 0)

local function comeBack(player, character)
    character.wait, character.reason = nil, nil
    setPlayerStat(player, "health", 100)
    setPlayerStat(player, "hunger", math.max(value(player, "hunger"), 50))
    setPlayerStat(player, "thirst", math.max(value(player, "thirst"), 50))
    hideUI(player, DEATH)
    exports.rp_characters:respawn(player)
    refresh(player, character)
    save(player, character)
end

-- what the window sends is only a request: dead, and waited long enough, is checked here
addEventHandler("onPlayerUIEvent", function(file, action)
    local character = playing[source]
    if file ~= DEATH or action ~= "respawn" or not character or not character.loaded then return end
    if not isPlayerDead(source) or not character.wait or character.wait > 0 then return end
    comeBack(source, character)
end)

-- ---- for the administration ----
-- full health and needs for a living character
function heal(player)
    local character = playing[player]
    if not character or not character.loaded or isPlayerDead(player) then return false end
    for _, name in ipairs(NAMES) do setPlayerStat(player, name, 100) end
    refresh(player, character)
    save(player, character)
    return true
end

-- a dead character comes back at once
function revive(player)
    local character = playing[player]
    if not character or not character.loaded or not isPlayerDead(player) then return false end
    comeBack(player, character)
    return true
end

setTimer(function()
    for player, character in pairs(playing) do save(player, character) end
end, math.max(5, math.min(600, math.tointeger(tonumber(get("saveSeconds"))) or 30)) * 1000, 0)

addEventHandler("onPlayerQuit", function()
    local character = playing[source]
    if character then save(source, character) end
    playing[source] = nil
end)

addEventHandler("onResourceStop", function()
    for player, character in pairs(playing) do save(player, character) end
end)
