-- Gives every player the features of the setting "features", and the limits their movement is checked by; a change of a
-- setting reaches those who are here. Who is put back too often is removed, and with "gameBuilds" only those builds of
-- the game come in.
local given = {}      -- player -> the features this resource turned on for them
local put = {}        -- player -> when the corrections of the last minute were
local burdened = {}   -- player -> true: carries on the shoulder, so does not sprint (rp_inventory)

local function limits(player, sprint)
    local ok, problem = pcall(setPlayerMovementLimits, player, {
        speed = tonumber(get(sprint and "sprintSpeed" or "walkSpeed")),
        rise = tonumber(get("riseSpeed")),
        fall = tonumber(get("fallSpeed")),
        check = tostring(get("movement")),
    })
    if not ok then print(problem) end
end

local function apply(player)
    local wanted = {}
    for name in tostring(get("features")):gmatch("%S+") do wanted[name] = true end
    if burdened[player] then wanted.sprint = nil end
    local on = given[player] or {}
    given[player] = on
    for name in pairs(on) do
        if not wanted[name] then
            setPlayerFeature(player, name, false)
            on[name] = nil
        end
    end
    for name in pairs(wanted) do
        local ok, problem = pcall(setPlayerFeature, player, name, true)
        if ok then on[name] = true else print(problem) end
    end
    limits(player, on.sprint)
end

addEventHandler("onPlayerMoveViolation", function(kind, moved, allowed, corrects)
    if not corrects then return end   -- only written down (movement = "log"); the server logs it
    local limit = tonumber(get("kickAfter")) or 0
    local now, recent = os.time(), {}
    for _, when in ipairs(put[source] or {}) do
        if now - when < 60 then recent[#recent + 1] = when end
    end
    recent[#recent + 1] = now
    put[source] = recent
    if limit > 0 and #recent >= limit then
        put[source] = nil
        kickPlayer(source, "Za dużo niedozwolonych ruchów.")
    end
end)

-- Only the builds of the game listed in "gameBuilds" (SHA-256, as the server's log says on a join), when it lists any.
-- It is the client's own word: it keeps out games that were updated or are old, not somebody who changed their client.
addEventHandler("onPlayerConnect", function(name, address, version, gameHash)
    local listed, allowed = false, false
    for build in tostring(get("gameBuilds") or ""):gmatch("%S+") do
        listed = true
        allowed = allowed or build:lower() == gameHash
    end
    if listed and not allowed then
        cancelEvent("Ten serwer przyjmuje tylko wybrane wersje gry. Zaktualizuj grę albo MDMP.")
    end
end)

-- the character carries something on the shoulder (or has put it down): no sprint while it does
function setBurden(player, on)
    if not isElement(player) then return false end
    local was = burdened[player] == true
    burdened[player] = on == true or nil
    if was ~= (on == true) and isPlayerReady(player) then apply(player) end
    return true
end

addEventHandler("onPlayerReady", function() apply(source) end)

addEventHandler("onSettingChange", function()
    for _, player in ipairs(getPlayers()) do
        if isPlayerReady(player) then apply(player) end
    end
end)

addEventHandler("onPlayerQuit", function() given[source], put[source], burdened[source] = nil, nil, nil end)
