-- Shows the HUD to whoever has a character in the world, and keeps its numbers: the players, the world's time and the
-- place they are in (as another resource says, setPlace).
local WINDOW = "ui/hud.rml"
local shown = {}
local places = {}   -- player -> the name of the place they are in
local clock = ""    -- the time as it was last shown

local function time()
    local hour, minute = getWorldTime()
    return hour and string.format("%02d:%02d", hour, minute) or ""
end

local function show(player, name)
    shown[player] = true
    showUI(player, WINDOW, { modal = false, data = { title = tostring(get("title")), name = name, online = #getPlayers(),
        time = time(), place = places[player] or "" } })
end

-- for a resource that names places: "" where there is no name
function setPlace(player, name)
    places[player] = name ~= "" and name or nil
    if shown[player] then setUIData(player, WINDOW, { place = places[player] or "" }) end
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
    shown[source], places[source] = nil, nil
    setTimer(refresh, 100, 1)   -- while this runs, the leaver is still counted
end)
