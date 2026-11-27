-- Gives every player the features of the setting "features"; a change of the setting reaches those who are here.
local given = {}   -- player -> the features this resource turned on for them

local function apply(player)
    local wanted = {}
    for name in tostring(get("features")):gmatch("%S+") do wanted[name] = true end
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
end

addEventHandler("onPlayerReady", function() apply(source) end)

addEventHandler("onSettingChange", function()
    for _, player in ipairs(getPlayers()) do
        if isPlayerReady(player) then apply(player) end
    end
end)

addEventHandler("onPlayerQuit", function() given[source] = nil end)
