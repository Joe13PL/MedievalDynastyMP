-- Villagers of the crossroads (Rozstaje): each has a route of points and a pause at each. With the ground of the map
-- (docs/lua.md, "Map terrain") they find their own way between the points and stand on the ground; without it they walk
-- in straight lines at the heights written here, so then the routes are short and flat (to add one, walk it and write
-- down the points with getPlayerPosition). A villager with `wander` has no route: it goes to places near its first point.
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
    {
        name = "Stara Zielarka", body = "female", age = 63, speed = 85, pause = { 5, 12 }, tag = "#c9b27c",
        route = { { 39400, 12100, 6796 } }, wander = 4000,
    },
}

local figures = {}   -- npc -> { spec = , at = index of the point it walks to }

local function pause(spec)
    return math.floor((spec.pause[1] + math.random() * (spec.pause[2] - spec.pause[1])) * 1000)
end

local function go(npc)
    local figure = figures[npc]
    if not figure then return end
    local spec = figure.spec
    local p
    if spec.wander and getGroundZ(spec.route[1][1], spec.route[1][2]) then
        for _ = 1, 20 do  -- a place near the home that can be stood on
            local angle, far = math.random() * 2 * math.pi, 500 + math.random() * (spec.wander - 500)
            local x, y = spec.route[1][1] + math.cos(angle) * far, spec.route[1][2] + math.sin(angle) * far
            if isWalkable(x, y) then
                p = { x, y }
                break
            end
        end
    end
    if not p then
        figure.at = figure.at % #spec.route + 1
        p = spec.route[figure.at]
    end
    if getGroundZ(p[1], p[2]) then
        local ok, why = walkNpcTo(npc, p[1], p[2], spec.speed)
        if not ok then  -- no way there: try another point after the pause
            setTimer(function() if figures[npc] then go(npc) end end, pause(spec), 1)
        end
    else
        walkNpc(npc, p[1], p[2], p[3] or 6796, spec.speed)
    end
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
        local ground = getGroundZ(first[1], first[2])
        local npc, why = createNpc(spec.name, first[1], first[2], ground and ground + 110 or first[3], 0)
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
