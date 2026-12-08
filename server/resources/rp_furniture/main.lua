-- Furniture. What may be placed is decided here; the platform keeps the pieces in everybody's world and hands over the end
-- of a placing (onPlayerPlace) after checking that it was asked for and is near the character. Placing a piece takes its
-- materials and writes it down in one transaction; taking it back gives them back and takes it away in one. A chest is a
-- container of the platform's items, so what is in it is as safe as what a character carries.
local MENU, PIECE, CHEST = "ui/furniture.rml", "ui/piece.rml", "ui/chest.rml"
local MAP = getServerMap()
local FILE = "furniture.json"
local ABOVE = 60      -- cm above a piece's foot: where its place of the world is
local USE = 230       -- cm from there it is used

local catalog = {}    -- row -> { row, name, group, kind, workshop, slots, landscape, floor, wall, tech, level, needs }
local pieces = {}     -- number -> { number, kind = catalog entry, x, y, z, yaw, building, character, owner, handle,
                      --             object, writing }
local byObject = {}   -- the world's object -> piece
local nextNumber      -- nil until the database has said which are taken
local placing = {}    -- player -> row
local menus = {}      -- player -> { group, selected, message, stacks }
local windows = {}    -- player -> { piece, confirm, message }   the window of a piece
local chests = {}     -- player -> { piece, mine, theirs, side, stack, message, busy }   the window of a chest

dbMigrate({
    "CREATE TABLE rp_furniture(id INTEGER PRIMARY KEY, map VARCHAR(16) NOT NULL, kind VARCHAR(64) NOT NULL, " ..
        "x REAL NOT NULL, y REAL NOT NULL, z REAL NOT NULL, yaw REAL NOT NULL, building INTEGER NOT NULL, " ..
        "`character` INTEGER NOT NULL, owner VARCHAR(64) NOT NULL, at INTEGER NOT NULL)",
})

local function number(name, least, most, otherwise)
    local value = tonumber(get(name)) or otherwise
    if value ~= value then return otherwise end
    return math.max(least, math.min(most, value))
end

local function on(name)
    local value = tostring(get(name))
    return value ~= "false" and value ~= "0"
end

local function able(player)
    return isElement(player) and isPlayerSpawned(player) and not isPlayerDead(player)
end

local function idOf(player)
    return exports.rp_characters:getCharacterId(player)
end

local function keyOf(player)
    local id = idOf(player)
    return id and "rp:character:" .. id or nil
end

local function chestKey(piece)
    return "rp:furniture:" .. piece.number
end

local function homeTag(piece)
    return "furniture:" .. piece.number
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

-- materials in the gamemode's names: { { item, count } }; nil when one is unknown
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

local KINDS = { chest = true, bed = true, workshop = true, decor = true }

local function entryOf(one)
    if type(one) ~= "table" or type(one.row) ~= "string" or not one.row:match("^[%w_]+$") or #one.row > 64 or
        not KINDS[one.kind] then
        return
    end
    local given = type(one.needs) == "table" and one.needs or {}
    local cost = COSTS[one.row]
    if #given == 0 then given = cost and cost.needs or {} end
    local needs = materials(given)
    if not needs or #needs == 0 or #needs > 20 then return end
    local entry = { row = one.row, kind = one.kind, group = tostring(one.group),
        name = cut(cost and cost.name or type(one.name) == "string" and one.name or one.row, 40),
        landscape = one.landscape == true or (cost ~= nil and cost.outdoors == true), floor = one.floor == true,
        wall = one.wall == true, needs = needs }
    if entry.kind == "chest" then entry.slots = math.max(1, math.min(200, math.tointeger(one.slots) or 40)) end
    if entry.kind == "workshop" then
        if type(one.workshop) ~= "string" or not one.workshop:match("^%a+$") then return end
        entry.workshop = one.workshop
    end
    if type(one.tech) == "table" and exports.rp_skills:technologyName(one.tech[1]) then
        entry.tech, entry.level = one.tech[1], math.max(0, math.tointeger(one.tech[2]) or 0)
    end
    return entry
end

