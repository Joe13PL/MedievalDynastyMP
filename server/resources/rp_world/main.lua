-- The gamemode's world: the time of day and the days gone by, which the server keeps for everybody and saves (what
-- goes off counts its age in them); places with names; and the well, where characters fill up on water. The places are the server's: a client only asks to use one, and the server
-- has already checked that it is near enough before a script hears of it (onPlayerInteract).
local well             -- the object's id, or nil
local places = {}      -- zone id -> its name
local drawn = {}       -- player -> true while they have to wait for the next water from the well

dbMigrate({
    "CREATE TABLE rp_clock(id BIGINT NOT NULL PRIMARY KEY CHECK(id = 1), minute INTEGER NOT NULL)",
    "CREATE TABLE rp_days(id BIGINT NOT NULL PRIMARY KEY CHECK(id = 1), day INTEGER NOT NULL, passed INTEGER NOT NULL)",
    -- the weather of that day, chosen once: a restart keeps it
    "ALTER TABLE rp_days ADD COLUMN weather INTEGER NOT NULL DEFAULT -1",
})

local days             -- { day = from 1, passed = real seconds of it, weather = -1 until chosen }, once read

-- ---- the seasons and the weather ----
-- The game's seasons with the kinds of days each has (data/rp_world/seasons.json, made from the owner's copy of the game
-- by tools/make_items.py). Without it every day is the season's first kind: a clear sky.
local SEASONS = { "spring", "summer", "autumn", "winter" }
local SEASON_NAMES = { spring = "Wiosna", summer = "Lato", autumn = "Jesień", winter = "Zima" }
local presets = {}     -- season number 1..4 -> { { probability, startYear, rain } }
local curves = {}      -- a temperature curve's name -> { { time 0..1, kelvin } }

