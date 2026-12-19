-- The map's own content, made with the map editor (tools/map_editor.py, docs/mapy.md): the game's buildings and
-- furniture placed by the server's owner, ground cleared of the game's trees, plants and stones, the start of new
-- characters, named places, places where nothing may be built and signs with [E]. All of it is read from
-- data/rp_mapa/<map>.json when the resource starts (or with /mapa wczytaj) and goes with the resource.
--
-- A map with a terrain of its own (docs/mapy-duze.md) brings it in a resource the editor made (resources/mapa_<name>/):
-- setMapTerrain shows its pieces in every player's world instead of the game's valley, and the objects stand on it.
-- Otherwise the game's terrain stays and the file only says what stands on it. What a thing is made of in the file is
-- checked here, so a broken or foreign file places nothing wrong: what cannot be read is told in the log and left out.
local MAP = getServerMap()
local MOST = 4000             -- objects of one map file
local TERRAIN_START = MAP .. "-terrain-start.txt"  -- there while the start of MAP stands on a map's own terrain
local TEXT, LABEL = 300, 64   -- the longest sign's text and label (bytes)

local TYPES = { building = true, furniture = true, clear = true, remove = true, spawn = true, place = true,
    protect = true, marker = true }

local made = {}        -- what stands now: { buildings, furniture, markers = id -> text, zones = id -> name, covers }
local count = {}       -- type -> how many of the file were placed
local skipped = 0      -- objects of the file that were left out
local start            -- { x, y, z, yaw } of the map's start, or nil
local loaded = false   -- a map file was read
local refused          -- why the file was not read, for /mapa
local terrain          -- the resource of the map's own terrain while it is shown, or nil
local water            -- the height of that terrain's water, cm, or nil

local function forget()
    made = { buildings = {}, furniture = {}, markers = {}, zones = {}, covers = {}, reserved = {} }
    count, skipped, start, loaded, refused = {}, 0, nil, false, nil
end
forget()

local function finite(value, most)
    return type(value) == "number" and value == value and math.abs(value) <= (most or 1.0e7)
end

local function text(value, most)
    if type(value) ~= "string" or #value > most then return nil end
    return value
end

local function rowName(value)
    return type(value) == "string" and #value <= 64 and value:match("^[%w_]+$") and value or nil
end

-- the ground's height there: from the file, else from the map's terrain (getGroundZ); nil: not known
local function groundOf(object)
    if finite(object.z) then return object.z end
    local z = getGroundZ(object.x, object.y)
    return z or nil
end

-- what is built of a building: "all" (default), "frame" (the skeleton), "none" (the foundation) or a mask
local function builtOf(value)
    if value == nil or value == "all" then return math.maxinteger end
    if value == "frame" then return 1 end
    if value == "none" then return 0 end
    local mask = math.tointeger(value)
    return mask and mask >= 0 and mask or nil
end

local function note(kind)
    count[kind] = (count[kind] or 0) + 1
end

local function leaveOut(object, why)
    skipped = skipped + 1
    if skipped <= 20 then
        print("map " .. MAP .. ": object " .. tostring(object.id) .. " (" .. tostring(object.type) .. ") left out: " .. why)
    end
end

