-- The gamemode's world: the time of day and the days gone by, which the server keeps for everybody and saves (what
-- goes off counts its age in them); places with names; and the well, where characters fill up on water. The places are the server's: a client only asks to use one, and the server
-- has already checked that it is near enough before a script hears of it (onPlayerInteract).
local well             -- the object's id, or nil
local places = {}      -- zone id -> its name
local drawn = {}       -- player -> true while they have to wait for the next water from the well

dbMigrate({
    "CREATE TABLE rp_clock(id BIGINT NOT NULL PRIMARY KEY CHECK(id = 1), minute INTEGER NOT NULL)",
    "CREATE TABLE rp_days(id BIGINT NOT NULL PRIMARY KEY CHECK(id = 1), day INTEGER NOT NULL, passed INTEGER NOT NULL)",
})

local days             -- { day = from 1, passed = real seconds of it }, once read

-- ---- the time ----
local function dayMinutes()
    local minutes = tonumber(get("dayMinutes")) or 48
    return minutes > 0 and math.max(0.4, math.min(1000000, minutes)) or 0
end

local function setMinute(minute)
    setWorldTime(minute // 60 % 24, minute % 60, dayMinutes())
end

local function saveDays()
    if not days then return end
    dbQuery("INSERT INTO rp_days(id, day, passed) VALUES(1, ?, ?) ON CONFLICT(id) DO UPDATE SET day = excluded.day, " ..
        "passed = excluded.passed", { days.day, days.passed })
end

local function save()
    saveDays()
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

-- a day of the world goes by with every dayMinutes the server runs (none while the time stands); what goes off ages by
-- them (setItemStamp)
dbQuery("SELECT day, passed FROM rp_days WHERE id = 1", function(ok, rows)
    if not ok then return print("cannot read the days: " .. rows) end
    days = { day = rows[1] and rows[1].day or 1, passed = rows[1] and rows[1].passed or 0 }
    setItemStamp(days.day)
end)

setTimer(function()
    local length = dayMinutes() * 60
    if not days or length <= 0 then return end
    days.passed = days.passed + 1
    if days.passed >= length then
        days.day, days.passed = days.day + 1, 0
        setItemStamp(days.day)
        saveDays()
    end
end, 1000, 0)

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
addEventHandler("onPlayerInteract", function(object)
    if object ~= well or isPlayerDead(source) then return end
    local player = source
    if not exports.rp_characters:getCharacterId(player) then return end
    if drawn[player] then return exports.rp_chat:notice(player, "Studnia: poczekaj chwilę.") end
    local wait = math.max(0, math.tointeger(tonumber(get("wellSeconds"))) or 5)
    if wait > 0 then
        drawn[player] = true
        setTimer(function() drawn[player] = nil end, wait * 1000, 1)
    end
    -- what holds water is the character's things' (rp_inventory)
    exports.rp_inventory:drawWater(player)
end)

addEventHandler("onPlayerQuit", function() drawn[source] = nil end)