local function load()
    if not fileExists(FILE) then return end
    local text, why = fileRead(FILE)
    local data = text and fromJSON(text)
    if type(data) ~= "table" or data.format ~= 1 or type(data.furniture) ~= "table" then
        return print("the furniture in " .. FILE .. " cannot be read: " .. tostring(why or "not furniture"))
    end
    local count, skipped = 0, 0
    for _, one in ipairs(data.furniture) do
        local entry = entryOf(one)
        if entry and not catalog[entry.row] then
            catalog[entry.row] = entry
            count = count + 1
        else
            skipped = skipped + 1
        end
    end
    print("the game's furniture: " .. count .. (skipped > 0 and " (" .. skipped .. " cannot be used here)" or ""))
end

-- only what hangs on a wall and nothing else
local function wallOnly(entry)
    return entry.wall and not entry.floor and not entry.landscape
end

-- what only hangs on a wall is not offered: the game's ghost cannot be led to hang it right (docs/plan-v2.md, "Meble")
local function offered(entry)
    return not wallOnly(entry)
end

-- where a piece may stand, as words
local function placeWords(entry)
    if entry.floor and not entry.landscape then return "Stoi tylko w twoim gotowym budynku." end
    if entry.landscape and not entry.floor then return "Stoi pod gołym niebem, na ziemi." end
    return "Stoi na ziemi i w twoim gotowym budynku."
end

local ABOUT = {
    chest = "Przechowuje rzeczy: E otwiera. Otworzy ją właściciel, a w budynku także jego domownicy.",
    bed = "Przy łóżku (E) wybierzesz, że po śmierci wracasz tutaj.",
    workshop = "Warsztat: przy nim (E) wytwarzasz to, co robi się w takim warsztacie.",
    decor = "Ozdoba lub sprzęt do domu i gospodarstwa.",
}

-- ---- who may have what ----
local function ownedBy(character)
    local count = 0
    for _, piece in pairs(pieces) do
        if piece.character == character then count = count + 1 end
    end
    return count
end

local function total()
    local count = 0
    for _ in pairs(pieces) do count = count + 1 end
    return count
end

-- farming points are given only by work on a field (rp_farming): without fields the farm pieces ask for others
local function technologyOf(entry)
    if entry.tech ~= "farming" then return entry.tech end
    local instead = tostring(get("farmingTechnology"))
    if instead == "farming" and not exports.rp_building:fieldsOpen() then return "building" end
    return exports.rp_skills:technologyName(instead) and instead or "building"
end

-- how much of an item there is, without what has spoiled
local function have(stacks, item)
    local count = 0
    for _, stack in ipairs(stacks) do
        if stack.item == item and exports.rp_inventory:stackWorth(stack) > 0 then count = count + stack.amount end
    end
    return count
end

local function lacking(entry, stacks)
    for _, need in ipairs(entry.needs) do
        local short = need[2] - have(stacks, need[1])
        if short > 0 then return "Brakuje: " .. nameOfItem(need[1]) .. " " .. short .. "." end
    end
end

-- why this character may not have one more of that piece; nil when it may
local function barred(player, entry)
    local character = idOf(player)
    if not character then return "Nie możesz teraz stawiać mebli." end
    if on("technology") and entry.tech and entry.level > 0 then
        local kind = technologyOf(entry)
        local points = exports.rp_skills:technology(player, kind)
        if not points or points < entry.level then
            return "Za mało punktów technologii (" .. exports.rp_skills:technologyName(kind) .. " " .. entry.level ..
                ")."
        end
    end
    if ownedBy(character) >= number("maxPerPlayer", 0, 10000, 60) then return "Masz już najwięcej mebli, ile można." end
    if total() >= number("maxPerServer", 0, 4000, 1500) then return "Na świecie stoi już za dużo mebli." end
end

