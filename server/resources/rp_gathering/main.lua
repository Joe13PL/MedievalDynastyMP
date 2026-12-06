-- Gathering. The platform has checked that the character is near what it asks for; here is checked that the thing is
-- really there (the world's catalog), that nobody has taken it, and that the character has the tool. When the work's
-- time is over, one transaction gives what comes of it, wears the tool and writes down that it is gone and until when;
-- the primary key of that record lets only one have it. The work teaches what the game says (rp_skills), in the same
-- transaction. What is gone is taken out of every player's world.
local MAP = getServerMap()
local SEASONS = { spring = true, summer = true, autumn = true, winter = true }
local CACHED_SQUARES = 48

local layers = {}      -- layer -> { layer, use, tool, label, regrow, forever, items, branches, logs, reward, number }
local cellSize         -- of a square of the catalog; nil without one
local squares = {}     -- "cx_cy" -> { number = { x, y, z, ... } } or false; read when first asked for
local order = {}       -- the squares read, oldest first
local taken = {}       -- "layer x y" -> { layer, x, y, regrow = the day it grows back on, 0 = never }
local ready = false    -- what was taken before has been read
local covered = {}     -- "layer x y" -> { layer, x, y, by = how many cover it }: under buildings
local covers = {}      -- the coverer's name -> { "layer x y", ... }
local working = {}     -- player -> { entry, x, y, z, left, from = { x, y, z }, model, shown, writing }

dbMigrate({
    [[CREATE TABLE rp_gathered(
        map VARCHAR(16) NOT NULL, layer VARCHAR(64) NOT NULL, x INTEGER NOT NULL, y INTEGER NOT NULL,
        regrow INTEGER NOT NULL, `character` INTEGER NOT NULL,
        PRIMARY KEY(map, layer, x, y))]],
})

local function number(name, least, most, otherwise)
    return math.max(least, math.min(most, math.tointeger(tonumber(get(name))) or otherwise))
end

-- the setting, or "auto": the world's own (rp_world), summer where there is none
local function season()
    local named = tostring(get("season"))
    if SEASONS[named] then return named end
    return getWorldSeason() or "summer"
end

local function tell(player, text)
    if isElement(player) then exports.rp_chat:notice(player, text) end
end

local function able(player)
    return isElement(player) and isPlayerSpawned(player) and not isPlayerDead(player)
end

local function keyOfThing(layer, x, y)
    return layer .. " " .. x .. " " .. y
end

-- ---- the catalog ----
local ITEMS = exports.rp_inventory:describeItems()
local here = {}   -- the game's item -> the gamemode's name of it
for name, item in pairs(ITEMS) do here[item.game or name] = name end

-- the catalog's lists of what comes of something, in the gamemode's names: { { item, least, most } }
local function given(list)
    local out = {}
    for _, entry in ipairs(type(list) == "table" and list or {}) do
        local name = type(entry) == "table" and here[entry[1]]
        local least, most = math.tointeger(entry[2]), math.tointeger(entry[3])
        if name and least and most and most > 0 and most <= 1000 and least >= -1000 and least <= most then
            out[#out + 1] = { name, least, most }
        end
    end
    return out
end

local function readJson(path)
    if not fileExists(path) then return nil end
    local text, why = fileRead(path)
    local data = text and fromJSON(text)
    if type(data) ~= "table" or data.format ~= 1 then
        print("the world's catalog " .. path .. " cannot be read: " .. tostring(why or "not a catalog"))
        return nil
    end
    return data
end

local function load()
    local data = readJson(MAP .. "/layers.json")
    local size = data and math.tointeger(data.cell)
    if not data or not size or size < 100 or type(data.layers) ~= "table" then return end
    local count = 0
    for index, entry in ipairs(data.layers) do
        local name = type(entry) == "table" and entry.layer
        if type(name) == "string" and name:match("^[%w_]+$") and #name <= 64 and not layers[name] then
            local seasons = {}
            for key in pairs(SEASONS) do seasons[key] = given(type(entry.items) == "table" and entry.items[key]) end
            local logs = {}
            for _, log in ipairs(type(entry.logs) == "table" and entry.logs or {}) do
                local item, amount = here[log[1]], math.tointeger(log[2])
                if item and amount and amount > 0 and amount <= 8 then logs[#logs + 1] = { item, amount } end
            end
            if entry.use == "pick" or entry.use == "fell" or entry.use == "mine" then
                layers[name] = { layer = name, number = tostring(index - 1), use = entry.use,
                    tool = type(entry.tool) == "string" and entry.tool or nil,
                    label = type(entry.label) == "string" and entry.label or nil,
                    regrow = math.tointeger(entry.regrow) or 0, forever = entry.forever == true,
                    items = seasons, branches = given(entry.branches), logs = logs,
                    reward = { skill = entry.skill, technology = entry.tech } }
                count = count + 1
            end
        end
    end
    if count > 0 then
        cellSize = size
        print("the world's catalog of " .. MAP .. ": " .. count .. " layers")
    end
end

-- the square a place is in, read when first asked for; the least lately asked for goes when there are too many
local function square(x, y)
    local key = math.floor(x / cellSize) .. "_" .. math.floor(y / cellSize)
    if squares[key] ~= nil then return squares[key] end
    local data = readJson(MAP .. "/cell_" .. key .. ".json")
    squares[key] = data and type(data.objects) == "table" and data.objects or false
    order[#order + 1] = key
    if #order > CACHED_SQUARES then squares[table.remove(order, 1)] = nil end
    return squares[key]
end

-- whether a thing of that layer stands there, as the catalog says: its place, or nil
local function find(entry, x, y, z)
    local cell = cellSize and square(x, y)
    local places = cell and cell[entry.number]
    for i = 1, places and #places - 2 or 0, 3 do
        local px, py, pz = places[i], places[i + 1], places[i + 2]
        if math.abs(px - x) <= 2 and math.abs(py - y) <= 2 and math.abs(pz - z) <= 50 then return px, py, pz end
    end
end

-- ---- what the players are told ----
local VERBS = { pick = "Zbierz", fell = "Zetnij", mine = "Wydobywaj" }
local UNNAMED = { pick = "roślinę", fell = "drzewo", mine = "skałę" }

local function nameOf(entry)
    return entry.label or UNNAMED[entry.use]
end

-- what can be had of it now: nothing of a plant out of its season
local function yields(entry)
    if entry.use == "fell" then return #entry.logs > 0 or #entry.branches > 0 end
    return #entry.items[season()] > 0
end

local function promptOf(entry)
    local prompt = VERBS[entry.use] .. ": " .. nameOf(entry)
    -- at most 64 bytes, never half a letter
    while #prompt > 64 do prompt = prompt:sub(1, utf8.offset(prompt, -1) - 1) end
    return prompt
end

local function sayKinds()
    local kinds, reach = {}, number("reach", 50, 1000, 300)
    for name, entry in pairs(layers) do
        if yields(entry) then kinds[name] = { prompt = promptOf(entry), reach = reach } end
    end
    if not setResourceKinds(kinds) then print("too many layers of the world to gather from") end
end

-- ---- what is gone ----
local function seasonDays()
    return math.max(1, math.min(1000, math.tointeger(tonumber(get("rp_inventory.daysPerSeason"))) or 3))
end

-- the day it grows back on; 0 = never
local function growsBack(entry)
    local today = getItemStamp()
    if entry.forever or entry.regrow <= 0 or today <= 0 then return 0 end
    return today + entry.regrow * seasonDays()
end

-- fell: it was just felled, and falls before those who see it
local function takeOut(layer, x, y, regrow, fell)
    taken[keyOfThing(layer, x, y)] = { layer = layer, x = x, y = y, regrow = regrow }
    if not setResourceTaken(layer, x, y, true, fell) then print("too much of the world is gone to take more out of it") end
end

local function putBack(thing)
    local key = keyOfThing(thing.layer, thing.x, thing.y)
    taken[key] = nil
    if not covered[key] then setResourceTaken(thing.layer, thing.x, thing.y, false) end
end

-- ---- what is under something built ----
local MOST_UNDER = 500   -- the things one covering may hide

-- for the rest of the gamemode: what the coverer of that name hid comes out again, unless it was gathered
function uncover(name)
    local list = covers[name]
    if not list then return end
    covers[name] = nil
    for _, key in ipairs(list) do
        local thing = covered[key]
        thing.by = thing.by - 1
        if thing.by == 0 then
            covered[key] = nil
            if not taken[key] then setResourceTaken(thing.layer, thing.x, thing.y, false) end
        end
    end
end

-- for the rest of the gamemode: the trees, plants, stones and deposits of the catalog on that ground (the middle, half
-- the sides before turning, the turn in degrees) are out of everybody's world and cannot be gathered, until
-- uncover(name). It grows back to nothing under there either. How many they are.
function cover(name, x, y, hx, hy, yaw)
    if type(name) ~= "string" then return 0 end
    uncover(name)
    if not cellSize then return 0 end
    for _, value in ipairs({ x, y, hx, hy, yaw }) do
        if type(value) ~= "number" or value ~= value or math.abs(value) > 2.0e7 then return 0 end
    end
    if hx < 0 or hy < 0 or hx > 5000 or hy > 5000 then return 0 end
    local turn = math.rad(yaw)
    local c, s = math.cos(turn), math.sin(turn)
    local wide, deep = math.abs(c) * hx + math.abs(s) * hy, math.abs(s) * hx + math.abs(c) * hy
    local list = {}
    for cx = math.floor((x - wide) / cellSize), math.floor((x + wide) / cellSize) do
        for cy = math.floor((y - deep) / cellSize), math.floor((y + deep) / cellSize) do
            local cell = square(cx * cellSize, cy * cellSize)
            for layer, entry in pairs(cell and layers or {}) do
                local places = cell[entry.number]
                for i = 1, places and #places - 2 or 0, 3 do
                    local px, py = places[i], places[i + 1]
                    local a, b = (px - x) * c + (py - y) * s, -(px - x) * s + (py - y) * c
                    if math.abs(a) <= hx and math.abs(b) <= hy and #list < MOST_UNDER then
                        local key = keyOfThing(layer, px, py)
                        local thing = covered[key]
                        if not thing then
                            thing = { layer = layer, x = px, y = py, by = 0 }
                            covered[key] = thing
                            if not setResourceTaken(layer, px, py) then
                                print("too much of the world is gone to take more out of it")
                            end
                        end
                        thing.by = thing.by + 1
                        list[#list + 1] = key
                    end
                end
            end
        end
    end
    covers[name] = list
    return #list
end

local function readTaken()
    dbQuery("SELECT layer, x, y, regrow FROM rp_gathered WHERE map = ?", { MAP }, function(ok, rows)
        if not ok then return print("cannot read what was gathered: " .. rows) end
        for _, row in ipairs(rows) do takeOut(row.layer, row.x, row.y, row.regrow) end
        ready = true
    end)
end

-- every few seconds: what has had its time grows back
setTimer(function()
    local today = getItemStamp()
    if not ready or today <= 0 then return end
    local grown = {}
    for _, thing in pairs(taken) do
        if thing.regrow > 0 and today >= thing.regrow and #grown < 100 then grown[#grown + 1] = thing end
    end
    for _, thing in ipairs(grown) do
        putBack(thing)
        dbQuery("DELETE FROM rp_gathered WHERE map = ? AND layer = ? AND x = ? AND y = ?",
            { MAP, thing.layer, thing.x, thing.y })
    end
end, 5000, 0)

-- ---- the work ----
local DOING = { fell = "Ścinasz: ", mine = "Wydobywasz: ", pick = "Zbierasz: " }

-- the bar at the bottom of the screen, and the work's tool in the hand: with an axe or a pickaxe the character swings
-- it. false: the character is busy with something else
local function show(player, job)
    local use = job.entry.use
    if not exports.rp_ui:startWork(player, "gathering", DOING[use] .. nameOf(job.entry), job.left,
        use ~= "pick" and job.model ~= nil) then
        return false
    end
    if job.model then job.shown = exports.rp_inventory:showInHand(player, job.model) end
    return true
end

-- the picture of a work that is over, or given up
local function hide(player, job)
    exports.rp_ui:endWork(player, "gathering")
    if job.shown then exports.rp_inventory:showInHand(player, false) end
    job.shown = false
end

local function finish(player, why)
    local job = working[player]
    if not job then return end
    working[player] = nil
    if isElement(player) then hide(player, job) end
    if why then tell(player, why) end
end

local TOOL_NAMES = { axe = "siekiery", pickaxe = "kilofa", knife = "noża", shovel = "łopaty", scythe = "sierpa",
    hoe = "motyki" }

-- the tool the work would wear: the one in the hand first, else the most worn one that is not spoiled
local function toolIn(stacks, tool, held)
    local best, bestLeft
    for _, stack in ipairs(stacks) do
        local known = ITEMS[stack.item]
        if known and known.tool == tool and exports.rp_inventory:stackWorth(stack) > 0 then
            if stack.item == held then return stack end
            local left = stack.uses or known.wear or 0
            if not best or left < bestLeft then best, bestLeft = stack, left end
        end
    end
    return best
end

local function secondsFor(entry)
    if entry.use == "fell" then return number("fellSeconds", 1, 600, 12) end
    if entry.use == "mine" then return number("mineSeconds", 1, 600, 6) end
    return number("pickSeconds", 1, 600, 2)
end

local function roll(list, into)
    for _, one in ipairs(list) do
        local amount = math.random(one[2], one[3])   -- a least under nothing is a chance of none
        if amount > 0 then into[#into + 1] = { one[1], amount } end
    end
end

local function listed(things)
    local parts = {}
    for _, one in ipairs(things) do parts[#parts + 1] = one[2] .. " × " .. (ITEMS[one[1]].name or one[1]) end
    return table.concat(parts, ", ")
end

local WHY = { full = "Nie masz już miejsca na to, co zbierasz.", ["too-heavy"] = "Więcej nie udźwigniesz.",
    ["no-item"] = "Narzędzia już nie masz.", ["no-uses"] = "Tym narzędziem się nie da." }

-- the work is over: what comes of it, in one transaction with the tool's wear and the record that it is gone
local function complete(player, job, stacks)
    local entry = job.entry
    local id = exports.rp_characters:getCharacterId(player)
    local key = "rp:character:" .. id
    local operations, statements, got, piles = {}, {}, {}, {}
    if entry.tool then
        local tool = toolIn(stacks, entry.tool, exports.rp_inventory:heldItem(player) or nil)
        if not tool then return finish(player, "Potrzebujesz " .. (TOOL_NAMES[entry.tool] or entry.tool) .. ".") end
        local known = ITEMS[tool.item]
        local wear = number(entry.use == "mine" and "mineWear" or "fellWear", 0, 100000, 5)
        if known.wear and wear > 0 then operations[#operations + 1] = { "spend", key, tool.id, wear, known.broken } end
    end
    if entry.use == "fell" then
        roll(entry.branches, got)
    else
        roll(entry.items[season()], got)
    end
    for _, one in ipairs(got) do operations[#operations + 1] = { "add", key, one[1], one[2] } end
    -- the logs of a felled tree lie by it, each on its own: they are heavy
    local logs = 0
    for _, log in ipairs(entry.logs) do
        for _ = 1, log[2] do
            logs = logs + 1
            local angle = logs * 2.4   -- spread about the trunk
            local pile = exports.rp_inventory:newPile(job.x + math.floor(math.cos(angle) * 90),
                job.y + math.floor(math.sin(angle) * 90), job.z + 20, 0, log[1], 1)
            if not pile then
                for _, made in ipairs(piles) do exports.rp_inventory:pileDone(made, false) end
                return finish(player, "Na świecie leży już za dużo rzeczy, żeby ułożyć kłody.")
            end
            piles[#piles + 1] = pile.number
            operations[#operations + 1] = pile.operation
            statements[#statements + 1] = pile.statement
        end
    end
    local regrow = entry.use ~= "mine" and growsBack(entry)
    if regrow then
        statements[#statements + 1] = { "INSERT INTO rp_gathered(map, layer, x, y, regrow, `character`) " ..
            "VALUES(?, ?, ?, ?, ?, ?)", { MAP, entry.layer, job.x, job.y, regrow, id } }
    end
    if #operations == 0 then
        return finish(player, "Nic tu teraz nie ma.")
    end
    local taught = exports.rp_skills:reward(id, entry.reward)
    for _, statement in ipairs(taught.statements) do statements[#statements + 1] = statement end
    job.writing = true
    inventoryTransaction(operations, statements, function(ok, why)
        for _, made in ipairs(piles) do exports.rp_inventory:pileDone(made, ok) end
        if ok and isElement(player) then exports.rp_skills:rewarded(player, id, taught.parts) end
        if ok and regrow then takeOut(entry.layer, job.x, job.y, regrow, entry.use == "fell") end
        if not ok and not WHY[why] and not why:find("rp_gathered", 1, true) then print("cannot gather: " .. why) end
        if working[player] == job then
            working[player] = nil
            if isElement(player) then hide(player, job) end
        end
        if not isElement(player) then return end
        if ok then
            local said = #got > 0 and ("Zebrano: " .. listed(got) .. ".") or "Zebrano."
            if logs > 0 then said = said .. " Kłody (" .. logs .. ") leżą obok pnia." end
            tell(player, said)
        else
            tell(player, why:find("rp_gathered", 1, true) and "Ktoś był szybszy." or WHY[why] or "Nie udało się.")
        end
        exports.rp_inventory:changed(player)
    end)
end

addEventHandler("onPlayerUseResource", function(layer, x, y, z)
    local player = source
    local entry = layers[layer]
    if not ready or not entry or not able(player) then return end
    if working[player] then return end   -- one thing at a time
    local id = exports.rp_characters:getCharacterId(player)
    if not id then return end
    local px, py, pz = find(entry, x, y, z)
    if not px then return end            -- the catalog knows nothing there: a client's own invention
    local at = keyOfThing(layer, px, py)
    if taken[at] or covered[at] then
        setResourceTaken(layer, px, py)
        return
    end
    if not yields(entry) then return tell(player, "Nic tu teraz nie ma.") end
    local cx, cy, cz = getPlayerPosition(player)
    if not cx then return end
    local job = { entry = entry, x = px, y = py, z = pz, left = secondsFor(entry), from = { x = cx, y = cy, z = cz } }
    working[player] = job
    -- the tool is looked for before the work begins, and again when it is done
    getContainerItems("rp:character:" .. id, function(ok, stacks)
        if working[player] ~= job or not isElement(player) then return end
        if not ok then
            print("cannot read the things for gathering: " .. stacks)
            return finish(player, "Nie udało się.")
        end
        if entry.tool then
            local tool = toolIn(stacks, entry.tool, exports.rp_inventory:heldItem(player) or nil)
            if not tool then return finish(player, "Potrzebujesz " .. (TOOL_NAMES[entry.tool] or entry.tool) .. ".") end
            job.model = ITEMS[tool.item].model
        end
        if not show(player, job) then return finish(player, "Najpierw skończ to, co robisz.") end
        job.started = true
    end)
end)

-- once a second: the work goes on; who steps away gives it up
setTimer(function()
    local going = {}
    for player, job in pairs(working) do going[#going + 1] = { player, job } end
    for _, one in ipairs(going) do
        local player, job = one[1], one[2]
        if working[player] == job and job.started and not job.writing then
            if not able(player) then
                finish(player, "Praca przerwana.")
            else
                local x, y, z = getPlayerPosition(player)
                local away = number("moveAway", 10, 100000, 150)
                if not x or (x - job.from.x) ^ 2 + (y - job.from.y) ^ 2 + (z - job.from.z) ^ 2 > away * away then
                    finish(player, "Odchodzisz: praca przerwana.")
                else
                    job.left = job.left - 1
                    if job.left <= 0 then
                        job.writing = true
                        getContainerItems("rp:character:" .. exports.rp_characters:getCharacterId(player),
                            function(ok, stacks)
                                if working[player] ~= job or not isElement(player) then return end
                                job.writing = false
                                if not ok then return finish(player, "Nie udało się.") end
                                if not able(player) then return finish(player, "Praca przerwana.") end
                                local at = keyOfThing(job.entry.layer, job.x, job.y)
                                if taken[at] then return finish(player, "Ktoś był szybszy.") end
                                if covered[at] then return finish(player, "Tu stoi już budynek.") end
                                complete(player, job, stacks)
                            end)
                    end
                end
            end
        end
    end
end, 1000, 0)

addEventHandler("onPlayerWasted", function() finish(source, "Praca przerwana.") end)
addEventHandler("rp:workCancelled", function(kind)
    local job = working[source]
    if kind == "gathering" and job and not job.writing then finish(source, "Przerywasz pracę.") end
end)
addEventHandler("onPlayerQuit", function() working[source] = nil end)
addEventHandler("onResourceStop", function()
    for player, job in pairs(working) do
        if isElement(player) then hide(player, job) end
    end
end)

addEventHandler("onSettingChange", function(name)
    if name == "season" or name == "reach" then sayKinds() end
end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "E — zbieraj, ścinaj i wydobywaj to, na co patrzysz.")
end)

load()
if cellSize then
    local said = season()
    sayKinds()
    readTaken()
    -- a new season: other plants may be gathered
    setTimer(function()
        local now = season()
        if now ~= said then
            said = now
            sayKinds()
        end
    end, 2000, 0)
end
