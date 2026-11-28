-- The panel (F4 or /admin): who is on the server, and buttons for what the staff may do with them. A button only
-- names a player by their number; DO (main.lua) checks everything again.
local WINDOW = "ui/panel.rml"
local open = {}   -- player -> { selected, message, shown, seen = what the list last said, log }

local function close(player, panel)
    if panel.shown and isElement(player) then hideUI(player, WINDOW) end
    open[player] = nil
end

local function rows(player)
    local list = {}
    local x, y, z = getPlayerPosition(player)
    for _, other in ipairs(getPlayers()) do
        local state = "w menu"
        if isPlayerSpawned(other) then
            local ox, oy, oz = getPlayerPosition(other)
            if isPlayerDead(other) then
                state = "nie żyje"
            elseif x and ox and other ~= player then
                state = string.format("w świecie, %d m", math.floor(math.sqrt((x - ox) ^ 2 + (y - oy) ^ 2 +
                    (z - oz) ^ 2) / 100 + 0.5))
            else
                state = "w świecie"
            end
        end
        local muted = mutedFor(other)
        list[#list + 1] = { id = tostring(getPlayerID(other)), name = label(other),
            state = state .. (muted and (", wyciszenie " .. muted .. " min") or "") }
    end
    table.sort(list, function(a, b) return tonumber(a.id) < tonumber(b.id) end)
    return list
end

local function seen(list)
    local parts = {}
    for i, row in ipairs(list) do parts[i] = row.id .. row.name .. row.state end
    return table.concat(parts, "|")
end

local function send(player, panel)
    local list = rows(player)
    panel.seen = seen(list)
    local selected, selectedName = "", ""
    for _, row in ipairs(list) do
        if row.id == panel.selected then selected, selectedName = row.id, row.name end
    end
    local data = {
        players = list, selected = selected, selectedName = selectedName, message = panel.message or "",
        log = panel.log or {},
        canKick = may(player, "admin.kick"), canBan = may(player, "admin.ban"),
        canMute = may(player, "admin.mute"), canTp = may(player, "admin.tp"), canHeal = may(player, "admin.heal"),
    }
    if panel.shown then
        setUIData(player, WINDOW, data)
    else
        panel.shown = true
        showUI(player, WINDOW, { data = data })
    end
end

-- the list at once, the log when it is read
local function refresh(player, panel)
    if not may(player, "admin.log") then return send(player, panel) end
    lastRecords(8, function(lines)
        if open[player] ~= panel or not isElement(player) then return end
        panel.log = {}
        for i, line in ipairs(lines) do panel.log[i] = { text = line } end
        send(player, panel)
    end)
end

local function toggle(player)
    if open[player] then return close(player, open[player]) end
    if not may(player, "admin.panel") then return end
    open[player] = {}
    refresh(player, open[player])
end

local ACTIONS = {
    kick = function(actor, target, values) return DO.kick(actor, target, values.reason or "") end,
    ban = function(actor, target, values) return DO.ban(actor, target, values.minutes, values.reason or "") end,
    mute = function(actor, target, values) return DO.mute(actor, target, values.minutes, values.reason or "") end,
    unmute = function(actor, target) return DO.unmute(actor, target) end,
    goto_ = function(actor, target) return DO.goto_(actor, target) end,
    bring = function(actor, target) return DO.bring(actor, target) end,
    heal = function(actor, target) return DO.heal(actor, target) end,
    revive = function(actor, target) return DO.revive(actor, target) end,
}

addEventHandler("onPlayerUIEvent", function(file, action, values)
    local panel = open[source]
    if file ~= WINDOW or not panel then return end
    if action == "close" or not may(source, "admin.panel") then return close(source, panel) end
    local number = action:match("^select_(%d+)$")
    if number then
        panel.selected, panel.message = number, nil
        return send(source, panel)
    end
    local act = ACTIONS[action]
    local target = panel.selected and anyPlayer(panel.selected)
    if not act then return end
    local admin = source
    local ok, text = act(admin, target, values)
    if open[admin] ~= panel or not isElement(admin) then return end
    panel.message = text
    refresh(admin, panel)
end)

setTimer(function()
    for player, panel in pairs(open) do
        if not may(player, "admin.panel") then
            close(player, panel)
        elseif panel.shown and seen(rows(player)) ~= panel.seen then
            send(player, panel)
        end
    end
end, 2000, 0)

local function ready(player)
    bindKey(player, "f4", "down", toggle)
end

addEventHandler("rp:characterEntered", function() ready(source) end)
addEventHandler("onPlayerReady", function()
    if exports.rp_characters:getCharacterName(source) then ready(source) end
end)

addCommandHandler("admin", function(player)
    if exports.rp_characters:getCharacterName(player) then toggle(player) end
end)

addEventHandler("onPlayerQuit", function() open[source] = nil end)
