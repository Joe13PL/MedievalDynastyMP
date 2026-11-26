-- The example gamemode: takes every player into the world and shows them a window. All of this runs on the server.
-- A server lets nobody in without a gamemode; nothing of the game is on unless it is turned on here.
local WINDOW = "ui/welcome.rml"
local clicks = {}

local function contents(player)
    return { name = getPlayerName(player), online = #getPlayers(), clicks = clicks[player] or 0 }
end

-- With the setting requireLogin (and the resource "login" running), players come in once they have logged in.
local function mayEnter(player)
    return not get("requireLogin") or getPlayerAccount(player) ~= false
end

local function enter(player)
    if not isPlayerSpawned(player) then
        spawnPlayer(player)   -- the server's map, where the game starts a character
    end
    clicks[player] = clicks[player] or 0
    showUI(player, WINDOW, { modal = true, data = contents(player) })
end

-- the player has the files: also after this gamemode was restarted, for the players who were here
addEventHandler("onPlayerReady", function()
    setPlayerFeature(source, "sprint", true)
    if mayEnter(source) then enter(source) end
end)

addEventHandler("onPlayerLogin", function()
    if get("requireLogin") and isPlayerReady(source) then enter(source) end
end)

addEventHandler("onPlayerSpawn", function(map)
    print(getPlayerName(source) .. " is in the world (" .. map .. ")")
end)

addEventHandler("onPlayerUIEvent", function(file, action, values)
    if file ~= WINDOW then return end
    if action == "hello" then
        clicks[source] = (clicks[source] or 0) + 1
        setUIData(source, WINDOW, contents(source))
        if values.message and values.message ~= "" then
            print(getPlayerName(source) .. " says hello: " .. values.message)
        end
    elseif action == "close" then
        hideUI(source, WINDOW)
    end
end)

addEventHandler("onPlayerQuit", function()
    clicks[source] = nil
end)
