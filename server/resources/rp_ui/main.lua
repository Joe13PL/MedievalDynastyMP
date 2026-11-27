-- Shows the HUD to whoever has a character in the world, and keeps its numbers.
local WINDOW = "ui/hud.rml"
local shown = {}

local function show(player, name)
    shown[player] = true
    showUI(player, WINDOW, { modal = false, data = { title = tostring(get("title")), name = name, online = #getPlayers() } })
end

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
    shown[source] = nil
    setTimer(refresh, 100, 1)   -- while this runs, the leaver is still counted
end)