-- the game's things under this rectangle go out of the world (rp_gathering, as under a player's building)
local function cover(id, x, y, hx, hy, yaw)
    local name = "map " .. id
    local n = exports.rp_gathering:cover(name, x, y, hx, hy, yaw) or 0
    made.covers[#made.covers + 1] = name
    count.covered = (count.covered or 0) + n
    return n
end

local function reserve(area)
    made.reserved[#made.reserved + 1] = area
end

local PLACE = {}

function PLACE.building(object, id)
    local row, z, built = rowName(object.row), groundOf(object), builtOf(object.built)
    if not row then return "no row of the game's buildings" end
    if not z then return "no height (no z and no terrain of the map)" end
    if not built then return "what is built is not a mask" end
    local yaw = finite(object.yaw, 3600) and object.yaw or 0
    local fine, handle = pcall(createBuilding, row, object.x, object.y, z, yaw, built)
    if not fine or not handle then return "the server takes no more buildings" end
    made.buildings[#made.buildings + 1] = handle
    local hx, hy = finite(object.hx, 5000) and object.hx or 300, finite(object.hy, 5000) and object.hy or 300
    if object.clear ~= false then cover(id, object.x, object.y, hx + 100, hy + 100, yaw) end
    reserve({ x = object.x, y = object.y, hx = hx, hy = hy, yaw = yaw })
end

function PLACE.furniture(object)
    local row, z = rowName(object.row), groundOf(object)
    if not row then return "no row of the game's furniture" end
    if not z then return "no height (no z and no terrain of the map)" end
    local yaw = finite(object.yaw, 3600) and object.yaw or 0
    local fine, handle = pcall(createFurniture, row, object.x, object.y, z, yaw)
    if not fine or not handle then return "the server takes no more furniture" end
    made.furniture[#made.furniture + 1] = handle
    reserve({ x = object.x, y = object.y, radius = 100 })
end

function PLACE.clear(object, id)
    local hx, hy = object.hx, object.hy
    if not finite(hx, 5000) or not finite(hy, 5000) or hx <= 0 or hy <= 0 then return "half sizes 1..5000 cm" end
    cover(id, object.x, object.y, hx, hy, finite(object.yaw, 3600) and object.yaw or 0)
end

function PLACE.remove(object, id)
    local radius = finite(object.radius, 500) and object.radius > 0 and object.radius or 60
    cover(id, object.x, object.y, radius, radius, 0)
end

function PLACE.spawn(object)
    local z = groundOf(object)
    if not z then return "no height (no z and no terrain of the map)" end
    if start then return "a second start (the first one counts)" end
    start = { x = object.x, y = object.y, z = z + 110, yaw = finite(object.yaw, 3600) and object.yaw or 0 }
    if get("setStart") ~= false then
        if not exports.rp_characters:setStart(MAP, start) then return "the start was refused" end
        -- a start on the map's own terrain is no place in the game's valley: forgotten when the terrain goes (load)
        if terrain then fileWrite(TERRAIN_START, MAP) end
    end
end

function PLACE.place(object)
    local z, name = groundOf(object), text(object.name, LABEL)
    if not z then return "no height (no z and no terrain of the map)" end
    if not name or name == "" then return "no name (up to 64 bytes)" end
    if not finite(object.radius, 1.0e6) or object.radius <= 0 then return "no radius" end
    made.zones[createZone(object.x, object.y, z + 110, object.radius)] = name
end

function PLACE.protect(object)
    if finite(object.hx, 1.0e6) and finite(object.hy, 1.0e6) and object.hx > 0 and object.hy > 0 then
        reserve({ x = object.x, y = object.y, hx = object.hx, hy = object.hy,
            yaw = finite(object.yaw, 3600) and object.yaw or 0 })
    elseif finite(object.radius, 1.0e6) and object.radius > 0 then
        reserve({ x = object.x, y = object.y, radius = object.radius })
    else
        return "no radius nor half sizes"
    end
end

function PLACE.marker(object)
    local z, label, prompt, said = groundOf(object), text(object.label or "", LABEL), text(object.prompt or "", LABEL),
        text(object.text or "", TEXT)
    if not z then return "no height (no z and no terrain of the map)" end
    if not label or not prompt or not said then return "a label or prompt over 64 bytes, or a text over 300" end
    local use = finite(object.range, 1000) and object.range >= 0 and object.range or 250
    local show = finite(object.show, 20000) and object.show >= 0 and object.show or 3000
    if prompt == "" then use = 0 end
    local id = createWorldObject(object.x, object.y, z + 100, { label = label, prompt = prompt, useRange = use,
        showRange = show })
    if not id then return "the server takes no more objects" end
    made.markers[id] = said
end

local function clean()
    for _, name in ipairs(made.covers) do exports.rp_gathering:uncover(name) end
    for _, handle in ipairs(made.buildings) do destroyBuilding(handle) end
    for _, handle in ipairs(made.furniture) do destroyFurniture(handle) end
    for id in pairs(made.markers) do destroyWorldObject(id) end
    for id in pairs(made.zones) do destroyZone(id) end
    exports.rp_building:reserve("rp_mapa", {})
    forget()
end

-- the pieces of the map's own terrain, from the editor's manifest (data.terrain.manifest): -> { {file, solid} }
local function piecesOf(manifest)
    local pieces = {}
    if type(manifest) ~= "table" then return pieces end
    for _, chunk in ipairs(type(manifest.chunks) == "table" and manifest.chunks or {}) do
        if type(chunk) == "table" and type(chunk.file) == "string" then
            pieces[#pieces + 1] = { file = chunk.file, solid = true }
        end
    end
    if type(manifest.border) == "table" and type(manifest.border.file) == "string" then
        pieces[#pieces + 1] = { file = manifest.border.file, solid = true }
    end
    if type(manifest.water) == "table" and type(manifest.water.file) == "string" then
        pieces[#pieces + 1] = { file = manifest.water.file, solid = false }  -- water: no collision
    end
    return pieces
end

-- the map's own terrain on (true) or why not
local function showTerrain(data)
    local pieces = piecesOf(data.terrain.manifest)
    if type(data.terrain.resource) ~= "string" or #pieces == 0 then return "no resource or no pieces of the terrain" end
    local ok, why = setMapTerrain(data.terrain.resource, pieces, data.terrain.hideGameWorld ~= false)
    if not ok then return why end
    terrain = data.terrain.resource
    local sea = data.terrain.manifest.water
    water = type(sea) == "table" and tonumber(sea.z) or nil
    return true
end

local function fileName()
    local named = tostring(get("file") or "")
    return named ~= "" and named or (MAP .. ".json")
end

-- what the loaded map holds, in one line of the log
local function described()
    if not loaded then return "no map content for " .. MAP .. " (data/rp_mapa/" .. fileName() .. ")" end
    local parts = {}
    for _, kind in ipairs({ "building", "furniture", "clear", "remove", "spawn", "place", "protect", "marker" }) do
        parts[#parts + 1] = kind .. " " .. (count[kind] or 0)
    end
    return "the map " .. MAP .. (terrain and (" (terrain " .. terrain .. ")") or "") .. ": " .. table.concat(parts, ", ") ..
        "; " .. (count.covered or 0) .. " of the game's things cleared, " .. skipped .. " left out"
end

-- the place nearest the middle of the bounds (x0, y0, x1, y1) that one can stand on, a metre above the water
local function dryStart(bounds, water)
    local mx, my = (bounds[1] + bounds[3]) / 2, (bounds[2] + bounds[4]) / 2
    local reach = math.min(bounds[3] - bounds[1], bounds[4] - bounds[2]) / 2
    local lowest = water and water + 100 or -math.huge
    for ring = 0, 40 do
        local radius = reach * ring / 40
        local steps = ring == 0 and 1 or 8 + ring * 2
        for i = 0, steps - 1 do
            local angle = i / steps * 2 * math.pi
            local x, y = mx + math.cos(angle) * radius, my + math.sin(angle) * radius
            local z = getGroundZ(x, y)
            if z and z >= lowest and isWalkable(x, y) then return x, y end
        end
    end
    return mx, my
end

local function read()
    local path = fileName()
    if not fileExists(path) then return print(described()) end
    local content, why = fileRead(path)
    local data = content and fromJSON(content)
    if type(data) ~= "table" or data.format ~= 1 or type(data.objects) ~= "table" then
        refused = "pliku mapy data/rp_mapa/" .. path .. " nie da się odczytać"
        return print("the map file data/rp_mapa/" .. path .. " cannot be read: " .. tostring(why or "not a map file"))
    end
    if data.map ~= MAP then
        refused = "plik mapy data/rp_mapa/" .. path .. " jest dla mapy " .. tostring(data.map)
        return print("the map file data/rp_mapa/" .. path .. " is for " .. tostring(data.map) .. ", the server's is " .. MAP)
    end
    if type(data.terrain) == "table" then
        -- a map with a terrain of its own (docs/mapy-duze.md): first the terrain, then what stands on it (the server's
        -- ground is the terrain's now: getGroundZ answers of it)
        local shown = showTerrain(data)
        if shown ~= true then
            refused = "teren mapy z pliku data/rp_mapa/" .. path .. " nie został pokazany: " .. tostring(shown)
            return print("the terrain of the map file data/rp_mapa/" .. path .. " cannot be shown: " .. tostring(shown) ..
                         "; nothing of it is placed")
        end
    end
    -- the editor's layers that stay out of the server's world (drafts)
    local off = {}
    for _, layer in ipairs(type(data.layers) == "table" and data.layers or {}) do
        if type(layer) == "table" and layer.server == false and type(layer.id) == "string" then off[layer.id] = true end
    end
    loaded = true
    local seen = 0
    for index, object in ipairs(data.objects) do
        if type(object) ~= "table" then
            leaveOut({ id = index }, "not an object")
        elseif not off[object.layer] then
            seen = seen + 1
            local id = math.tointeger(object.id) or index
            if seen > MOST then
                leaveOut(object, "more than " .. MOST .. " objects")
            elseif not TYPES[object.type] then
                leaveOut(object, "no such type")
            elseif not finite(object.x) or not finite(object.y) then
                leaveOut(object, "no place (x, y in centimetres)")
            else
                local problem = PLACE[object.type](object, id)
                if problem then leaveOut(object, problem) else note(object.type) end
            end
        end
    end
    -- a map of its own terrain without a start: dry ground nearest the middle of the terrain (the game's start is in
    -- a valley that is gone)
    local manifest = terrain and type(data.terrain.manifest) == "table" and data.terrain.manifest
    local bounds = manifest and manifest.bounds
    if not start and type(bounds) == "table" and finite(bounds[1]) and finite(bounds[2]) and finite(bounds[3]) and
            finite(bounds[4]) then
        local water = type(manifest.water) == "table" and finite(manifest.water.z) and manifest.water.z or nil
        local x, y = dryStart(bounds, water)
        local problem = PLACE.spawn({ x = x, y = y, yaw = 0 })
        print("the map " .. MAP .. " has no start: dry ground near the middle of its terrain at " .. math.floor(x) ..
              ", " .. math.floor(y) .. (problem and (", refused: " .. problem) or ""))
    end
    exports.rp_building:reserve("rp_mapa", made.reserved)
    print(described())
end

-- whether the player, with a character, stands away from the map's own terrain (in the game's valley, which their
-- client hides once the terrain stands: no ground under them)
local function offTerrain(player)
    if not terrain or not start or not exports.rp_characters:getCharacterId(player) then return false end
    local x, y, z = getPlayerPosition(player)
    if not x then return false end
    local ground = getGroundZ(x, y)
    return not ground or math.abs(z - (ground + 110)) > 500
end

local function toStart(player)
    spawnPlayer(player, { x = start.x, y = start.y, z = start.z, yaw = start.yaw })
end

-- players in the world who do not stand on the map's terrain now: to the map's start. Their client puts them there
-- after the terrain stands.
local function moveOnTerrain()
    local moved = 0
    for _, player in ipairs(getPlayers()) do
        if offTerrain(player) then
            toStart(player)
            moved = moved + 1
        end
    end
    if moved > 0 then print("the map's own terrain is on: " .. moved .. " player(s) to the map's start") end
end

-- a character that comes back where it last stood: that may be in the valley, gone with a terrain of the map's own
local justMoved = {}  -- players moved in the last 10 s: a start that is no good is not tried again and again
addEventHandler("onPlayerSpawn", function()
    local player = source
    setTimer(function()
        if not isElement(player) or justMoved[player] or not offTerrain(player) then return end
        justMoved[player] = true
        setTimer(function() justMoved[player] = nil end, 10000, 1)
        print("the map's own terrain: " .. getPlayerName(player) .. " stood off it, to the map's start")
        toStart(player)
    end, 500, 1)
end)
addEventHandler("onPlayerQuit", function() justMoved[source] = nil end)

-- Nobody swims in the map's water: its seabed runs out 3 km past the map and the game does not know it is water. A
-- character that wades in up to the chest goes back where it last stood dry.
local dry, pulled = {}, {}  -- player -> where it last stood dry; players just pulled back
setTimer(function()
    if not water then return end
    for _, player in ipairs(getPlayers()) do
        local x, y, z = getPlayerPosition(player)
        if x and exports.rp_characters:getCharacterId(player) and not isPlayerDead(player) then
            if z >= water + 100 then  -- (its ground is above the water: a character stands about a metre over its ground)
                dry[player] = { x = x, y = y, z = z, yaw = getPlayerRotation(player) or nil }
            elseif z < water - 30 and not pulled[player] then
                local back = dry[player] or start
                if back then
                    pulled[player] = true
                    setTimer(function() pulled[player] = nil end, 2000, 1)
                    print("the map's water: " .. getPlayerName(player) .. " went too deep, back to dry ground")
                    exports.rp_chat:notice(player, "Za głęboko: nie da się tu pływać. Wracasz na brzeg.")
                    spawnPlayer(player, { x = back.x, y = back.y, z = back.z, yaw = back.yaw })
                end
            end
        end
    end
end, 500, 0)
addEventHandler("onPlayerQuit", function() dry[source], pulled[source] = nil, nil end)

-- the map file again: what stood goes, the file's things are placed; a terrain the file no longer has goes too (the same
-- terrain again changes nothing in the players' worlds)
local function load()
    clean()
    local before = terrain
    terrain, water = nil, nil
    read()
    if before and not terrain then setMapTerrain(false) end
    editorTerrain(terrain, water)
    if terrain and terrain ~= before then moveOnTerrain() end
    -- the start stood on a terrain that is gone: the game's start again, unless the file gave one now
    if not terrain and fileExists(TERRAIN_START) then
        if not start or get("setStart") == false then
            exports.rp_characters:clearStart(MAP)
            print("the start of " .. MAP .. " stood on the map's own terrain: forgotten, the game's start again")
        end
        fileDelete(TERRAIN_START)
    end
end

addEventHandler("onPlayerEnterZone", function(zone)
    if made.zones[zone] then exports.rp_ui:setPlace(source, made.zones[zone]) end
end)
addEventHandler("onPlayerLeaveZone", function(zone)
    if made.zones[zone] then exports.rp_ui:setPlace(source, "") end
end)
addEventHandler("onPlayerInteract", function(object)
    local said = made.markers[object]
    if said and said ~= "" then exports.rp_chat:notice(source, said) end
end)

-- /mapa: what the map holds and what it says of this place; /mapa wczytaj: the file again (after the editor saved it)
addCommandHandler("mapa", function(player, _, what)
    if not exports.rp_characters:getCharacterId(player) then return end
    if not hasPermission(player, "rp.map") then return exports.rp_chat:notice(player, "Nie masz do tego uprawnień.") end
    if what == "wczytaj" then
        load()
        exports.rp_chat:notice(player, "Mapa wczytana ponownie.")
    end
    local x, y = getPlayerPosition(player)
    local n = 0
    for _, kind in pairs(count) do n = n + kind end
    local here = x and exports.rp_building:isProtected(x, y, 50) and "tu nie wolno budować" or "tu wolno budować"
    exports.rp_chat:notice(player, loaded and ("Mapa " .. MAP .. ": " .. (n - (count.covered or 0)) .. " obiektów, " ..
        (count.covered or 0) .. " usuniętych rzeczy gry, pominięto " .. skipped .. "; " .. here .. ".")
        or ((refused and ("Mapa niewczytana: " .. refused) or ("Brak pliku mapy data/rp_mapa/" .. fileName())) ..
            "; " .. here .. "."))
end)

addEventHandler("onResourceStop", function() clean() end)

-- for the rest of the gamemode: the map's start on this map, or nil
function getStart()
    return start and { x = start.x, y = start.y, z = start.z, yaw = start.yaw } or nil
end

load()