local function readSeasons()
    if not fileExists("seasons.json") then return end
    local text, why = fileRead("seasons.json")
    local data = text and fromJSON(text)
    if type(data) ~= "table" or data.format ~= 1 or type(data.seasons) ~= "table" then
        return print("the seasons in seasons.json cannot be read: " .. tostring(why or "not seasons"))
    end
    local count = 0
    for number = 1, 4 do
        local list = {}
        for index, preset in ipairs((data.seasons[number] or {}).presets or {}) do
            if index <= 16 then
                list[index] = { probability = math.max(0, math.tointeger(preset.probability) or 0),
                    startYear = math.tointeger(preset.startYear) or 0, rain = preset.rain == true,
                    temperature = tostring(preset.temperature or "") }
                count = count + 1
            end
        end
        presets[number] = list
    end
    for name, points in pairs(type(data.curves) == "table" and data.curves or {}) do
        local curve = {}
        for _, point in ipairs(points) do
            if tonumber(point[1]) and tonumber(point[2]) then curve[#curve + 1] = { point[1], point[2] } end
        end
        table.sort(curve, function(a, b) return a[1] < b[1] end)
        if #curve > 0 then curves[name] = curve end
    end
    print("the game's seasons: " .. count .. " kinds of days")
end

local function seasonDays()
    return math.max(1, math.min(1000, math.tointeger(tonumber(get("rp_inventory.daysPerSeason"))) or 3))
end

-- what the world's day number means: the season (1..4, from spring), the day within it (from 1) and the year (from 1)
local function dateOf(day)
    local length = seasonDays()
    local gone = day - 1
    return gone // length % 4 + 1, gone % length + 1, gone // (4 * length) + 1
end

-- a kind of day for this one, as likely as the game makes it among those its year allows
local function chooseWeather(day)
    local season, _, year = dateOf(day)
    local list, total = presets[season] or {}, 0
    for _, preset in ipairs(list) do
        if preset.startYear < year then total = total + preset.probability end
    end
    if total <= 0 then return 0 end
    local at = math.random(total)
    for index, preset in ipairs(list) do
        if preset.startYear < year then
            at = at - preset.probability
            if at <= 0 then return index - 1 end
        end
    end
    return 0
end

local announceCalendar

-- how warm the air is now, in degrees Celsius: the curve of the day's kind (kelvin over a day, 0 to 1), by the world's
-- time; false without the game's seasons or a time
function getTemperature()
    if not days then return false end
    local season = dateOf(days.day)
    local preset = (presets[season] or {})[days.weather + 1]
    local curve = preset and curves[preset.temperature]
    local hour, minute = getWorldTime()
    if not curve or not hour then return false end
    local at = (hour * 60 + minute) / 1440
    local before = curve[1]
    for _, point in ipairs(curve) do
        if point[1] >= at then
            local span = point[1] - before[1]
            local part = span > 0 and (at - before[1]) / span or 1
            return before[2] + (point[2] - before[2]) * part - 273.15
        end
        before = point
    end
    return before[2] - 273.15
end

local function sayTemperature()
    exports.rp_needs:setAirTemperature(getTemperature())
end

local function applyCalendar()
    if not days then return end
    local season, dayOfSeason, year = dateOf(days.day)
    setWorldSeason(SEASONS[season], math.max(0, math.min(15, days.weather)), dayOfSeason, year)
    announceCalendar()
    sayTemperature()
end

-- -> { season = "spring".., day = of the season, year, worldDay, weather, rain }, or false before the days are read
function getCalendar()
    if not days then return false end
    local season, dayOfSeason, year = dateOf(days.day)
    local preset = (presets[season] or {})[days.weather + 1]
    return { season = SEASONS[season], seasonName = SEASON_NAMES[SEASONS[season]], day = dayOfSeason, year = year,
        worldDay = days.day, weather = days.weather, rain = preset ~= nil and preset.rain }
end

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
    dbQuery("INSERT INTO rp_days(id, day, passed, weather) VALUES(1, ?, ?, ?) ON CONFLICT(id) DO UPDATE SET " ..
        "day = excluded.day, passed = excluded.passed, weather = excluded.weather",
        { days.day, days.passed, days.weather })
end

local function nowDay(day)
    days.day, days.passed = day, 0
    days.weather = chooseWeather(day)
    setItemStamp(day)
    saveDays()
    applyCalendar()
end

-- for the administration: on to the first day of that season ("spring" ..), this year or the next
function setSeason(name)
    if not days then return false end
    for number, season in ipairs(SEASONS) do
        if season == name then
            local day = days.day
            repeat day = day + 1 until select(1, dateOf(day)) == number and select(2, dateOf(day)) == 1
            nowDay(day)
            return true
        end
    end
    return false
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
readSeasons()

dbQuery("SELECT day, passed, weather FROM rp_days WHERE id = 1", function(ok, rows)
    if not ok then return print("cannot read the days: " .. rows) end
    days = { day = rows[1] and rows[1].day or 1, passed = rows[1] and rows[1].passed or 0,
        weather = rows[1] and rows[1].weather or -1 }
    if days.weather < 0 then
        days.weather = chooseWeather(days.day)
        saveDays()
    end
    setItemStamp(days.day)
    applyCalendar()
end)

setTimer(function()
    local length = dayMinutes() * 60
    if not days or length <= 0 then return end
    days.passed = days.passed + 1
    if days.passed >= length then nowDay(days.day + 1) end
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
    if name == "rp_inventory.daysPerSeason" or name == "daysPerSeason" then return applyCalendar() end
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

-- the air's warmth goes with the hour
setTimer(sayTemperature, 2000, 0)
addEventHandler("onResourceStop", function() exports.rp_needs:setAirTemperature(false) end)

-- ---- the calendar on the HUD ----
local function calendarText()
    local date = getCalendar()
    if not date then return "" end
    return date.seasonName .. ", dzień " .. date.day .. " · rok " .. date.year .. (date.rain and " · deszcz" or "")
end

function announceCalendar()
    exports.rp_ui:setCalendar(calendarText())
end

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