-- why a piece may not stand there for this player; nil when it may, and then the building it is in (0: outdoors)
local function misplaced(player, entry, x, y, z)
    local px, py, pz = getPlayerPosition(player)
    local reach = number("reach", 100, 3000, 700)
    if not px or getPlayerDimension(player) ~= 0 or (x - px) ^ 2 + (y - py) ^ 2 > reach * reach or
        math.abs(z - pz) > 600 then
        return "Za daleko."
    end
    local spacing = number("spacing", 0, 1000, 40)
    for _, piece in pairs(pieces) do
        if (piece.x - x) ^ 2 + (piece.y - y) ^ 2 + (piece.z - z) ^ 2 < spacing * spacing then
            return "Tu już stoi mebel."
        end
    end
    local home = exports.rp_building:buildingAt(x, y, z)
    if home then
        if not exports.rp_building:buildingRole(player, home.number) then return "To nie twój budynek." end
        if not home.complete then return "Najpierw dokończ ten budynek." end
        if entry.landscape and not entry.floor and not entry.wall then return "Tego nie stawia się w budynku." end
        return nil, home.number
    end
    if (entry.floor or entry.wall) and not entry.landscape then return "Ten mebel stoi tylko w twoim gotowym budynku." end
    if exports.rp_building:isProtected(x, y, 100) then return "Tu nie wolno: to chronione miejsce." end
    return nil, 0
end

-- ---- what stands in the world ----
local function promptOf(piece)
    local name = piece.kind.name
    if piece.kind.kind == "chest" then return cut("Otwórz: " .. name .. " (" .. piece.owner .. ")", 64) end
    if piece.kind.kind == "workshop" then return cut("Pracuj: " .. name, 64) end
    return cut(name .. " (" .. piece.owner .. ")", 64)
end

local function stand(piece)
    piece.handle = createFurniture(piece.kind.row, piece.x, piece.y, piece.z, piece.yaw)
    if not piece.handle then return print("too much furniture: " .. piece.number .. " is not shown") end
    local object = createWorldObject(piece.x, piece.y, piece.z + ABOVE,
        { label = "", prompt = promptOf(piece), useRange = USE, showRange = 800 })
    if object then
        piece.object = object
        byObject[object] = piece
    end
    if piece.kind.kind == "chest" then
        createContainer(chestKey(piece), { slots = piece.kind.slots,
            capacity = math.floor(number("chestCapacity", 1, 100000, 150) * 1000) }, function(ok, why)
            if not ok then print("cannot make a chest: " .. why) end
        end)
    end
end

local function readPieces()
    dbQuery("SELECT COALESCE(MAX(id), 0) AS last FROM rp_furniture", function(ok, rows)
        if not ok then return print("cannot read the furniture: " .. rows) end
        local last = rows[1].last
        dbQuery("SELECT id, kind, x, y, z, yaw, building, `character`, owner FROM rp_furniture WHERE map = ? ORDER BY id",
            { MAP }, function(read, found)
                if not read then return print("cannot read the furniture: " .. found) end
                local unknown = 0
                for _, row in ipairs(found) do
                    local entry = catalog[row.kind]
                    if entry then
                        pieces[row.id] = { number = row.id, kind = entry, x = row.x, y = row.y, z = row.z, yaw = row.yaw,
                            building = row.building, character = row.character, owner = row.owner }
                        stand(pieces[row.id])
                    else
                        unknown = unknown + 1
                    end
                end
                if unknown > 0 then
                    print(unknown .. " pieces of furniture are of kinds the catalog does not have: they are not shown")
                end
                nextNumber = last + 1
            end)
    end)
end

-- ---- the windows ----
local function closeMenu(player)
    if menus[player] then
        menus[player] = nil
        hideUI(player, MENU)
    end
end

local function closePiece(player)
    if windows[player] then
        windows[player] = nil
        hideUI(player, PIECE)
    end
end

local function closeChest(player)
    if chests[player] then
        chests[player] = nil
        hideUI(player, CHEST)
    end
end

local function closeAll(player)
    closeMenu(player)
    closePiece(player)
    closeChest(player)
end

local function endPlacing(player, why)
    if not placing[player] then return end
    placing[player] = nil
    if isElement(player) then
        exports.rp_ui:setTask(player, "")
        if why then tell(player, why) end
    end
end

