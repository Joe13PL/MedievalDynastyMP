-- Villagers of the crossroads (Rozstaje): each has a route of points on the ground the players went along, and a pause at
-- each. The server does not know the ground, so the routes are short and flat; to add one, walk it and write down the points
-- (getPlayerPosition). Heights are the ones written here.
local ROUTES = {
    {
        name = "Starszy Wędrowiec", body = "male", age = 58, speed = 95, pause = { 4, 9 }, tag = "#c9b27c",
        route = { { 39390, 12010, 6796 }, { 39560, 12040, 6796 }, { 39560, 12160, 6796 }, { 39400, 12150, 6796 } },
    },
    {
        name = "Młoda Wieśniaczka", body = "female", age = 21, speed = 120, pause = { 2, 6 }, tag = "#c9b27c",
        route = { { 39300, 11980, 6796 }, { 39330, 12120, 6796 }, { 39450, 12200, 6796 } },
    },
    {
        name = "Młody Pastuch", body = "male", age = 18, speed = 220, pause = { 1, 3 }, tag = "#c9b27c",
        route = { { 39480, 11960, 6796 }, { 39620, 11990, 6796 }, { 39500, 12090, 6796 } },
    },
}

local figures = {}   -- npc -> { spec = , at = index of the point it walks to }

local function pause(spec)
    return math.floor((spec.pause[1] + math.random() * (spec.pause[2] - spec.pause[1])) * 1000)
end

local function go(npc)
    local figure = figures[npc]
    if not figure then return end
    figure.at = figure.at % #figure.spec.route + 1
    local p = figure.spec.route[figure.at]
    walkNpc(npc, p[1], p[2], p[3], figure.spec.speed)
end

addEventHandler("onNpcArrive", function()
    local npc = source
    local figure = figures[npc]
    if not figure then return end
    setTimer(function()
        if figures[npc] then go(npc) end
    end, pause(figure.spec), 1)
end)

local function start()
    if tostring(get("enabled")) ~= "true" then return end
    local range = math.max(0, math.min(10000, tonumber(get("nametagRange")) or 1500))
    for _, spec in ipairs(ROUTES) do
        local first = spec.route[1]
        local npc, why = createNpc(spec.name, first[1], first[2], first[3], 0)
        if npc then
            figures[npc] = { spec = spec, at = 1 }
            exports.rp_characters:dress(npc, { body = spec.body, creator = { age = spec.age } })
            if range > 0 then setPlayerNametag(npc, spec.name, { color = spec.tag, range = range }) end
            go(npc)
        else
            print("rp_npc: " .. spec.name .. ": " .. tostring(why))
        end
    end
end

start()
-- the figures go with the resource (createNpc); only what this one keeps is forgotten
addEventHandler("onResourceStop", function() figures = {} end)
