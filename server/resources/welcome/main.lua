-- Example resource: greets players and shows a window. All of this runs on the server.
local WINDOW = "ui/welcome.rml"
local clicks = {}

addEventHandler("onPlayerJoin", function()
    outputChatBox(getPlayerName(source) .. " joined the server.")
end)

-- onPlayerReady: the player has downloaded the interface files
addEventHandler("onPlayerReady", function()
    clicks[source] = 0
    showUI(source, WINDOW, {
        modal = true,
        data = { name = getPlayerName(source), online = #getPlayers(), clicks = 0 },
    })
end)

addEventHandler("onPlayerUIEvent", function(file, action, values)
    if file ~= WINDOW then return end
    if action == "hello" then
        clicks[source] = (clicks[source] or 0) + 1
        setUIData(source, WINDOW, { name = getPlayerName(source), online = #getPlayers(), clicks = clicks[source] })
        if values.message and values.message ~= "" then
            outputChatBox(getPlayerName(source) .. " says hello: " .. values.message)
        end
    elseif action == "close" then
        hideUI(source, WINDOW)
    end
end)

addEventHandler("onPlayerQuit", function(reason)
    clicks[source] = nil
    outputChatBox(getPlayerName(source) .. " left (" .. reason .. ").")
end)

addCommandHandler("online", function(player)
    outputChatBox("Players online: " .. #getPlayers(), player)
end)

addCommandHandler("pos", function(player)
    local x, y, z = getPlayerPosition(player)
    if not x then
        outputChatBox("Your position is not known yet.", player)
        return
    end
    outputChatBox(string.format("Position: %.0f %.0f %.0f", x, y, z), player)
end)
