-- Shaping a map's own terrain in the game (docs/mapy.md, "Shaping the terrain in the game"): /teren gives a brush to the
-- staff (rp.map). It works on the ground some metres in front of the character; every stroke shows at once in everybody's
-- world and is kept in data/rp_mapa/<map>.teren.json. The valley itself cannot be shaped, only a terrain of the map's own.
local MAP = getServerMap()
local FILE = MAP .. ".teren.json"
local MOST = 4000                      -- strokes (the server's most)
local RADII = { 200, 400, 800, 1600, 3200 }
local STRENGTHS = { 25, 50, 100, 200, 400 }
local GROUNDS = {   -- the game's grounds: { name for editTerrain, how it is called }
    { "BirchGrass", "trawa brzozowa" }, { "BirchForest", "las brzozowy" }, { "MapleGrass", "trawa klonowa" },
    { "MapleForest", "las klonowy" }, { "PineGrass", "trawa sosnowa" }, { "PineForest", "las sosnowy" },
    { "Mud", "błoto" }, { "Soil", "ziemia" }, { "PlowedSand", "zaorany piach" },
    { "Sand", "piach" }, { "Snow_A", "śnieg" }, { "Snow_B", "śnieg ubity" } }

local strokes = {}     -- what was done, in order: { op, x, y, radius, amount }
local hands = {}       -- player -> { radius = index, strength = index, ahead = cm, level = height to flatten to }
local own = false      -- the map has a terrain of its own now
local resource         -- ... of this resource: strokes of another terrain are not put on it
local water            -- the height of its water, cm, or nil
local SHORE = 15       -- cm: no ground is flattened this near the water's level (the two would flicker, as the export says)

local function save()
    fileWrite(FILE, toJSON({ format = 1, map = MAP, terrain = resource, strokes = strokes }))
end

-- after main.lua has shown (or not) the map's terrain: its strokes go on it
local put            -- defined below: the brush given or taken
function editorTerrain(name, sea)
    own, resource, strokes, water = name ~= nil, name, {}, sea
    if not own then
        for player in pairs(hands) do put(player, false) end
        return
    end
    if not fileExists(FILE) then return end
    local content = fileRead(FILE)
    local data = content and fromJSON(content)
    if type(data) ~= "table" or data.format ~= 1 or type(data.strokes) ~= "table" then
        return print("the strokes in data/rp_mapa/" .. FILE .. " cannot be read")
    end
    if data.terrain ~= name then
        return print("the strokes in data/rp_mapa/" .. FILE .. " are of another terrain: left out")
    end
    local fine, why = setTerrainEdits(data.strokes)
    if not fine then return print("the strokes in data/rp_mapa/" .. FILE .. " cannot be put on the terrain: " .. tostring(why)) end
    strokes = data.strokes
    print("the map " .. MAP .. ": " .. #strokes .. " stroke(s) on its terrain")
end

local function said(player)
    local hand = hands[player]
    exports.rp_ui:setTask(player, "Teren: ↑ podnieś, ↓ obniż, → wyrównaj, ← cofnij, PgUp/PgDn promień " ..
        math.floor(RADII[hand.radius] / 100) .. " m, Home/End siła " .. STRENGTHS[hand.strength] ..
        " cm, Insert maluj: " .. GROUNDS[hand.ground][2] .. " (Delete inny), /teren wszystko, /teren kończy")
end

-- where the brush is: `ahead` in front of the character, far enough that it stands beside it
local function aim(player, hand)
    local x, y, z = getPlayerPosition(player)
    local yaw = math.rad(getPlayerRotation(player) or 0)
    local ahead = RADII[hand.radius] + 200
    return x + math.cos(yaw) * ahead, y + math.sin(yaw) * ahead, z
end

-- whoever stands where the ground came up is put on it
local function lift(x, y, radius)
    for _, player in ipairs(getPlayers()) do
        local px, py, pz = getPlayerPosition(player)
        if px and (px - x) ^ 2 + (py - y) ^ 2 < radius ^ 2 then
            local ground = getGroundZ(px, py)
            if ground and pz < ground + 60 then
                spawnPlayer(player, { x = px, y = py, z = ground + 110, yaw = getPlayerRotation(player) or 0 })
            end
        end
    end
end

local function stroke(player, op, sign)
    local hand = hands[player]
    if not hand or not own or isPlayerDead(player) then return end
    if not getPlayerPosition(player) then return end   -- not in the world yet
    local x, y, z = aim(player, hand)
    local amount, ground
    if op == "paint" or op == "cover" then
        ground = GROUNDS[hand.ground][1]
    elseif op == "raise" then
        amount = sign * STRENGTHS[hand.strength]
    else
        amount = z - 110   -- flat at the height the character stands on
        if water and math.abs(amount - water) < SHORE then amount = water + (amount >= water and SHORE or -SHORE) end
    end
    local one = { op = op, x = math.floor(x), y = math.floor(y), radius = RADII[hand.radius],
                  amount = amount and math.floor(amount), ground = ground }
    if #strokes >= MOST then return exports.rp_chat:notice(player, "Za dużo pociągnięć pędzla.") end
    local fine, why = editTerrain(one)
    if not fine then return exports.rp_chat:notice(player, "Tu się nie da: " .. tostring(why) .. ".") end
    strokes[#strokes + 1] = one
    save()
    lift(one.x, one.y, one.radius)
end

local function undo(player)
    if not hands[player] or #strokes == 0 then return end
    local last = table.remove(strokes)
    local fine, why = setTerrainEdits(strokes)
    if not fine then
        strokes[#strokes + 1] = last
        return exports.rp_chat:notice(player, "Nie udało się cofnąć: " .. tostring(why) .. ".")
    end
    save()
    lift(last.x, last.y, last.radius)
end

local function step(player, field, list, by)
    local hand = hands[player]
    if not hand then return end
    hand[field] = math.max(1, math.min(#list, hand[field] + by))
    said(player)
end

local KEYS = {
    arrow_u = function(player) stroke(player, "raise", 1) end,
    arrow_d = function(player) stroke(player, "raise", -1) end,
    arrow_r = function(player) stroke(player, "flatten") end,
    arrow_l = undo,
    insert = function(player) stroke(player, "paint") end,
    delete = function(player)
        local hand = hands[player]
        if not hand then return end
        hand.ground = hand.ground % #GROUNDS + 1
        said(player)
    end,
    pgup = function(player) step(player, "radius", RADII, 1) end,
    pgdn = function(player) step(player, "radius", RADII, -1) end,
    home = function(player) step(player, "strength", STRENGTHS, 1) end,
    ["end"] = function(player) step(player, "strength", STRENGTHS, -1) end,
}

function put(player, on)
    if not on then
        if not hands[player] then return end
        hands[player] = nil
        for key, fn in pairs(KEYS) do unbindKey(player, key, "down", fn) end
        return exports.rp_ui:setTask(player, "")
    end
    hands[player] = { radius = 3, strength = 3, ground = 1 }
    for key, fn in pairs(KEYS) do bindKey(player, key, "down", fn) end
    said(player)
end

addCommandHandler("teren", function(player, _, what)
    if not exports.rp_characters:getCharacterId(player) then return end
    if not hasPermission(player, "rp.map") then return exports.rp_chat:notice(player, "Nie masz do tego uprawnień.") end
    if what == "wszystko" then   -- the chosen ground on the whole terrain (← takes it back)
        if not hands[player] then return exports.rp_chat:notice(player, "Najpierw /teren.") end
        return stroke(player, "cover")
    end
    if hands[player] then return put(player, false) end
    if not own then
        return exports.rp_chat:notice(player, "Ta mapa nie ma własnego terenu: doliny gry nie da się kształtować.")
    end
    put(player, true)
end)

addEventHandler("onPlayerQuit", function() hands[source] = nil end)
addEventHandler("onResourceStop", function()
    for player in pairs(hands) do put(player, false) end
end)
