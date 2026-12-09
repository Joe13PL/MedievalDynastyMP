-- Building. What may be placed and built is decided here; the platform keeps the buildings in everybody's world and
-- hands over the end of a placing (onPlayerPlace) after checking that it was asked for and is near the character.
-- A part's materials may be brought a few at a time, as in the game: many of them weigh more than one character can
-- carry. What is brought waits on the site; when it is all there the part is built. Each time is one transaction:
-- the materials taken with what the site holds of them, or with the part built, the hammer's wear and the technology
-- it teaches, so none of them happens without the others.
local MENU, SITE = "ui/build.rml", "ui/site.rml"
local MAP = getServerMap()
local FILE = "buildings.json"
local MOST_OPERATIONS = 64

local catalog = {}    -- row -> { row, name, tech, points, hx, hy, parts = { { bit, name, needs = { { item, count } } } },
                      --          full = the mask of a finished one }
local sites = {}      -- number -> { number, kind = catalog entry, x, y, z, yaw, built, character, owner, handle, object,
                      --             stock = bit -> item -> brought, claimed = bit -> player, writing,
                      --             closed = only its household builds and works there, members = character -> name }
local byObject = {}   -- the world's object -> site
local nextNumber      -- nil until the database has said which are taken
local furnitureMenu = false   -- rp_furniture is there: the menu offers the way to it
local fieldMenu = false       -- rp_farming has the game's field plants: the menu offers marking out a field, and the
                              -- farm buildings ask the farming points its work gives
local placing = {}    -- player -> row
local menus = {}      -- player -> { selected, group, message }
local windows = {}    -- player -> { site, confirm, message, household = the household is shown }
local jobs = {}       -- player -> { site, part, left, writing }

dbMigrate({
    "CREATE TABLE rp_buildings(id INTEGER PRIMARY KEY, map VARCHAR(16) NOT NULL, kind VARCHAR(64) NOT NULL, " ..
        "x REAL NOT NULL, y REAL NOT NULL, z REAL NOT NULL, yaw REAL NOT NULL, built BIGINT NOT NULL, " ..
        "`character` INTEGER NOT NULL, owner VARCHAR(64) NOT NULL, at INTEGER NOT NULL)",
    -- what has been brought for a part that is not built yet (part: its bit)
    "CREATE TABLE rp_building_stock(building INTEGER NOT NULL, part BIGINT NOT NULL, item VARCHAR(64) NOT NULL, " ..
        "amount INTEGER NOT NULL, PRIMARY KEY(building, part, item))",
    -- 1: only the owner and the household build and work there
    "ALTER TABLE rp_buildings ADD COLUMN closed INTEGER NOT NULL DEFAULT 0",
    -- the household: characters the owner let in (they build, place furniture and open the chests inside)
    "CREATE TABLE rp_building_members(building INTEGER NOT NULL, `character` INTEGER NOT NULL, " ..
        "name VARCHAR(64) NOT NULL, PRIMARY KEY(building, `character`))",
})

local function number(name, least, most, otherwise)
    local value = tonumber(get(name)) or otherwise
    if value ~= value then return otherwise end
    return math.max(least, math.min(most, value))
end

local function able(player)
    return isElement(player) and isPlayerSpawned(player) and not isPlayerDead(player)
end

local function idOf(player)
    return exports.rp_characters:getCharacterId(player)
end

local function tell(player, text)
    if isElement(player) then exports.rp_chat:notice(player, text) end
end

-- at most `most` bytes, never half a letter
local function cut(text, most)
    while #text > most do text = text:sub(1, utf8.offset(text, -1) - 1) end
    return text
end

-- ---- the catalog ----
local ITEMS = exports.rp_inventory:describeItems()
local here = {}   -- the game's item -> the gamemode's name of it
for name, item in pairs(ITEMS) do here[item.game or name] = name end

local function nameOfItem(item)
    return ITEMS[item] and ITEMS[item].name or item
end