-- ---- the menu ----
local function rowsOf(group)
    local rows = {}
    for row, entry in pairs(catalog) do
        if entry.group == group and offered(entry) then rows[#rows + 1] = row end
    end
    table.sort(rows, function(a, b)
        local one, other = catalog[a], catalog[b]
        if one.name ~= other.name then return one.name < other.name end
        return a < b
    end)
    return rows
end

local function menuData(player, state)
    local groups, current = {}, nil
    for _, group in ipairs(GROUPS) do
        if #rowsOf(group.id) > 0 then
            groups[#groups + 1] = { id = group.id, name = group.name }
            if group.id == state.group then current = group.id end
        end
    end
    current = current or (groups[1] and groups[1].id)
    state.group = current or ""
    local list = {}
    for _, row in ipairs(current and rowsOf(current) or {}) do
        local entry = catalog[row]
        list[#list + 1] = { id = row, name = entry.name,
            ready = barred(player, entry) == nil and lacking(entry, state.stacks) == nil }
    end
    local entry = state.selected and catalog[state.selected]
    local needs, missing, technology = {}, "", "nic"
    if entry then
        for i, need in ipairs(entry.needs) do
            local carried = have(state.stacks, need[1])
            needs[i] = { name = nameOfItem(need[1]), need = need[2], have = carried, enough = carried >= need[2] }
        end
        if on("technology") and entry.tech and entry.level > 0 then
            local kind = technologyOf(entry)
            technology = exports.rp_skills:technologyName(kind) .. " " .. entry.level .. " pkt (masz " ..
                (exports.rp_skills:technology(player, kind) or 0) .. ")"
        end
        missing = barred(player, entry) or lacking(entry, state.stacks) or ""
    end
    return { groups = groups, group = state.group, pieces = list, selected = entry and entry.row or "",
        selectedName = entry and entry.name or "", about = entry and ABOUT[entry.kind] or "",
        place = entry and placeWords(entry) or "", technology = technology, needs = needs, missing = missing,
        owned = ownedBy(idOf(player) or 0), most = number("maxPerPlayer", 0, 10000, 60),
        message = state.message or "",
        nothing = next(catalog) == nil and "Ten serwer nie ma mebli z gry." or "" }
end

-- the character's things as they are now, into the menu (which is shown with them the first time)
local function refreshMenu(player, state)
    local key = keyOf(player)
    if not key then return end
    getContainerItems(key, function(ok, stacks)
        if menus[player] ~= state or not isElement(player) then return end
        if not ok then return print("cannot read the things for furniture: " .. stacks) end
        state.stacks = stacks
        local data = menuData(player, state)
        if state.shown then
            setUIData(player, MENU, data)
        else
            state.shown = true
            showUI(player, MENU, { data = data })
        end
    end)
end

function openMenuFor(player)
    if menus[player] or placing[player] or windows[player] or chests[player] or not able(player) or not idOf(player) then
        return false
    end
    local state = { stacks = {} }
    menus[player] = state
    refreshMenu(player, state)
    return true
end

local function askToPlace(player, state, row)
    local entry = catalog[row]
    if not entry or not offered(entry) or not able(player) then return end
    local why = barred(player, entry) or lacking(entry, state.stacks)
    if why then
        state.message = why
        return refreshMenu(player, state)
    end
    closeMenu(player)
    local flags = { furniture = true, terrainOnly = entry.landscape and not entry.floor and not entry.wall }
    if not setPlayerPlacing(player, row, flags) then return tell(player, "Nie udało się.") end
    placing[player] = row
    exports.rp_ui:setTask(player, cut("Stawiasz: " .. entry.name .. " — Enter postaw, R obróć, Backspace anuluj", 200))
end

addEventHandler("onPlayerPlaceCancel", function(row)
    if placing[source] == row then endPlacing(source, "Stawianie anulowane.") end
end)

local WHY = { ["not-enough"] = "Brakuje materiałów.", ["no-item"] = "Brakuje materiałów.",
    ["full"] = "Nie masz tyle wolnego miejsca.", ["too-heavy"] = "Tyle nie udźwigniesz: zrób miejsce." }

addEventHandler("onPlayerPlace", function(row, x, y, z, yaw)
    local player = source
    if placing[player] ~= row then return end
    endPlacing(player)
    local entry = catalog[row]
    if not entry or not able(player) or not nextNumber then return tell(player, "Nie udało się.") end
    local why = barred(player, entry)
    if why then return tell(player, why) end
    local wrong, building = misplaced(player, entry, x, y, z)
    if wrong then return tell(player, wrong) end
    local character, key = idOf(player), keyOf(player)
    local owner = cut(exports.rp_characters:getCharacterName(player) or getPlayerName(player), 40)
    local piece = { number = nextNumber, kind = entry, x = x, y = y, z = z, yaw = yaw, building = building,
        character = character, owner = owner, writing = true }
    nextNumber = nextNumber + 1
    pieces[piece.number] = piece   -- already in the others' way while it is written
    local operations = {}
    for _, need in ipairs(entry.needs) do operations[#operations + 1] = { "remove", key, need[1], need[2] } end
    inventoryTransaction(operations, { { "INSERT INTO rp_furniture(id, map, kind, x, y, z, yaw, building, " ..
        "`character`, owner, at) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        { piece.number, MAP, entry.row, x, y, z, yaw, building, character, owner, os.time() } } },
        function(ok, problem)
            if pieces[piece.number] ~= piece then return end
            if not ok then
                pieces[piece.number] = nil
                if not WHY[problem] then print("cannot place furniture: " .. problem) end
                return tell(player, WHY[problem] or "Nie udało się.")
            end
            piece.writing = false
            stand(piece)
            print(string.format("[furniture] %s placed a %s (number %d) at %d %d %d%s", owner, entry.row, piece.number,
                math.floor(x), math.floor(y), math.floor(z),
                building > 0 and " in building " .. building or ""))
            if isElement(player) then
                exports.rp_inventory:changed(player)
                tell(player, "Postawione: " .. entry.name .. ".")
            end
        end)
end)

-- ---- a piece ----
local function near(player, piece)
    local x, y, z = getPlayerPosition(player)
    if not x or getPlayerDimension(player) ~= 0 then return false end
    local range = USE + 150
    return (x - piece.x) ^ 2 + (y - piece.y) ^ 2 + (z - piece.z - ABOVE) ^ 2 <= range * range
end

-- taking a piece back: who placed it, the owner of the building it stands in, and the staff
local function mayUse(player, piece)
    if idOf(player) == piece.character or hasPermission(player, "rp.admin.buildings") then return true end
    return piece.building ~= 0 and exports.rp_building:buildingRole(player, piece.building) == "owner"
end

-- opening a chest: also the household of the building it stands in
local function mayOpen(player, piece)
    return mayUse(player, piece) or
        (piece.building ~= 0 and exports.rp_building:buildingRole(player, piece.building) == "member")
end

local function pieceData(player, state)
    local piece = state.piece
    local mine = idOf(player) == piece.character
    return { title = piece.kind.name, owner = piece.owner, about = ABOUT[piece.kind.kind],
        canWork = piece.kind.kind == "workshop",
        canSleep = piece.kind.kind == "bed" and mine,
        isHome = piece.kind.kind == "bed" and exports.rp_characters:homeTag(player) == homeTag(piece),
        canTake = mayUse(player, piece), confirm = state.confirm == true,
        refund = on("refund") and mine, message = state.message or "" }
end

local function showPiece(player, state)
    if state.shown then
        setUIData(player, PIECE, pieceData(player, state))
    else
        state.shown = true
        showUI(player, PIECE, { data = pieceData(player, state) })
    end
end

-- what goes with a piece when it is gone: its place of the world, a bed's home, the work at it, the windows about it
local function gone(piece)
    pieces[piece.number] = nil
    if piece.handle then destroyFurniture(piece.handle) end
    if piece.object then
        byObject[piece.object] = nil
        destroyWorldObject(piece.object)
    end
    if piece.kind.kind == "bed" then exports.rp_characters:clearHome(homeTag(piece)) end
    if piece.kind.kind == "workshop" then exports.rp_crafting:closeAt(piece.x, piece.y, piece.z + ABOVE) end
    local looking = {}
    for player, state in pairs(windows) do
        if state.piece == piece then looking[#looking + 1] = { player, closePiece } end
    end
    for player, state in pairs(chests) do
        if state.piece == piece then looking[#looking + 1] = { player, closeChest } end
    end
    for _, one in ipairs(looking) do one[2](one[1]) end
end

-- the piece goes back into the things of who made it; a chest only when it is empty
local function takeBack(player, piece)
    if pieces[piece.number] ~= piece or piece.writing or not mayUse(player, piece) then return end
    piece.writing = true
    local function go(stacks)
        local key = keyOf(player)
        if stacks and #stacks > 0 then
            piece.writing = false
            return tell(player, "Najpierw opróżnij skrzynię.")
        end
        local operations = {}
        local refunded = on("refund") and idOf(player) == piece.character and key ~= nil
        if refunded then
            for _, need in ipairs(piece.kind.needs) do operations[#operations + 1] = { "add", key, need[1], need[2] } end
        end
        if stacks then operations[#operations + 1] = { "destroy", chestKey(piece) } end
        local statement = { "DELETE FROM rp_furniture WHERE id = ?", { piece.number } }
        local function done(ok, problem)
            piece.writing = false
            if pieces[piece.number] ~= piece then return end
            if not ok then
                if not WHY[problem] then print("cannot take furniture back: " .. tostring(problem)) end
                return tell(player, WHY[problem] or "Nie udało się.")
            end
            print("[furniture] number " .. piece.number .. " (" .. piece.kind.row .. ") taken back by " ..
                (isElement(player) and getPlayerName(player) or "?"))
            gone(piece)
            if isElement(player) then
                exports.rp_inventory:changed(player)
                tell(player, "Zabrane: " .. piece.kind.name .. (refunded and ". Materiały wracają do ciebie." or "."))
            end
        end
        if #operations == 0 then return dbQuery(statement[1], statement[2], done) end
        inventoryTransaction(operations, { statement }, done)
    end
    if piece.kind.kind ~= "chest" then return go(nil) end
    getContainerItems(chestKey(piece), function(ok, stacks)
        if not ok then
            piece.writing = false
            return print("cannot look into a chest: " .. stacks)
        end
        go(stacks)
    end)
end

-- for the administration: the nearest piece within 5 m of the player goes; its name, or false. What a chest holds is
-- not destroyed: its container stays in the database.
function removeNear(player)
    local x, y, z = getPlayerPosition(player)
    if not x then return false end
    local best, how
    for _, piece in pairs(pieces) do
        local away = (piece.x - x) ^ 2 + (piece.y - y) ^ 2 + (piece.z - z) ^ 2
        if away <= 500 * 500 and (not how or away < how) then best, how = piece, away end
    end
    if not best or best.writing then return false end
    best.writing = true
    dbQuery("DELETE FROM rp_furniture WHERE id = ?", { best.number }, function(ok, problem)
        best.writing = false
        if not ok then return print("cannot remove furniture: " .. problem) end
        if pieces[best.number] ~= best then return end
        print("[furniture] number " .. best.number .. " (" .. best.kind.row .. ") removed by the staff" ..
            (best.kind.kind == "chest" and "; its things stay in " .. chestKey(best) or ""))
        gone(best)
    end)
    return best.kind.name .. " (" .. best.owner .. ")"
end

-- a building with furniture in it is not taken down: nothing would hold the furniture, and what a chest holds
addEventHandler("rp:beforeDemolish", function(building)
    for _, piece in pairs(pieces) do
        if piece.building == building then return cancelEvent("Najpierw zabierz meble ze środka.") end
    end
end)

-- ---- a chest ----
local function rowsFrom(stacks)
    local rows = {}
    for _, stack in ipairs(stacks) do
        local known = ITEMS[stack.item]
        rows[#rows + 1] = { id = tostring(stack.id), name = nameOfItem(stack.item), amount = stack.amount,
            state = exports.rp_inventory:stackState(stack),
            weight = (string.format("%.1f", (known and known.weight * stack.amount or 0) / 1000):gsub("%.", ",")) }
    end
    return rows
end

local function find(stacks, id)
    for _, stack in ipairs(stacks) do
        if tostring(stack.id) == id then return stack end
    end
end

local function kilograms(grams)
    return (string.format("%.1f", grams / 1000):gsub("%.", ","))
end

local function chestData(player, state)
    local from = state.side == "mine" and state.mine or state.theirs
    local stack = state.stack and find(from, state.stack)
    if not stack then state.side, state.stack = nil, nil end
    return { title = state.piece.kind.name, owner = state.piece.owner,
        mine = rowsFrom(state.mine), theirs = rowsFrom(state.theirs),
        side = state.side or "", selected = state.stack or "",
        selectedName = stack and nameOfItem(stack.item) or "", selectedAmount = stack and stack.amount or 0,
        mineWeight = state.mineInfo and kilograms(state.mineInfo.weight) or "0",
        chestWeight = state.theirInfo and kilograms(state.theirInfo.weight) or "0",
        chestCapacity = state.theirInfo and kilograms(state.theirInfo.capacity) or "∞",
        used = #state.theirs, slots = state.piece.kind.slots,
        canTake = mayUse(player, state.piece), confirm = state.confirm == true, message = state.message or "" }
end

local function refreshChest(player, state)
    local key = keyOf(player)
    if not key then return end
    getContainerItems(key, function(ok, mine, mineInfo)
        if chests[player] ~= state or not isElement(player) then return end
        if not ok then return print("cannot read an inventory: " .. mine) end
        getContainerItems(chestKey(state.piece), function(read, theirs, theirInfo)
            if chests[player] ~= state or not isElement(player) then return end
            if not read then return print("cannot look into a chest: " .. theirs) end
            state.mine, state.mineInfo, state.theirs, state.theirInfo = mine, mineInfo, theirs, theirInfo
            local data = chestData(player, state)
            if state.shown then
                setUIData(player, CHEST, data)
            else
                state.shown = true
                showUI(player, CHEST, { data = data })
            end
        end)
    end)
end

local function refreshChests(piece)
    for player, state in pairs(chests) do
        if state.piece == piece then refreshChest(player, state) end
    end
end

local PUT = { full = "W skrzyni nie ma już miejsca.", ["too-heavy"] = "Skrzynia więcej nie pomieści." }

local function move(player, state, side, typed)
    local piece = state.piece
    if state.busy or piece.writing or pieces[piece.number] ~= piece or not able(player) then return end
    if not mayOpen(player, piece) then
        state.message = "Zamknięte: to nie twoja skrzynia."
        return refreshChest(player, state)
    end
    if not near(player, piece) then
        state.message = "Za daleko od skrzyni."
        return refreshChest(player, state)
    end
    if state.side ~= side then return end
    local stack = find(side == "mine" and state.mine or state.theirs, state.stack)
    if not stack then return refreshChest(player, state) end
    local amount = math.tointeger(tonumber(typed))
    if not amount or amount < 1 or amount > stack.amount then
        state.message = "Podaj liczbę od 1 do " .. stack.amount .. "."
        return refreshChest(player, state)
    end
    local from, to = keyOf(player), chestKey(piece)
    if side ~= "mine" then from, to = to, from end
    state.busy = true
    inventoryTransaction({ { "move", from, stack.id, to, amount } }, function(ok, result)
        state.busy = false
        local why = not ok and (side == "mine" and PUT[result] or WHY[result])
        if not ok and not why then print("cannot move a thing: " .. result) end
        if isElement(player) then exports.rp_inventory:changed(player) end
        if chests[player] == state then
            state.side, state.stack = nil, nil
            state.message = ok and ((side == "mine" and "Włożone: " or "Wyjęte: ") .. result[1].amount .. " × " ..
                nameOfItem(result[1].item) .. ".") or why or "Nie udało się."
        end
        refreshChests(piece)
    end)
end

-- ---- the asking ----
addEventHandler("onPlayerInteract", function(object)
    local piece = byObject[object]
    local player = source
    if not piece or piece.writing or not able(player) or menus[player] or windows[player] or chests[player] or
        not idOf(player) then
        return
    end
    if piece.kind.kind == "chest" then
        if not mayOpen(player, piece) then return tell(player, "Zamknięte: to nie twoja skrzynia.") end
        local state = { piece = piece, mine = {}, theirs = {} }
        chests[player] = state
        return refreshChest(player, state)
    end
    local state = { piece = piece }
    windows[player] = state
    showPiece(player, state)
end)

addEventHandler("onPlayerUIEvent", function(file, action, values)
    local player = source
    if file == MENU then
        local state = menus[player]
        if not state then return end
        if action == "close" then return closeMenu(player) end
        if action == "buildings" then
            closeMenu(player)
            return exports.rp_building:openMenuFor(player)
        end
        local group = action:match("^group_([a-z]+)$")
        if group then
            state.group, state.selected, state.message = group, nil, nil
            return refreshMenu(player, state)
        end
        local row = action:match("^select_([%w_]+)$")
        if row and catalog[row] then
            state.selected, state.message = row, nil
            return refreshMenu(player, state)
        end
        row = action:match("^place_([%w_]+)$")
        if row then return askToPlace(player, state, row) end
    elseif file == PIECE then
        local state = windows[player]
        if not state then return end
        if action == "close" then return closePiece(player) end
        local piece = state.piece
        if pieces[piece.number] ~= piece or not able(player) then return closePiece(player) end
        if not near(player, piece) then
            state.message = "Za daleko."
            return showPiece(player, state)
        end
        if action == "work" and piece.kind.kind == "workshop" then
            closePiece(player)
            return exports.rp_crafting:openAt(player, piece.kind.workshop, piece.x, piece.y, piece.z + ABOVE)
        end
        if action == "sleep" and piece.kind.kind == "bed" and idOf(player) == piece.character then
            state.message = exports.rp_characters:setHome(player, homeTag(piece)) and
                "Po śmierci wrócisz tutaj." or "Nie udało się."
            return showPiece(player, state)
        end
        if action == "take" and mayUse(player, piece) then
            state.confirm = true
            return showPiece(player, state)
        end
        if action == "take_confirm" and state.confirm and mayUse(player, piece) then
            closePiece(player)
            return takeBack(player, piece)
        end
    elseif file == CHEST then
        local state = chests[player]
        if not state then return end
        if action == "close" then return closeChest(player) end
        local piece = state.piece
        if pieces[piece.number] ~= piece or not able(player) then return closeChest(player) end
        local side, id = action:match("^select_(%a+)_(%d+)$")
        if side == "mine" or side == "chest" then
            state.side, state.stack, state.message = side, id, nil
            return refreshChest(player, state)
        end
        if action == "put" then return move(player, state, "mine", values.amount) end
        if action == "get" then return move(player, state, "chest", values.amount) end
        if action == "take" and mayUse(player, piece) then
            state.confirm = true
            return refreshChest(player, state)
        end
        if action == "take_confirm" and state.confirm and mayUse(player, piece) then
            if not near(player, piece) then
                state.message = "Za daleko od skrzyni."
                return refreshChest(player, state)
            end
            if #state.theirs > 0 then
                state.confirm, state.message = false, "Najpierw opróżnij skrzynię."
                return refreshChest(player, state)
            end
            closeChest(player)
            return takeBack(player, piece)
        end
    end
end)

-- who walks away from a piece has its window closed
setTimer(function()
    local far = {}
    for player, state in pairs(windows) do
        if not able(player) or not near(player, state.piece) then far[#far + 1] = { player, closePiece } end
    end
    for player, state in pairs(chests) do
        if not able(player) or not near(player, state.piece) then far[#far + 1] = { player, closeChest } end
    end
    for _, one in ipairs(far) do one[2](one[1]) end
end, 1000, 0)

-- ---- the way in and out ----
addEventHandler("rp:openFurniture", function() openMenuFor(source) end)

addEventHandler("rp:characterEntered", function()
    closeAll(source)
    endPlacing(source)
end)

addEventHandler("onPlayerWasted", function()
    closeAll(source)
    endPlacing(source)
end)

addEventHandler("onPlayerQuit", function()
    menus[source], windows[source], chests[source], placing[source] = nil, nil, nil, nil
end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "Meble: B, potem przycisk Meble; przy meblu klawisz E.")
end)

addEventHandler("onResourceStop", function() exports.rp_building:setFurnitureMenu(false) end)

load()
readPieces()
exports.rp_building:setFurnitureMenu(true)
