-- Shows the HUD to whoever has a character in the world, and keeps its numbers: the players, the world's time, and as
-- other resources say, the place they are in (setPlace) and what they are doing (setTask).
local WINDOW = "ui/hud.rml"
local shown = {}
local places = {}   -- player -> the name of the place they are in
local tasks = {}    -- player -> what they are doing (a job)
local clock = ""    -- the time as it was last shown
local calendar = ""  -- the season and the day, as the world says them (setCalendar)

local function time()
    local hour, minute = getWorldTime()
    return hour and string.format("%02d:%02d", hour, minute) or ""
end

local function show(player, name)
    shown[player] = true
    showUI(player, WINDOW, { modal = false, data = { title = tostring(get("title")), name = name, online = #getPlayers(),
        time = time(), place = places[player] or "", task = tasks[player] or "", calendar = calendar } })
end

-- for a resource that names places: "" where there is no name
function setPlace(player, name)
    places[player] = name ~= "" and name or nil
    if shown[player] then setUIData(player, WINDOW, { place = places[player] or "" }) end
end

-- a line under the place: what the character is doing; "" for nothing
function setTask(player, text)
    text = text ~= "" and text or nil
    if tasks[player] == text then return end
    tasks[player] = text
    if shown[player] then setUIData(player, WINDOW, { task = text or "" }) end
end

-- for the world: the season and the day, for everybody; "" for nothing
function setCalendar(text)
    text = tostring(text or "")
    if calendar == text then return end
    calendar = text
    for player in pairs(shown) do setUIData(player, WINDOW, { calendar = text }) end
end

setTimer(function()
    local now = time()
    if now == clock then return end
    clock = now
    for player in pairs(shown) do setUIData(player, WINDOW, { time = now }) end
end, 500, 0)

local function refresh()
    local online = #getPlayers()
    for player in pairs(shown) do setUIData(player, WINDOW, { online = online }) end
end

addEventHandler("rp:characterEntered", function(name) show(source, name) end)

-- after a restart of this resource: those already in the world
addEventHandler("onPlayerReady", function()
    local name = exports.rp_characters:getCharacterName(source)
    if name then show(source, name) end
end)

addEventHandler("onPlayerJoin", refresh)
addEventHandler("onPlayerQuit", function()
    shown[source], places[source], tasks[source] = nil, nil, nil
    setTimer(refresh, 100, 1)   -- while this runs, the leaver is still counted
end)
