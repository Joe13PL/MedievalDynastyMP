-- The example gamemode: takes every player into the world and shows them a window, which F2 puts away and brings back.
-- All of this runs on the server. A server lets nobody in without a gamemode; nothing of the game is on unless it is
-- turned on here.
local WINDOW = "ui/welcome.rml"
local clicks = {}
local open = {}   -- who has the window on the screen

local function contents(player)
    return { name = getPlayerName(player), online = #getPlayers(), clicks = clicks[player] or 0 }
end

local function show(player)
    open[player] = true
    showUI(player, WINDOW, { modal = true, data = contents(player) })
end

local function hide(player)
    open[player] = nil
    hideUI(player, WINDOW)
end

-- With the setting requireLogin (and the resource "login" running), players come in once they have logged in.
local function mayEnter(player)
    return not get("requireLogin") or getPlayerAccount(player) ~= false
end

local function toggle(player)
    if open[player] then
        hide(player)
    elseif mayEnter(player) then
        show(player)
    end
end

local function enter(player)
    if not isPlayerSpawned(player) then
        spawnPlayer(player)   -- the server's map, where the game starts a character
    end
    clicks[player] = clicks[player] or 0
    show(player)
end

-- the player has the files: also after this gamemode was restarted, for the players who were here
addEventHandler("onPlayerReady", function()
    setPlayerFeature(source, "sprint", true)
    if get("uiErrors") then setPlayerFeature(source, "uierrors", true) end
    -- F keys are heard also while a window takes the keyboard, so F2 closes it too
    bindKey(source, "f2", "down", toggle)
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
        hide(source)
    end
end)

addEventHandler("onPlayerQuit", function()
    clicks[source] = nil
    open[source] = nil
end)
