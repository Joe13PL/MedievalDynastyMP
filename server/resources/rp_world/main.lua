-- The gamemode's world: the time of day, which the server keeps for everybody and saves; places with names; and the
-- well, where characters fill up on water. The places are the server's: a client only asks to use one, and the server
-- has already checked that it is near enough before a script hears of it (onPlayerInteract).
local well             -- the object's id, or nil
local places = {}      -- zone id -> its name
local drawn = {}       -- player -> true while they have to wait for the next water from the well

dbMigrate({ "CREATE TABLE rp_clock(id BIGINT NOT NULL PRIMARY KEY CHECK(id = 1), minute INTEGER NOT NULL)" })

-- ---- the time ----
local function dayMinutes()
    local minutes = tonumber(get("dayMinutes")) or 48
    return minutes > 0 and math.max(0.4, math.min(1000000, minutes)) or 0
end

local function setMinute(minute)
    setWorldTime(minute // 60 % 24, minute % 60, dayMinutes())
end

local function save()
    local hour, minute = getWorldTime()
    if not hour then return end
    dbQuery("INSERT INTO rp_clock(id, minute) VALUES(1, ?) ON CONFLICT(id) DO UPDATE SET minute = excluded.minute",
        { hour * 60 + minute })
end

dbQuery("SELECT minute FROM rp_clock WHERE id = 1", function(ok, rows)
    if not ok then return print("cannot read the time: " .. rows) end
    local start = math.max(0, math.min(23, math.tointeger(tonumber(get("startHour"))) or 8)) * 60
    setMinute(rows[1] and rows[1].minute or start)
end)

-- for the administration: the clock stays this resource's (it goes when this resource stops)
function setTime(hour, minute)
    setMinute(hour * 60 + minute)
    save()
    return true
end

setTimer(save, 60000, 0)
addEventHandler("onResourceStop", save)

addEventHandler("onSettingChange", function(name)
    if name ~= "dayMinutes" then return end
    local hour, minute = getWorldTime()
    if hour then setMinute(hour * 60 + minute) end
end)

-- ---- the places ----
-- the setting of the server's map, e.g. "well" -> wellValley
local function ofMap(what)
    local map = getServerMap()
    return tostring(get(what .. map:sub(1, 1):upper() .. map:sub(2)) or "")
end

local function placeWell()
    local x, y, z = ofMap("well"):match("^%s*(%S+)%s+(%S+)%s+(%S+)%s*$")
    x, y, z = tonumber(x), tonumber(y), tonumber(z)
    if not x or not y or not z then return end
    well = createWorldObject(x, y, z, { label = "Studnia", prompt = "Nabierz wody", showRange = 5000 })
end

local function namePlace()
    local x, y, z, radius, name = ofMap("place"):match("^%s*(%S+)%s+(%S+)%s+(%S+)%s+(%S+)%s+(.-)%s*$")
    x, y, z, radius = tonumber(x), tonumber(y), tonumber(z), tonumber(radius)
    if not x or not y or not z or not radius or radius <= 0 or name == "" then return end
    places[createZone(x, y, z, radius)] = name
end

placeWell()
namePlace()

addEventHandler("onPlayerEnterZone", function(zone)
    if places[zone] then exports.rp_ui:setPlace(source, places[zone]) end
end)
addEventHandler("onPlayerLeaveZone", function(zone)
    if places[zone] then exports.rp_ui:setPlace(source, "") end
end)

-- ---- the well ----
local NOT_THERE = { full = "Nie masz już wolnego miejsca.", ["too-heavy"] = "Więcej nie udźwigniesz." }

addEventHandler("onPlayerInteract", function(object)
    if object ~= well or isPlayerDead(source) then return end
    local player = source
    local character = exports.rp_characters:getCharacterId(player)
    if not character then return end
    if drawn[player] then return exports.rp_chat:notice(player, "Studnia: poczekaj chwilę.") end
    local wait = math.max(0, math.tointeger(tonumber(get("wellSeconds"))) or 5)
    if wait > 0 then
        drawn[player] = true
        setTimer(function() drawn[player] = nil end, wait * 1000, 1)
    end
    -- the character's things are a container of the platform's items (rp_inventory)
    inventoryTransaction({ { "add", "rp:character:" .. character, "water", 1 } }, function(ok, why)
        if not ok and not NOT_THERE[why] then print("cannot give water: " .. why) end
        if isElement(player) then
            exports.rp_chat:notice(player, ok and "Nabierasz porcję wody." or NOT_THERE[why] or "Nie udało się.")
        end
    end)
end)

addEventHandler("onPlayerQuit", function() drawn[source] = nil end)