-- the catalog's materials in the gamemode's names: { { item, count } }; nil when one is unknown
local function materials(list)
    local out = {}
    for _, entry in ipairs(type(list) == "table" and list or {}) do
        local item = type(entry) == "table" and here[entry[1]]
        local count = item and math.tointeger(entry[2])
        if not count or count < 1 or count > 1000 then return nil end
        out[#out + 1] = { item, count }
    end
    return out
end

local function entryOf(one)
    if type(one) ~= "table" or type(one.row) ~= "string" or not one.row:match("^[%w_]+$") or #one.row > 64 then return end
    local technology, half = one.tech, one.half
    if type(technology) ~= "table" or not exports.rp_skills:technologyName(technology[1]) or type(half) ~= "table" then
        return
    end
    local hx, hy = tonumber(half[1]), tonumber(half[2])
    if not hx or not hy or hx < 50 or hy < 50 or hx > 3000 or hy > 3000 then return end
    local skeleton = materials(one.skeleton)
    if not skeleton or type(one.parts) ~= "table" then return end
    local entry = { row = one.row, name = NAMES[one.row] or one.row, tech = technology[1],
        points = math.max(0, math.tointeger(technology[2]) or 0), hx = hx, hy = hy,
        parts = { { bit = 1, name = SKELETON_NAME, needs = skeleton } }, full = 1, workshops = {} }
    -- what its craftsman makes in the game: finished, it is the workshops that make that
    if type(one.makes) == "table" and #one.makes <= 500 then
        for _, workshop in ipairs(exports.rp_crafting:workshopsFor(one.makes)) do
            if not (WITHOUT[one.row] and WITHOUT[one.row][workshop.id]) then
                entry.workshops[#entry.workshops + 1] = workshop
            end
        end
    end
    local counted, seen = {}, {}
    for _, part in ipairs(one.parts) do
        local socket = type(part) == "table" and math.tointeger(part.socket)
        local needs = socket and materials(part.needs)
        -- 61 at most: the mask of what is built stays a positive number in the database (the game's have 21 parts)
        if not needs or socket < 0 or socket > 61 or seen[socket] then return end
        seen[socket] = true
        local kind = PART_NAMES[part.kind] and part.kind or "other"
        counted[kind] = (counted[kind] or 0) + 1
        local bit = 2 << socket
        entry.parts[#entry.parts + 1] = { bit = bit, name = PART_NAMES[kind] .. " " .. counted[kind], needs = needs }
        entry.full = entry.full | bit
    end
    return entry
end

local function load()
    if not fileExists(FILE) then return end
    local text, why = fileRead(FILE)
    local data = text and fromJSON(text)
    if type(data) ~= "table" or data.format ~= 1 or type(data.buildings) ~= "table" then
        return print("the buildings in " .. FILE .. " cannot be read: " .. tostring(why or "not buildings"))
    end
    local count, skipped = 0, 0
    for _, one in ipairs(data.buildings) do
        local entry = entryOf(one)
        if entry and not catalog[entry.row] then
            catalog[entry.row] = entry
            count = count + 1
        else
            skipped = skipped + 1
        end
    end
    print("the game's buildings: " .. count .. (skipped > 0 and " (" .. skipped .. " cannot be used here)" or ""))
    local working = {}
    for row, entry in pairs(catalog) do
        if #entry.workshops > 0 then
            local names = {}
            for i, workshop in ipairs(entry.workshops) do names[i] = workshop.name end
            working[#working + 1] = row .. " (" .. table.concat(names, ", ") .. ")"
        end
    end
    table.sort(working)
    if #working > 0 then print("buildings that work as workshops: " .. table.concat(working, "; ")) end
end

local function progressOf(site)
    local done = 0
    for _, part in ipairs(site.kind.parts) do
        if site.built & part.bit ~= 0 then done = done + 1 end
    end
    return done, #site.kind.parts
end

local function finished(site)
    return site.built & site.kind.full == site.kind.full
end

-- ---- the ground ----
-- the corners of a rectangle turned by yaw (degrees), with `more` around it
local function corners(x, y, hx, hy, yaw, more)
    local turn = math.rad(yaw)
    local c, s = math.cos(turn), math.sin(turn)
    local out = {}
    for i, side in ipairs({ { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 } }) do
        local a, b = side[1] * (hx + more), side[2] * (hy + more)
        out[i] = { x + a * c - b * s, y + a * s + b * c }
    end
    return out
end

-- separating axes: two turned rectangles overlap unless an edge of one has them apart
local function overlap(one, other)
    for _, shape in ipairs({ one, other }) do
        for i = 1, 4 do
            local a, b = shape[i], shape[i % 4 + 1]
            local nx, ny = b[2] - a[2], a[1] - b[1]
            local function span(points)
                local low, high = math.huge, -math.huge
                for _, p in ipairs(points) do
                    local at = p[1] * nx + p[2] * ny
                    low, high = math.min(low, at), math.max(high, at)
                end
                return low, high
            end
            local low1, high1 = span(one)
            local low2, high2 = span(other)
            if high1 < low2 or high2 < low1 then return false end
        end
    end
    return true
end

-- how far a point is from a turned rectangle (0 inside it)
local function distanceTo(x, y, site, hx, hy)
    local turn = math.rad(site.yaw)
    local dx, dy = x - site.x, y - site.y
    local a = dx * math.cos(turn) + dy * math.sin(turn)
    local b = -dx * math.sin(turn) + dy * math.cos(turn)
    local over, aside = math.max(0, math.abs(a) - hx), math.max(0, math.abs(b) - hy)
    return math.sqrt(over * over + aside * aside)
end

-- ground other resources keep for themselves (the map's own buildings, rp_mapa): owner -> { { x, y, radius } or
-- { x, y, hx, hy, yaw } }
local reserved = {}

local function protected(entry, x, y, yaw)
    for _, areas in pairs(reserved) do
        for _, area in ipairs(areas) do
            if area.radius then
                if distanceTo(area.x, area.y, { x = x, y = y, yaw = yaw }, entry.hx, entry.hy) <= area.radius then
                    return true
                end
            elseif overlap(corners(x, y, entry.hx, entry.hy, yaw, 0), corners(area.x, area.y, area.hx, area.hy, area.yaw, 0)) then
                return true
            end
        end
    end
    local text = tostring(get("protect" .. MAP:sub(1, 1):upper() .. MAP:sub(2)) or "")
    for part in text:gmatch("[^;]+") do
        local px, py, radius = part:match("^%s*(%S+)%s+(%S+)%s+(%S+)%s*$")
        px, py, radius = tonumber(px), tonumber(py), tonumber(radius)
        if px and py and radius and distanceTo(px, py, { x = x, y = y, yaw = yaw }, entry.hx, entry.hy) <= radius then
            return true
        end
    end
    return false
end

local function crowded(entry, x, y, yaw)
    local spacing = number("spacing", 0, 10000, 100)
    local mine = corners(x, y, entry.hx, entry.hy, yaw, spacing / 2)
    for _, site in pairs(sites) do
        if overlap(mine, corners(site.x, site.y, site.kind.hx, site.kind.hy, site.yaw, spacing / 2)) then return true end
    end
    return false
end

local function ownedBy(character)
    local count = 0
    for _, site in pairs(sites) do
        if site.character == character then count = count + 1 end
    end
    return count
end

local function total()
    local count = 0
    for _ in pairs(sites) do count = count + 1 end
    return count
end

-- the kind of technology points a building asks for here. The game asks farming points for its farm buildings; only
-- work on a field gives them (rp_farming): without fields, or when the setting farmingTechnology says so, they ask
-- for others.
local function technologyOf(entry)
    if entry.tech ~= "farming" then return entry.tech end
    local instead = tostring(get("farmingTechnology"))
    if instead == "farming" and not fieldMenu then return "building" end
    return exports.rp_skills:technologyName(instead) and instead or "building"
end

-- why this character may not have one more of that kind; nil when it may
local function barred(player, entry)
    local character = idOf(player)
    if not character then return "Nie możesz teraz budować." end
    if tostring(get("technology")) ~= "false" then
        local kind = technologyOf(entry)
        local points = exports.rp_skills:technology(player, kind)
        if not points or points < entry.points then
            return "Za mało punktów technologii (" .. exports.rp_skills:technologyName(kind) .. " " .. entry.points ..
                ")."
        end
    end
    if ownedBy(character) >= number("maxPerPlayer", 0, 1000, 5) then return "Masz już najwięcej budynków, ile można." end
    if total() >= number("maxPerServer", 0, 2000, 500) then return "Na świecie stoi już za dużo budynków." end
end

-- "Kowadło, Piec hutniczy"
local function workshopNames(entry)
    local names = {}
    for i, workshop in ipairs(entry.workshops) do names[i] = workshop.name end
    return table.concat(names, ", ")
end

-- where the work of a finished building is done from: its middle, and as far as its corners and building's reach
local function workSpot(site)
    return site.x, site.y, site.z + 120,
        math.sqrt(site.kind.hx ^ 2 + site.kind.hy ^ 2) + number("buildReach", 50, 10000, 500)
end

-- ---- what stands in the world ----
local function marker(site)
    if site.object then
        byObject[site.object] = nil
        destroyWorldObject(site.object)
        site.object = nil
    end
    local done, all = progressOf(site)
    local complete = finished(site)
    local object = createWorldObject(site.x, site.y, site.z + 120, {
        label = complete and "" or cut("Plac budowy: " .. site.kind.name, 64),
        prompt = cut(complete and ((#site.kind.workshops > 0 and "Pracuj: " or "") .. site.kind.name ..
                " (" .. site.owner .. ")")
            or ("Buduj: " .. site.kind.name .. " (" .. done .. "/" .. all .. ")"), 64),
        -- from the middle, and only where building reaches from whichever side: what is offered can be done
        useRange = math.floor(math.min(1000, math.min(site.kind.hx, site.kind.hy) + number("buildReach", 50, 10000, 500))),
        -- a finished one gives way to what stands in it: its chests, beds and workshops
        showRange = complete and 700 or 2500, fallback = complete })
    if object then
        site.object = object
        byObject[object] = site
    end
end

local function cover(site)
    exports.rp_gathering:cover("building " .. site.number, site.x, site.y, site.kind.hx, site.kind.hy, site.yaw)
end

local function stand(site)
    site.handle = createBuilding(site.kind.row, site.x, site.y, site.z, site.yaw, site.built)
    if not site.handle then return print("too many buildings: " .. site.number .. " is not shown") end
    marker(site)
    cover(site)
end

local function readSites()
    dbQuery("SELECT COALESCE(MAX(id), 0) AS last FROM rp_buildings", function(ok, rows)
        if not ok then return print("cannot read the buildings: " .. rows) end
        local last = rows[1].last
        dbQuery("SELECT id, kind, x, y, z, yaw, built, `character`, owner, closed FROM rp_buildings WHERE map = ? " ..
            "ORDER BY id",
            { MAP }, function(read, found)
                if not read then return print("cannot read the buildings: " .. found) end
                local unknown = 0
                for _, row in ipairs(found) do
                    local entry = catalog[row.kind]
                    if entry then
                        sites[row.id] = { number = row.id, kind = entry, x = row.x, y = row.y, z = row.z,
                            yaw = row.yaw, built = row.built, character = row.character, owner = row.owner,
                            stock = {}, claimed = {}, closed = row.closed ~= 0, members = {} }
                    else
                        unknown = unknown + 1
                    end
                end
                if unknown > 0 then
                    print(unknown .. " buildings are of kinds the catalog does not have: they are not shown")
                end
                dbQuery("SELECT building, part, item, amount FROM rp_building_stock", function(got, kept)
                    if not got then return print("cannot read what was brought to the buildings: " .. kept) end
                    for _, one in ipairs(kept) do
                        local site = sites[one.building]
                        if site then
                            site.stock[one.part] = site.stock[one.part] or {}
                            site.stock[one.part][one.item] = one.amount
                        end
                    end
                    dbQuery("SELECT building, `character`, name FROM rp_building_members", function(found, rows)
                        if not found then return print("cannot read the households: " .. rows) end
                        for _, one in ipairs(rows) do
                            local site = sites[one.building]
                            if site then site.members[one.character] = one.name end
                        end
                        for _, site in pairs(sites) do stand(site) end
                        nextNumber = last + 1
                    end)
                end)
            end)
    end)
end

-- ---- the menu ----
local function sum(entry)
    local counted, order = {}, {}
    for _, part in ipairs(entry.parts) do
        for _, need in ipairs(part.needs) do
            if not counted[need[1]] then
                counted[need[1]] = 0
                order[#order + 1] = need[1]
            end
            counted[need[1]] = counted[need[1]] + need[2]
        end
    end
    local out = {}
    for i, item in ipairs(order) do out[i] = nameOfItem(item) .. " " .. counted[item] end
    return table.concat(out, ", ")
end

local function groupsHere()
    local out, listed = {}, {}
    for _, group in ipairs(GROUPS) do
        local rows = {}
        for _, row in ipairs(group.rows) do
            if catalog[row] then
                rows[#rows + 1] = row
                listed[row] = true
            end
        end
        if #rows > 0 then out[#out + 1] = { id = group.id, name = group.name, rows = rows } end
    end
    local others = {}
    for row in pairs(catalog) do
        if not listed[row] then others[#others + 1] = row end
    end
    table.sort(others)
    if #others > 0 then out[#out + 1] = { id = "other", name = "Inne", rows = others } end
    return out
end

local function menuData(player, state)
    local groups, current = {}, nil
    local all = groupsHere()
    for _, group in ipairs(all) do
        groups[#groups + 1] = { id = group.id, name = group.name }
        if group.id == state.group then current = group end
    end
    current = current or all[1]
    state.group = current and current.id or ""
    local list = {}
    for _, row in ipairs(current and current.rows or {}) do
        local entry = catalog[row]
        list[#list + 1] = { id = row, name = entry.name, ready = barred(player, entry) == nil }
    end
    local entry = state.selected and catalog[state.selected]
    local kind = entry and technologyOf(entry)
    local points = entry and (exports.rp_skills:technology(player, kind) or 0)
    local asked = ""
    if entry and (tostring(get("technology")) == "false" or entry.points == 0) then
        asked = "nic"
    elseif entry then
        asked = exports.rp_skills:technologyName(kind) .. " " .. entry.points .. " pkt (masz " .. points .. ")"
    end
    return { groups = groups, group = state.group, buildings = list, selected = entry and entry.row or "",
        selectedName = entry and entry.name or "",
        technology = asked,
        parts = entry and (#entry.parts - 1) or 0, materials = entry and sum(entry) or "",
        ground = entry and string.format("%d × %d m", math.floor(entry.hx / 50 + 0.5), math.floor(entry.hy / 50 + 0.5))
            or "",
        missing = entry and (barred(player, entry) or "") or "",
        worksAs = entry and #entry.workshops > 0 and workshopNames(entry) or "",
        owned = ownedBy(idOf(player) or 0), most = number("maxPerPlayer", 0, 1000, 5),
        message = state.message or "", furniture = furnitureMenu, fields = fieldMenu,
        nothing = next(catalog) == nil and "Ten serwer nie ma budynków z gry." or "" }
end

local function closeMenu(player)
    if menus[player] then
        menus[player] = nil
        hideUI(player, MENU)
    end
end

local function closeSite(player)
    if windows[player] then
        windows[player] = nil
        hideUI(player, SITE)
    end
end

local function endPlacing(player, why)
    if not placing[player] then return end
    placing[player] = nil
    if isElement(player) then
        exports.rp_ui:setTask(player, "")
        if why then tell(player, why) end
    end
end

local function openMenu(player)
    if menus[player] then return closeMenu(player) end
    if placing[player] then   -- B again: what was being placed is not any more
        setPlayerPlacing(player, false)
        return endPlacing(player, "Stawianie anulowane.")
    end
    if not able(player) or not idOf(player) or windows[player] then return end
    local state = {}
    menus[player] = state
    showUI(player, MENU, { data = menuData(player, state) })
end

local function askToPlace(player, state, row)
    local entry = catalog[row]
    if not entry or not able(player) then return end
    local why = barred(player, entry)
    if why then
        state.message = why
        return setUIData(player, MENU, menuData(player, state))
    end
    closeMenu(player)
    if not setPlayerPlacing(player, row) then return tell(player, "Nie udało się.") end
    placing[player] = row
    exports.rp_ui:setTask(player, cut("Stawiasz: " .. entry.name .. " — Enter postaw, R obróć, Backspace anuluj", 200))
end

-- ---- for the furniture ----
addEvent("rp:openFurniture")     -- source: the player, who chose "Meble" in the building window
addEvent("rp:beforeDemolish")    -- the number of a building about to be taken down; cancelled: it stays, with the reason
-- ---- for the fields ----
addEvent("rp:openFields")        -- source: the player, who chose "Pole" in the building window
addEvent("rp:beforeBuild")       -- x, y, half sizes and yaw of ground about to be built on; cancelled: not, with the reason

-- the building whose ground holds that place, or false: { number, character, complete, name }
function buildingAt(x, y, z)
    for _, site in pairs(sites) do
        if distanceTo(x, y, site, site.kind.hx, site.kind.hy) == 0 and z >= site.z - 200 and z <= site.z + 1000 then
            return { number = site.number, character = site.character, complete = finished(site), name = site.kind.name }
        end
    end
    return false
end

-- for the rest of the gamemode: the ground `owner` keeps (replacing what it kept before), where nothing is built nor
-- placed, as in a protected place: a list of { x, y, radius } and { x, y, hx, hy, yaw } (centimetres, degrees). How many.
function reserve(owner, areas)
    if type(owner) ~= "string" or owner == "" then return 0 end
    local kept = {}
    for _, area in ipairs(type(areas) == "table" and areas or {}) do
        local fine = type(area) == "table" and type(area.x) == "number" and type(area.y) == "number"
        if fine and type(area.radius) == "number" and area.radius > 0 then
            kept[#kept + 1] = { x = area.x, y = area.y, radius = area.radius }
        elseif fine and type(area.hx) == "number" and type(area.hy) == "number" and area.hx > 0 and area.hy > 0 then
            kept[#kept + 1] = { x = area.x, y = area.y, hx = area.hx, hy = area.hy, yaw = tonumber(area.yaw) or 0 }
        end
        if #kept >= 4000 then break end
    end
    reserved[owner] = #kept > 0 and kept or nil
    return #kept
end

-- whether a thing of that radius there would be in a protected place
function isProtected(x, y, radius)
    return protected({ hx = radius, hy = radius }, x, y, 0)
end

function setFurnitureMenu(there)
    furnitureMenu = there == true
end

function setFieldMenu(there)
    fieldMenu = there == true
end

-- whether fields can be marked out: then farming points can be earned
function fieldsOpen()
    return fieldMenu
end

-- why nothing may take that ground (a rectangle along the world's axes: middle and half sizes): a protected place or a
-- building; false when it is free
function groundBarred(x, y, hx, hy)
    local entry = { hx = hx, hy = hy }
    if protected(entry, x, y, 0) then return "Tu nie wolno: to chronione miejsce." end
    if crowded(entry, x, y, 0) then return "Za blisko budynku." end
    return false
end

function openMenuFor(player)
    if menus[player] or placing[player] then return false end
    openMenu(player)
    return true
end

addEventHandler("onPlayerPlaceCancel", function(row)
    if placing[source] == row then endPlacing(source, "Stawianie anulowane.") end
end)

addEventHandler("onPlayerPlace", function(row, x, y, z, yaw)
    local player = source
    if placing[player] ~= row then return end
    endPlacing(player)
    local entry = catalog[row]
    if not entry or not able(player) or not nextNumber then return tell(player, "Nie udało się.") end
    local why = barred(player, entry)
    if why then return tell(player, why) end
    if protected(entry, x, y, yaw) then return tell(player, "Tu nie wolno budować: to chronione miejsce.") end
    if crowded(entry, x, y, yaw) then return tell(player, "Za blisko innego budynku.") end
    local free, taken = triggerEvent("rp:beforeBuild", nil, x, y, entry.hx, entry.hy, yaw)
    if not free then return tell(player, taken or "Tu nie wolno budować.") end
    local character = idOf(player)
    local owner = cut(exports.rp_characters:getCharacterName(player) or getPlayerName(player), 40)
    local site = { number = nextNumber, kind = entry, x = x, y = y, z = z, yaw = yaw, built = 0, character = character,
        owner = owner, stock = {}, claimed = {}, writing = true, closed = false, members = {} }
    nextNumber = nextNumber + 1
    sites[site.number] = site   -- already in the others' way while it is written
    dbQuery("INSERT INTO rp_buildings(id, map, kind, x, y, z, yaw, built, `character`, owner, at) " ..
        "VALUES(?, ?, ?, ?, ?, ?, ?, 0, ?, ?, ?)",
        { site.number, MAP, entry.row, x, y, z, yaw, character, owner, os.time() }, function(ok, problem)
            if sites[site.number] ~= site then return end
            if not ok then
                sites[site.number] = nil
                print("cannot place a building: " .. problem)
                return tell(player, "Nie udało się.")
            end
            site.writing = false
            stand(site)
            print(string.format("[building] %s placed a %s (number %d) at %d %d %d", owner, entry.row, site.number,
                math.floor(x), math.floor(y), math.floor(z)))
            tell(player, "Plac budowy: " .. entry.name .. ". Podejdź i naciśnij E, żeby budować.")
        end)
end)

-- ---- the site ----
local function keyOf(player)
    local id = idOf(player)
    return id and "rp:character:" .. id or nil
end

local function mayDemolish(player, site)
    return idOf(player) == site.character or hasPermission(player, "rp.admin.buildings")
end

-- who a player is to a building: "owner" (the staff too), "member" of its household, or nil
local function roleIn(player, site)
    local id = idOf(player)
    if id and id == site.character then return "owner" end
    if hasPermission(player, "rp.admin.buildings") then return "owner" end
    if id and site.members[id] then return "member" end
end

-- whether a player may build on it and work in it: anybody while it is open, else only its household
local function mayHelp(player, site)
    return not site.closed or roleIn(player, site) ~= nil
end

local function memberCount(site)
    local count = 0
    for _ in pairs(site.members) do count = count + 1 end
    return count
end

-- for the rest of the gamemode (rp_furniture): who the player is to building `number`: "owner" (the staff too),
-- "member", or false
function buildingRole(player, number)
    local site = sites[math.tointeger(number) or -1]
    return site and roleIn(player, site) or false
end

-- the characters near the owner that could join the household: { id, name }, the nearest first
local function nearbyFor(player, site)
    local x, y, z = getPlayerPosition(player)
    if not x then return {} end
    local reach = number("inviteReach", 100, 5000, 1000)
    local found = {}
    for _, other in ipairs(getPlayers()) do
        local id = idOf(other)
        if other ~= player and id and id ~= site.character and not site.members[id] and able(other) and
            getPlayerDimension(other) == getPlayerDimension(player) then
            local ox, oy, oz = getPlayerPosition(other)
            local away = ox and ((ox - x) ^ 2 + (oy - y) ^ 2 + (oz - z) ^ 2) ^ 0.5
            if away and away <= reach then
                found[#found + 1] = { id = tostring(id), name = exports.rp_characters:getCharacterName(other) or
                    getPlayerName(other), away = away }
            end
        end
    end
    table.sort(found, function(a, b) return a.away < b.away end)
    while #found > 6 do found[#found] = nil end
    for _, one in ipairs(found) do one.away = nil end
    return found
end

local function householdData(player, site)
    local members = {}
    for id, name in pairs(site.members) do members[#members + 1] = { id = tostring(id), name = name } end
    table.sort(members, function(a, b) return a.name < b.name end)
    local role = roleIn(player, site)
    local words = role == "member" and "Jesteś domownikiem tego budynku." or ""
    if site.closed and not role then words = "Zamknięte: budują i pracują tu tylko domownicy." end
    return { manage = role == "owner", members = members, nearby = role == "owner" and nearbyFor(player, site) or {},
        closed = site.closed, role = words, full = memberCount(site) >= number("maxMembers", 0, 64, 8) }
end

-- what a character has of an item, counting what has not spoiled
local function have(stacks, item)
    local count = 0
    for _, stack in ipairs(stacks) do
        if stack.item == item and exports.rp_inventory:stackWorth(stack) > 0 then count = count + stack.amount end
    end
    return count
end

local function hammerIn(stacks, held)
    local best, left
    for _, stack in ipairs(stacks) do
        local known = ITEMS[stack.item]
        if known and known.tool == "hammer" and exports.rp_inventory:stackWorth(stack) > 0 then
            if stack.item == held then return stack end
            local uses = stack.uses or known.wear or 0
            if not best or uses < left then best, left = stack, uses end
        end
    end
    return best
end

-- how much of an item has been brought for a part
local function brought(site, part, item)
    local held = site.stock[part.bit]
    return held and held[item] or 0
end

-- what this character would put into a part now: { { item, amount } }, whether that is all it still needs, and the
-- first thing missing
local function offer(site, part, stacks)
    local given, complete, lacking = {}, true, nil
    for _, need in ipairs(part.needs) do
        local left = math.max(0, need[2] - brought(site, part, need[1]))
        local amount = math.min(left, have(stacks, need[1]))
        if amount > 0 then given[#given + 1] = { need[1], amount } end
        if amount < left then
            complete = false
            lacking = lacking or need[1]
        end
    end
    return given, complete, lacking
end

-- why this player cannot work on this part now; nil when it can
local function hindrance(player, site, part, stacks)
    if not mayHelp(player, site) then return "Zamknięte: budują tu tylko domownicy." end
    if site.built & part.bit ~= 0 then return "To już stoi." end
    if part.bit ~= 1 and site.built & 1 == 0 then return "Najpierw szkielet." end
    if site.claimed[part.bit] and site.claimed[part.bit] ~= player then return "Ktoś już to buduje." end
    if not hammerIn(stacks, exports.rp_inventory:heldItem(player) or nil) then
        return "Potrzebujesz młotka (drewniany zrobisz pod ręką: C)."
    end
    local given, complete, lacking = offer(site, part, stacks)
    if not complete and #given == 0 then return "Brakuje: " .. nameOfItem(lacking) .. "." end
end

-- what a part still waits for, as words
local function waiting(site, part)
    local out = {}
    for _, need in ipairs(part.needs) do
        local left = need[2] - brought(site, part, need[1])
        if left > 0 then out[#out + 1] = nameOfItem(need[1]) .. " " .. left end
    end
    return table.concat(out, ", ")
end

local function siteData(player, state)
    local site = state.site
    local done, all = progressOf(site)
    local rows = {}
    for index, part in ipairs(site.kind.parts) do
        if site.built & part.bit == 0 then
            local needs = {}
            for i, need in ipairs(part.needs) do
                local there, carried = brought(site, part, need[1]), have(state.stacks, need[1])
                needs[i] = nameOfItem(need[1]) .. " " .. there .. "/" .. need[2] ..
                    (there < need[2] and " (masz " .. carried .. ")" or "")
            end
            local _, complete = offer(site, part, state.stacks)
            -- enough: with what is carried the part can be finished (their colour); ready: it may be worked on now
            rows[#rows + 1] = { id = tostring(index), name = part.name, needs = table.concat(needs, "  ·  "),
                enough = complete, act = complete and "Buduj" or "Dołóż",
                ready = hindrance(player, site, part, state.stacks) == nil }
        end
    end
    local job = jobs[player]
    local household = householdData(player, site)
    return { title = site.kind.name, owner = site.owner, done = done, all = all, parts = rows,
        manage = household.manage, members = household.members, nearby = household.nearby, closed = household.closed,
        role = household.role, full = household.full, household = state.household == true and household.manage,
        complete = finished(site), canDemolish = mayDemolish(player, site), confirm = state.confirm == true,
        works = finished(site) and #site.kind.workshops > 0,
        workshops = finished(site) and site.kind.workshops or {},
        working = job ~= nil and job.site == site,
        progress = job and job.site == site and ("Pracujesz: " .. job.part.name .. ", jeszcze " .. job.left .. " s.")
            or "",
        message = state.message or "" }
end

local function refreshSite(player, state)
    local key = keyOf(player)
    if not key then return end
    getContainerItems(key, function(ok, stacks)
        if windows[player] ~= state or not isElement(player) then return end
        if not ok then return print("cannot read the things for building: " .. stacks) end
        state.stacks = stacks
        local data = siteData(player, state)
        if state.shown then
            setUIData(player, SITE, data)
        else
            state.shown = true
            showUI(player, SITE, { data = data })
        end
    end)
end

local function refreshAll(site)
    for player, state in pairs(windows) do
        if state.site == site then refreshSite(player, state) end
    end
end

local function stopJob(player, why)
    local job = jobs[player]
    if not job then return end
    jobs[player] = nil
    if job.site.claimed[job.part.bit] == player then job.site.claimed[job.part.bit] = nil end
    if not isElement(player) then return end
    exports.rp_ui:endWork(player, "building")
    if why then
        tell(player, why)
        local state = windows[player]
        if state then
            state.message = why
            refreshSite(player, state)
        end
    end
end

local function there(player, site)
    local x, y, z = getPlayerPosition(player)
    if not x or getPlayerDimension(player) ~= 0 then return false end
    return distanceTo(x, y, site, site.kind.hx, site.kind.hy) <= number("buildReach", 50, 10000, 500) and
        math.abs(z - site.z) <= 1000
end

local WHY = { ["not-enough"] = "Brakuje materiałów.", ["no-item"] = "Brakuje materiałów.",
    ["no-uses"] = "Tym młotkiem się nie da." }

-- the time of the work is over: the part is built, or what was carried is left on the site for it; in one
-- transaction, or nothing happens
local function complete(player, job, stacks)
    local site, part = job.site, job.part
    local why = hindrance(player, site, part, stacks)
    if why then return stopJob(player, why) end
    local character, key = idOf(player), keyOf(player)
    local given, builds = offer(site, part, stacks)
    local operations, statements, taught = {}, {}, nil
    for _, one in ipairs(given) do operations[#operations + 1] = { "remove", key, one[1], one[2] } end
    if builds then
        local hammer = hammerIn(stacks, exports.rp_inventory:heldItem(player) or nil)
        local known = ITEMS[hammer.item]
        local wear = math.floor(number("hammerWear", 0, 100000, 1))
        if known.wear and wear > 0 then
            operations[#operations + 1] = { "spend", key, hammer.id, wear, known.broken }
        end
        if #operations == 0 then
            operations[1] = { "spend", key, hammer.id, 0 }   -- a part that takes nothing more: still one operation
        end
        statements[1] = { "UPDATE rp_buildings SET built = built | ? WHERE id = ?", { part.bit, site.number } }
        statements[2] = { "DELETE FROM rp_building_stock WHERE building = ? AND part = ?", { site.number, part.bit } }
        taught = exports.rp_skills:reward(character,
            { technology = { { "building", number("techPerPart", 0, 1000, 2) } } })
        for _, statement in ipairs(taught.statements) do statements[#statements + 1] = statement end
    else
        for _, one in ipairs(given) do
            statements[#statements + 1] = { "INSERT INTO rp_building_stock(building, part, item, amount) " ..
                "VALUES(?, ?, ?, ?) ON CONFLICT(building, part, item) DO UPDATE SET amount = amount + excluded.amount",
                { site.number, part.bit, one[1], one[2] } }
        end
    end
    if #operations > MOST_OPERATIONS then return stopJob(player, "Te rzeczy są w zbyt wielu kawałkach.") end
    job.writing = true
    inventoryTransaction(operations, statements, function(ok, problem)
        local said
        if ok then
            if sites[site.number] == site then
                if builds then
                    site.stock[part.bit] = nil
                    site.built = site.built | part.bit
                    setBuildingBuilt(site.handle, site.built)
                    marker(site)
                    said = "Zbudowane: " .. part.name .. "."
                else
                    site.stock[part.bit] = site.stock[part.bit] or {}
                    local put = {}
                    for _, one in ipairs(given) do
                        site.stock[part.bit][one[1]] = brought(site, part, one[1]) + one[2]
                        put[#put + 1] = nameOfItem(one[1]) .. " " .. one[2]
                    end
                    said = "Dołożone: " .. table.concat(put, ", ") .. ". Brakuje jeszcze: " .. waiting(site, part) .. "."
                end
            end
            if isElement(player) then
                if taught then exports.rp_skills:rewarded(player, character, taught.parts) end
                exports.rp_inventory:changed(player)
            end
        elseif not WHY[problem] then
            print("cannot build: " .. problem)
        end
        if jobs[player] ~= job then return refreshAll(site) end
        if not ok then
            stopJob(player, WHY[problem] or "Nie udało się.")
        else
            stopJob(player)
            if builds and finished(site) then
                tell(player, "Gotowe: " .. site.kind.name .. ".")
            else
                if not builds then tell(player, said or "") end
                local state = windows[player]
                if state then state.message = said or "" end
            end
        end
        refreshAll(site)
    end)
end

local function startPart(player, state, index)
    local site = state.site
    if jobs[player] or sites[site.number] ~= site or site.writing or not able(player) then return end
    local part = site.kind.parts[index]
    if not part then return end
    if not there(player, site) then
        state.message = "Za daleko."
        return refreshSite(player, state)
    end
    local why = hindrance(player, site, part, state.stacks)
    if why then
        state.message = why
        return refreshSite(player, state)
    end
    state.message, state.confirm = "", false
    local seconds = math.floor(number("partSeconds", 1, 600, 3))
    -- a log on the shoulder is the wood among the character's things: building takes it, so it does not stop the work.
    -- The others see a hammer in the hand swung, or the hands at work
    local held = exports.rp_inventory:heldItem(player)
    local hammering = held and ITEMS[held] and ITEMS[held].tool == "hammer"
    if not exports.rp_ui:startWork(player, "building", cut("Budujesz: " .. part.name, 200), seconds, false, true,
        hammering and "swing" or "craft") then
        state.message = "Najpierw skończ to, co robisz."
        return refreshSite(player, state)
    end
    jobs[player] = { site = site, part = part, left = seconds }
    site.claimed[part.bit] = player
    refreshSite(player, state)
end

-- ---- taking down ----
local function demolish(site, why)
    if sites[site.number] ~= site or site.writing then return false end
    local free, reason = triggerEvent("rp:beforeDemolish", nil, site.number)
    if not free then return false, reason end
    site.writing = true
    local working = {}
    for player, job in pairs(jobs) do
        if job.site == site then working[#working + 1] = player end
    end
    for _, player in ipairs(working) do stopJob(player, "Budynek został rozebrany.") end
    dbBatch({ { "DELETE FROM rp_building_stock WHERE building = ?", { site.number } },
        { "DELETE FROM rp_building_members WHERE building = ?", { site.number } },
        { "DELETE FROM rp_buildings WHERE id = ?", { site.number } } }, function(ok, problem)
        site.writing = false
        if sites[site.number] ~= site then return end
        if not ok then return print("cannot take a building down: " .. problem) end
        sites[site.number] = nil
        if site.handle then destroyBuilding(site.handle) end
        if site.object then
            byObject[site.object] = nil
            destroyWorldObject(site.object)
        end
        if #site.kind.workshops > 0 then
            local x, y, z = workSpot(site)
            exports.rp_crafting:closeAt(x, y, z)
        end
        exports.rp_gathering:uncover("building " .. site.number)
        local looking = {}
        for player, state in pairs(windows) do
            if state.site == site then looking[#looking + 1] = player end
        end
        for _, player in ipairs(looking) do closeSite(player) end
        print("[building] number " .. site.number .. " (" .. site.kind.row .. ") is gone: " .. why)
    end)
    return true
end

-- for the administration: the nearest building within 20 m of the player goes; its name, or false
function demolishNear(player)
    local x, y = getPlayerPosition(player)
    if not x then return false end
    local best, how
    for _, site in pairs(sites) do
        local away = distanceTo(x, y, site, site.kind.hx, site.kind.hy)
        if away <= 2000 and (not how or away < how) then best, how = site, away end
    end
    if not best then return false end
    local done, reason = demolish(best, "the staff")
    if not done then return false, reason end
    return best.kind.name .. " (" .. best.owner .. ")"
end

-- ---- the household ----
-- the player in the world as this character, or nil
local function playerOf(character)
    for _, player in ipairs(getPlayers()) do
        if idOf(player) == character then return player end
    end
end

-- who works on it without being let in any more stops
local function stopStrangers(site)
    local stopping = {}
    for player, job in pairs(jobs) do
        if job.site == site and not mayHelp(player, site) then stopping[#stopping + 1] = player end
    end
    for _, player in ipairs(stopping) do stopJob(player, "Budowa przerwana: budują tu tylko domownicy.") end
end

local function household(player, state, action)
    local site = state.site
    if sites[site.number] ~= site or site.writing or roleIn(player, site) ~= "owner" then return end
    local function done(message)
        state.message = message
        refreshAll(site)
    end
    if action == "lock" or action == "unlock" then
        local closed = action == "lock"
        site.writing = true
        return dbQuery("UPDATE rp_buildings SET closed = ? WHERE id = ?", { closed and 1 or 0, site.number },
            function(ok, problem)
                site.writing = false
                if not ok then
                    print("cannot change a building's door: " .. problem)
                    return done("Nie udało się.")
                end
                site.closed = closed
                if closed then stopStrangers(site) end
                print(string.format("[building] number %d is %s by %s", site.number, closed and "closed" or "open",
                    getPlayerName(player)))
                done(closed and "Zamknięte: budują i pracują tu tylko domownicy." or "Otwarte: pomagać może każdy.")
            end)
    end
    local invite = math.tointeger(tonumber(action:match("^invite_(%d+)$")))
    if invite then
        if memberCount(site) >= number("maxMembers", 0, 64, 8) then return done("Więcej domowników nie można.") end
        local other
        for _, one in ipairs(nearbyFor(player, site)) do
            if tonumber(one.id) == invite then other = one end
        end
        if not other then return done("Tej osoby nie ma już obok.") end
        local name = cut(other.name, 64)
        site.writing = true
        return dbQuery("INSERT INTO rp_building_members(building, `character`, name) VALUES(?, ?, ?)",
            { site.number, invite, name }, function(ok, problem)
                site.writing = false
                if not ok then
                    print("cannot add to a household: " .. problem)
                    return done("Nie udało się.")
                end
                site.members[invite] = name
                print(string.format("[building] %s joined the household of number %d (by %s)", name, site.number,
                    getPlayerName(player)))
                local joined = playerOf(invite)
                if joined then
                    tell(joined, "Jesteś teraz domownikiem: " .. site.kind.name .. " (" .. site.owner .. ").")
                end
                done(name .. " jest teraz domownikiem.")
            end)
    end
    local remove = math.tointeger(tonumber(action:match("^remove_(%d+)$")))
    if remove and site.members[remove] then
        local name = site.members[remove]
        site.writing = true
        return dbQuery("DELETE FROM rp_building_members WHERE building = ? AND `character` = ?", { site.number, remove },
            function(ok, problem)
                site.writing = false
                if not ok then
                    print("cannot take from a household: " .. problem)
                    return done("Nie udało się.")
                end
                site.members[remove] = nil
                print(string.format("[building] %s left the household of number %d (by %s)", name, site.number,
                    getPlayerName(player)))
                local gone = playerOf(remove)
                if gone then tell(gone, "Nie jesteś już domownikiem: " .. site.kind.name .. " (" .. site.owner .. ").") end
                stopStrangers(site)
                done(name .. " nie jest już domownikiem.")
            end)
    end
end

-- ---- the windows' asking ----
addEventHandler("onPlayerInteract", function(object)
    local site = byObject[object]
    if not site or not able(source) or windows[source] or menus[source] or not idOf(source) then return end
    local state = { site = site, stacks = {} }
    windows[source] = state
    refreshSite(source, state)
end)

addEventHandler("onPlayerUIEvent", function(file, action)
    local player = source
    if file == MENU then
        local state = menus[player]
        if not state then return end
        if action == "close" then return closeMenu(player) end
        if action == "furniture" and furnitureMenu then
            closeMenu(player)
            return triggerEvent("rp:openFurniture", player)
        end
        if action == "field" and fieldMenu then
            closeMenu(player)
            return triggerEvent("rp:openFields", player)
        end
        local group = action:match("^group_([a-z]+)$")
        if group then
            state.group, state.selected, state.message = group, nil, nil
            return setUIData(player, MENU, menuData(player, state))
        end
        local row = action:match("^select_([%w_]+)$")
        if row and catalog[row] then
            state.selected, state.message = row, nil
            return setUIData(player, MENU, menuData(player, state))
        end
        row = action:match("^place_([%w_]+)$")
        if row then return askToPlace(player, state, row) end
    elseif file == SITE then
        local state = windows[player]
        if not state then return end
        if action == "close" then
            if jobs[player] then stopJob(player, "Przerywasz budowę.") end
            return closeSite(player)
        end
        if action == "stop" then return stopJob(player, "Przerywasz budowę.") end
        local kind = action:match("^work_(%a+)$")
        if kind then
            local site = state.site
            if sites[site.number] ~= site or not finished(site) or not able(player) then return end
            if not mayHelp(player, site) then
                state.message = "Zamknięte: pracują tu tylko domownicy."
                return refreshSite(player, state)
            end
            for _, workshop in ipairs(site.kind.workshops) do
                if workshop.id == kind then
                    if not there(player, site) then
                        state.message = "Za daleko."
                        return refreshSite(player, state)
                    end
                    closeSite(player)
                    return exports.rp_crafting:openAt(player, kind, workSpot(site))
                end
            end
            return
        end
        if action == "next" then
            local first
            for index, part in ipairs(state.site.kind.parts) do
                if state.site.built & part.bit == 0 then
                    first = first or index
                    if not hindrance(player, state.site, part, state.stacks) then
                        return startPart(player, state, index)
                    end
                end
            end
            if first then return startPart(player, state, first) end
            return
        end
        local index = math.tointeger(tonumber(action:match("^build_(%d+)$")))
        if index then return startPart(player, state, index) end
        if action == "household" or action == "parts" then
            state.household = action == "household" and roleIn(player, state.site) == "owner"
            state.message = nil
            return refreshSite(player, state)
        end
        if action == "lock" or action == "unlock" or action:match("^invite_%d+$") or action:match("^remove_%d+$") then
            return household(player, state, action)
        end
        if action == "demolish" and mayDemolish(player, state.site) then
            state.confirm = true
            return refreshSite(player, state)
        end
        if action == "demolish_confirm" and state.confirm and mayDemolish(player, state.site) then
            local site = state.site
            local done, reason = demolish(site, "its owner or the staff (" .. getPlayerName(player) .. ")")
            if done then
                closeSite(player)
                tell(player, "Budynek rozebrany. Materiały przepadają.")
            else
                state.confirm, state.message = false, reason or "Nie udało się."
                return refreshSite(player, state)
            end
        end
    end
end)

addEventHandler("rp:workCancelled", function(kind)
    local job = jobs[source]
    if kind == "building" and job and not job.writing then stopJob(source, "Przerywasz pracę.") end
end)

-- once a second: the work goes on; who steps away gives it up
setTimer(function()
    local going = {}
    for player, job in pairs(jobs) do going[#going + 1] = { player, job } end
    for _, one in ipairs(going) do
        local player, job = one[1], one[2]
        if jobs[player] == job and not job.writing then
            if not able(player) then
                stopJob(player, "Budowa przerwana.")
            elseif not there(player, job.site) then
                stopJob(player, "Odchodzisz: budowa przerwana.")
            else
                job.left = job.left - 1
                if job.left > 0 then
                    local state = windows[player]
                    if state and state.shown then setUIData(player, SITE, siteData(player, state)) end
                else
                    job.writing = true
                    getContainerItems(keyOf(player), function(ok, stacks)
                        if jobs[player] ~= job or not isElement(player) then return end
                        job.writing = false
                        if not ok then return stopJob(player, "Nie udało się.") end
                        complete(player, job, stacks)
                    end)
                end
            end
        end
    end
end, 1000, 0)

-- ---- the way in and out ----
local bound = {}

local function start(player)
    if bound[player] or not idOf(player) then return end
    bound[player] = true
    bindKey(player, "b", "down", openMenu)
end

addEventHandler("rp:characterEntered", function()
    closeMenu(source)
    closeSite(source)
    stopJob(source)
    endPlacing(source)
    setPlayerPlacing(source, false)
    start(source)
    exports.rp_chat:notice(source, "B otwiera budowanie.")
end)

-- after a restart of this resource: those already in the world
addEventHandler("onPlayerReady", function() start(source) end)

addEventHandler("onPlayerWasted", function()
    closeMenu(source)
    closeSite(source)
    stopJob(source, "Budowa przerwana.")
    endPlacing(source)
end)

addEventHandler("onPlayerQuit", function()
    local job = jobs[source]
    if job and job.site.claimed[job.part.bit] == source then job.site.claimed[job.part.bit] = nil end
    jobs[source], menus[source], windows[source], placing[source], bound[source] = nil, nil, nil, nil, nil
end)

addEventHandler("onResourceStop", function()
    for player in pairs(jobs) do
        if isElement(player) then exports.rp_ui:endWork(player, "building") end
    end
    for _, site in pairs(sites) do exports.rp_gathering:uncover("building " .. site.number) end
end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "B — budowanie; przy placu budowy klawisz E.")
end)

load()
readSites()
