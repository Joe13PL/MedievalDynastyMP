-- Farming. What may be marked out and worked on is decided here; the platform keeps the fields and what is in their
-- squares in everybody's world, and hands over the marking out of one (onPlayerPlace) and the asking to work on a
-- square (onPlayerUseField) after checking that the character is near. A work on a square takes its time, and then one
-- transaction: what is put into the ground or comes out of it, the tool's wear, the square's new state and what it
-- teaches, so none of them happens without the others. Plants grow a stage with every season of the world; how many
-- have gone by is counted here and kept, so a restart loses nothing.
local WINDOW = "ui/field.rml"
local MAP = getServerMap()
local FILE = "crops.json"
local SQUARE = 200                                   -- cm: the game's
local SEASONS = { "spring", "summer", "autumn", "winter" }
local SEASON_NAMES = { spring = "wiosna", summer = "lato", autumn = "jesień", winter = "zima" }
local SEASON_WHEN = { spring = "wiosną", summer = "latem", autumn = "jesienią", winter = "zimą" }
local TOOL_NAMES = { hoe = "motyki (drewnianą zrobisz pod ręką: C)", bag = "worka (prosty zrobisz pod ręką albo kupisz)",
    scythe = "sierpa albo kosy (kamienny sierp zrobisz pod ręką: C)" }
local ACTIONS = {
    plough = { tool = "hoe", doing = "Orzesz", setting = "ploughSeconds" },
    fertilize = { tool = "bag", doing = "Nawozisz", setting = "fertilizeSeconds" },
    sow = { tool = "bag", doing = "Siejesz", setting = "sowSeconds" },
    harvest = { tool = "scythe", doing = "Zbierasz plon", setting = "harvestSeconds" },
}

local crops = {}       -- row of the game's seeds -> { row, seed, name, item, plans = season -> { stages } }
local order = {}       -- their rows, by name
local fields = {}      -- number -> { number, x, y, z, across, along, character, owner, handle, object,
                       --             squares = square (from 1) -> { kind, crop, season, sown, fertilized },
                       --             claimed = square -> player, writing }
local byHandle = {}    -- the platform's field -> field
local byObject = {}    -- the post by a field -> field
local nextNumber       -- nil until the database has said which are taken
local clock            -- { abs, season, passed } once read; passed: the seasons gone by since farming began
local placing = {}     -- player -> true while marking out
local windows = {}     -- player -> { field, confirm, message }
local jobs = {}        -- player -> { field, square, action, crop, left, from, started, writing }
local chosen = {}      -- player -> the row of what they sow

dbMigrate({
    "CREATE TABLE rp_fields(id INTEGER PRIMARY KEY, map VARCHAR(16) NOT NULL, x REAL NOT NULL, y REAL NOT NULL, " ..
        "z REAL NOT NULL, across INTEGER NOT NULL, along INTEGER NOT NULL, `character` INTEGER NOT NULL, " ..
        "owner VARCHAR(64) NOT NULL, at INTEGER NOT NULL)",
    -- the squares that are not simply unploughed (square: from 1)
    "CREATE TABLE rp_squares(field INTEGER NOT NULL, square INTEGER NOT NULL, kind VARCHAR(16) NOT NULL, " ..
        "crop VARCHAR(32) NOT NULL, season VARCHAR(8) NOT NULL, sown INTEGER NOT NULL, fertilized INTEGER NOT NULL, " ..
        "PRIMARY KEY(field, square))",
    "CREATE TABLE rp_farm_clock(map VARCHAR(16) NOT NULL PRIMARY KEY, abs INTEGER NOT NULL, " ..
        "season INTEGER NOT NULL, passed INTEGER NOT NULL)",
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

local function keyOf(player)
    local id = idOf(player)
    return id and "rp:character:" .. id or nil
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
local FERTILIZER = here["fertilizer"]

local function nameOfItem(item)
    return ITEMS[item] and ITEMS[item].name or item
end

local function stagesOf(list)
    local out = {}
    for _, stage in ipairs(type(list) == "table" and list or {}) do
        local value = type(stage) == "table" and math.tointeger(stage.stage)
        if not value or value < 1 or value > 127 then return nil end
        local gives = {}
        for _, one in ipairs(type(stage.gives) == "table" and stage.gives or {}) do
            local item = type(one) == "table" and here[one[1]]
            local least, most = math.tointeger(one[2]), math.tointeger(one[3])
            if item and least and most and least >= 0 and least <= most and most > 0 and most <= 1000 then
                gives[#gives + 1] = { item, least, most }
            end
        end
        out[#out + 1] = { stage = value, gives = gives }
    end
    return #out > 0 and #out <= 32 and out or nil
end

local function cropOf(one)
    if type(one) ~= "table" or type(one.row) ~= "string" or not one.row:match("^[%w_]+$") or #one.row > 32 then return end
    local seed, item = math.tointeger(one.seed), here[one.item]
    if not seed or seed < 1 or seed > 14 or not item or type(one.plans) ~= "table" then return end
    local crop = { row = one.row, seed = seed, name = tostring(one.name or one.row):sub(1, 40), item = item, plans = {} }
    for _, plan in ipairs(one.plans) do
        local season = type(plan) == "table" and SEASON_NAMES[plan.season] and plan.season
        local stages = season and stagesOf(plan.stages)
        if stages then crop.plans[season] = stages end
    end
    return next(crop.plans) and crop or nil
end

local function load()
    if not fileExists(FILE) then
        return print("there is no catalog of the game's field plants (" .. FILE .. "): no farming")
    end
    local text, why = fileRead(FILE)
    local data = text and fromJSON(text)
    if type(data) ~= "table" or data.format ~= 1 or type(data.crops) ~= "table" then
        return print("the field plants in " .. FILE .. " cannot be read: " .. tostring(why or "not plants"))
    end
    for _, one in ipairs(data.crops) do
        local crop = cropOf(one)
        if crop and not crops[crop.row] then
            crops[crop.row] = crop
            order[#order + 1] = crop.row
        end
    end
    table.sort(order, function(a, b) return crops[a].name < crops[b].name end)
    print("the game's field plants: " .. #order)
end

local function open()
    return #order > 0
end

-- ---- the seasons ----
local function seasonNow()
    local date = exports.rp_world:getCalendar()
    if not date then return nil end
    for number, season in ipairs(SEASONS) do
        if season == date.season then return season, number, (date.year - 1) * 4 + number end
    end
end

-- the season in which what is sown in `sownIn` is first harvested, as words
local function harvestSeason(crop, sownIn)
    local start
    for number, season in ipairs(SEASONS) do
        if season == sownIn then start = number end
    end
    for index, stage in ipairs(crop.plans[sownIn]) do
        if #stage.gives > 0 then return SEASONS[(start + index - 2) % 4 + 1] end
    end
    return sownIn
end

-- what a square is now: its state, the stage of what grows, and its crop. nil stage: what was sown has withered away
local function view(square)
    if not square then return "unploughed" end
    if square.kind ~= "sown" then return square.kind end
    local crop = crops[square.crop]
    local plan = crop and crop.plans[square.season]
    if not plan or not clock then return "growing" end
    local stage = plan[math.max(0, clock.passed - square.sown) + 1]
    if not stage then return "unploughed" end
    return #stage.gives > 0 and "ready" or "growing", stage, crop
end

local function show(field, index)
    if not field.handle then return end
    local state, stage, crop = view(field.squares[index])
    setFieldSquare(field.handle, index, state, crop and crop.seed or 0, stage and stage.stage or 0)
end

-- what has withered away is forgotten, and every square shown as it is now
local function refresh(field)
    for index = 1, field.across * field.along do
        local square = field.squares[index]
        if square and square.kind == "sown" and clock and crops[square.crop] and view(square) == "unploughed" then
            field.squares[index] = nil
            dbQuery("DELETE FROM rp_squares WHERE field = ? AND square = ?", { field.number, index })
        end
        show(field, index)
    end
end

-- ---- the ground ----
-- two rectangles along the world's axes, with `more` between them
local function overlap(one, other, more)
    return one.x < other.x + other.across * SQUARE + more and other.x < one.x + one.across * SQUARE + more and
        one.y < other.y + other.along * SQUARE + more and other.y < one.y + one.along * SQUARE + more
end

local function ownedBy(character)
    local count = 0
    for _, field in pairs(fields) do
        if field.character == character then count = count + 1 end
    end
    return count
end

local function total()
    local count = 0
    for _ in pairs(fields) do count = count + 1 end
    return count
end

-- why this character may not mark out another field; nil when it may
local function barred(player)
    local character = idOf(player)
    if not character or not open() or not nextNumber then return "Nie możesz teraz wytyczyć pola." end
    if ownedBy(character) >= number("maxPerPlayer", 0, 100, 2) then return "Masz już najwięcej pól, ile można." end
    if total() >= number("maxPerServer", 0, 500, 100) then return "Na świecie jest już za dużo pól." end
end

local function centerOf(field)
    return field.x + field.across * SQUARE / 2, field.y + field.along * SQUARE / 2
end

local function middleOf(field, index)
    local i, j = (index - 1) // field.along, (index - 1) % field.along
    return field.x + (i + 0.5) * SQUARE, field.y + (j + 0.5) * SQUARE
end

local function away(player, field, index)
    local x, y, z = getPlayerPosition(player)
    if not x or getPlayerDimension(player) ~= 0 or math.abs(z - field.z) > 1500 then return math.huge end
    local mx, my = middleOf(field, index)
    return math.sqrt((x - mx) ^ 2 + (y - my) ^ 2)
end

-- ---- what stands in the world ----
local function post(field)
    local object = createWorldObject(field.x - 150, field.y - 150, field.z + 100, {
        label = cut("Pole: " .. field.owner, 64), prompt = cut("Pole (" .. field.owner .. ")", 64),
        useRange = 140, showRange = 1500, fallback = true })
    if object then
        field.object = object
        byObject[object] = field
    end
end

local function stand(field)
    field.handle = createField(field.x, field.y, field.z, field.across, field.along)
    if not field.handle then return print("too many fields: " .. field.number .. " is not shown") end
    byHandle[field.handle] = field
    local x, y = centerOf(field)
    exports.rp_gathering:cover("field " .. field.number, x, y, field.across * SQUARE / 2, field.along * SQUARE / 2, 0)
    post(field)
    refresh(field)
end

local function saveClock()
    dbQuery("INSERT INTO rp_farm_clock(map, abs, season, passed) VALUES(?, ?, ?, ?) ON CONFLICT(map) DO UPDATE SET " ..
        "abs = excluded.abs, season = excluded.season, passed = excluded.passed",
        { MAP, clock.abs, clock.season, clock.passed })
end

-- the seasons gone by since the last look: by the world's calendar, or, when that has jumped further than a year
-- (the length of a season was changed), by the seasons' order
local function pass()
    if not clock then return end
    local _, season, abs = seasonNow()
    if not season or (season == clock.season and abs == clock.abs) then return end
    local gone = abs - clock.abs
    if gone < 0 or gone > 4 then gone = (season - clock.season) % 4 end
    clock.abs, clock.season, clock.passed = abs, season, clock.passed + gone
    saveClock()
    if gone > 0 then
        for _, field in pairs(fields) do refresh(field) end
    end
end

local function readFields()
    dbQuery("SELECT COALESCE(MAX(id), 0) AS last FROM rp_fields", function(ok, rows)
        if not ok then return print("cannot read the fields: " .. rows) end
        local last = rows[1].last
        dbQuery("SELECT id, x, y, z, across, along, `character`, owner FROM rp_fields WHERE map = ? ORDER BY id",
            { MAP }, function(read, found)
                if not read then return print("cannot read the fields: " .. found) end
                for _, row in ipairs(found) do
                    fields[row.id] = { number = row.id, x = row.x, y = row.y, z = row.z, across = row.across,
                        along = row.along, character = row.character, owner = row.owner, squares = {}, claimed = {} }
                end
                dbQuery("SELECT field, square, kind, crop, season, sown, fertilized FROM rp_squares",
                    function(got, kept)
                        if not got then return print("cannot read the squares of the fields: " .. kept) end
                        for _, one in ipairs(kept) do
                            local field = fields[one.field]
                            if field then
                                field.squares[one.square] = { kind = one.kind, crop = one.crop, season = one.season,
                                    sown = one.sown, fertilized = one.fertilized == 1 }
                            end
                        end
                        for _, field in pairs(fields) do stand(field) end
                        nextNumber = last + 1
                    end)
            end)
    end)
end

-- the calendar is the world's, which reads its days first: the clock starts when it has them
local reading = false
local function startClock()
    local _, season, abs = seasonNow()
    if reading or not season then return end
    reading = true
    dbQuery("SELECT abs, season, passed FROM rp_farm_clock WHERE map = ?", { MAP }, function(ok, rows)
        if not ok then
            reading = false
            return print("cannot read the fields' seasons: " .. rows)
        end
        local kept = rows[1]
        clock = kept and { abs = kept.abs, season = kept.season, passed = kept.passed }
            or { abs = abs, season = season, passed = 0 }
        if not kept then saveClock() end
        pass()
        readFields()
    end)
end

-- ---- the marking out ----
local function endPlacing(player, why)
    if not placing[player] then return end
    placing[player] = nil
    if isElement(player) then
        exports.rp_ui:setTask(player, "")
        if why then tell(player, why) end
    end
end

local function limits()
    local side = math.floor(number("maxSide", 2, 16, 8))   -- the platform's fields are at least 2 squares a side
    return side, math.floor(number("maxSquares", 4, 256, 36))
end

local function startPlacing(player)
    if placing[player] or windows[player] or not able(player) then return end
    local why = barred(player)
    if why then return tell(player, why) end
    if not setPlayerPlacing(player, "Field", { field = true }) then return tell(player, "Nie udało się.") end
    placing[player] = true
    local side, most = limits()
    exports.rp_ui:setTask(player, cut("Wytyczasz pole: Enter — pierwszy róg, potem drugi; Backspace anuluje", 200))
    tell(player, "Pole może mieć bok od 4 do " .. side * 2 .. " m i razem do " .. most .. " kwadratów 2 × 2 m.")
end

addEventHandler("onPlayerPlaceCancel", function()
    endPlacing(source, "Wytyczanie anulowane.")
end)

addEventHandler("onPlayerPlace", function(row, x, y, z, _, across, along)
    local player = source
    if row ~= "Field" or not placing[player] or not across then return end
    endPlacing(player)
    if not able(player) then return end
    local why = barred(player)
    if why then return tell(player, why) end
    local side, most = limits()
    if across > side or along > side or across * along > most then
        return tell(player, "Za duże pole: " .. across * 2 .. " × " .. along * 2 .. " m. Bok do " .. side * 2 ..
            " m, razem do " .. most .. " kwadratów.")
    end
    local character = idOf(player)
    local owner = cut(exports.rp_characters:getCharacterName(player) or getPlayerName(player), 40)
    local field = { number = nextNumber, x = x, y = y, z = z, across = across, along = along, character = character,
        owner = owner, squares = {}, claimed = {}, writing = true }
    local spacing = number("rp_building.spacing", 0, 10000, 100)
    for _, other in pairs(fields) do
        if overlap(field, other, spacing) then return tell(player, "Za blisko innego pola.") end
    end
    local cx, cy = centerOf(field)
    local taken = exports.rp_building:groundBarred(cx, cy, across * SQUARE / 2, along * SQUARE / 2)
    if taken then return tell(player, taken) end
    nextNumber = nextNumber + 1
    fields[field.number] = field   -- already in the others' way while it is written
    dbQuery("INSERT INTO rp_fields(id, map, x, y, z, across, along, `character`, owner, at) " ..
        "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?)", { field.number, MAP, x, y, z, across, along, character, owner, os.time() },
        function(ok, problem)
            if fields[field.number] ~= field then return end
            if not ok then
                fields[field.number] = nil
                print("cannot mark out a field: " .. problem)
                return tell(player, "Nie udało się.")
            end
            field.writing = false
            stand(field)
            print(string.format("[farming] %s marked out a field of %d x %d (number %d) at %d %d %d", owner, across,
                along, field.number, math.floor(x), math.floor(y), math.floor(z)))
            tell(player, "Pole wytyczone. Stań na kwadracie i naciśnij E: najpierw orka motyką.")
        end)
end)

-- for rp_building: no building on a field
addEventHandler("rp:beforeBuild", function(x, y, hx, hy, yaw)
    local turn = math.rad(yaw)
    local wide = math.abs(math.cos(turn)) * hx + math.abs(math.sin(turn)) * hy
    local deep = math.abs(math.sin(turn)) * hx + math.abs(math.cos(turn)) * hy
    for _, field in pairs(fields) do
        local cx, cy = centerOf(field)
        if math.abs(cx - x) < field.across * SQUARE / 2 + wide and math.abs(cy - y) < field.along * SQUARE / 2 + deep then
            return cancelEvent("Tu jest pole.")
        end
    end
end)

addEventHandler("rp:openFields", function() startPlacing(source) end)

-- ---- the window ----
local function mayWork(player, field)
    return idOf(player) == field.character or tostring(get("anyoneWorks")) == "true"
end

local function mayRemove(player, field)
    return idOf(player) == field.character or hasPermission(player, "rp.admin.buildings")
end

local function have(stacks, item)
    local count = 0
    for _, stack in ipairs(stacks) do
        if stack.item == item and exports.rp_inventory:stackWorth(stack) > 0 then count = count + stack.amount end
    end
    return count
end

local KINDS = { unploughed = "niezaorane", fertilized = "nawiezione, do zaorania", ploughed = "zaorane, do siewu" }

local function linesOf(field)
    local counted, seen = {}, {}
    for index = 1, field.across * field.along do
        local square = field.squares[index]
        local state, _, crop = view(square)
        local text
        if crop and state == "ready" then
            text = crop.name .. ": do zbioru"
        elseif crop then
            local when = harvestSeason(crop, square.season)
            local stage = clock.passed - square.sown
            local first
            for i, one in ipairs(crop.plans[square.season]) do
                if #one.gives > 0 then
                    first = i - 1
                    break
                end
            end
            text = crop.name .. (stage > (first or 0) and ": przekwitło, przepadnie" or
                ": rośnie, zbiór " .. SEASON_WHEN[when])
        else
            text = KINDS[state] or state
        end
        if not counted[text] then
            counted[text] = 0
            seen[#seen + 1] = text
        end
        counted[text] = counted[text] + 1
    end
    table.sort(seen)
    local out = {}
    for i, text in ipairs(seen) do out[i] = { text = counted[text] .. " × " .. text } end
    return out
end

local function seedsOf(player, stacks)
    local season = seasonNow()
    local out = {}
    for _, row in ipairs(order) do
        local crop = crops[row]
        local count = have(stacks, crop.item)
        if count > 0 then
            local now = season ~= nil and crop.plans[season] ~= nil
            local when = {}
            for _, one in ipairs(SEASONS) do
                if crop.plans[one] then when[#when + 1] = SEASON_WHEN[one] end
            end
            out[#out + 1] = { id = row, name = crop.name .. " (" .. nameOfItem(crop.item) .. ": " .. count .. ")",
                note = now and "można siać teraz; zbiór " .. SEASON_WHEN[harvestSeason(crop, season)]
                    or "sieje się " .. table.concat(when, " i "),
                now = now, chosen = chosen[player] == row }
        end
    end
    return out
end

local function windowData(player, state)
    local field = state.field
    local season = seasonNow()
    local seeds = seedsOf(player, state.stacks)
    return { owner = field.owner, extent = field.across * 2 .. " × " .. field.along * 2 .. " m",   -- not "size": RmlUi's
        season = season and SEASON_NAMES[season] or "?", lines = linesOf(field), seeds = seeds,
        noSeeds = #seeds == 0 and "Nie masz nasion. Ziarno i nasiona sprzedaje kupiec; ziarno robi się też z plonów " ..
            "na klepisku (Stodoła)." or "",
        canRemove = mayRemove(player, field), confirm = state.confirm == true, message = state.message or "" }
end

local function refreshWindow(player, state)
    local key = keyOf(player)
    if not key then return end
    getContainerItems(key, function(ok, stacks)
        if windows[player] ~= state or not isElement(player) then return end
        if not ok then return print("cannot read the things for farming: " .. stacks) end
        state.stacks = stacks
        local data = windowData(player, state)
        if state.shown then
            setUIData(player, WINDOW, data)
        else
            state.shown = true
            showUI(player, WINDOW, { data = data })
        end
    end)
end

local function refreshWindows(field)
    for player, state in pairs(windows) do
        if state.field == field then refreshWindow(player, state) end
    end
end

local function closeWindow(player)
    if windows[player] then
        windows[player] = nil
        hideUI(player, WINDOW)
    end
end

local function openWindow(player, field, message)
    if windows[player] or placing[player] or not able(player) or not idOf(player) then return end
    local state = { field = field, stacks = {}, message = message }
    windows[player] = state
    refreshWindow(player, state)
end

-- ---- the work ----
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

-- what would be sown now: the seed in the hand, else the one chosen, else the only one carried. nil, and why
local function seedFor(player, stacks)
    local season = seasonNow()
    if not season then return nil, "Nie wiadomo, jaka jest pora roku." end
    local need = math.floor(number("seedsPerSquare", 1, 100, 1))
    local held = exports.rp_inventory:heldItem(player) or nil
    local carried, other = {}, nil
    for _, row in ipairs(order) do
        local crop = crops[row]
        if have(stacks, crop.item) >= need then
            if crop.plans[season] then
                if crop.item == held then return crop end
                carried[#carried + 1] = crop
            else
                if crop.item == held then
                    return nil, crop.name .. " się teraz nie sieje (" .. SEASON_NAMES[season] .. ")."
                end
                other = crop
            end
        end
    end
    for _, crop in ipairs(carried) do
        if chosen[player] == crop.row then return crop end
    end
    if #carried == 1 then return carried[1] end
    if #carried > 1 then return nil, "Wybierz, co siać.", true end
    if other then return nil, "Tego, co masz, nie sieje się teraz (" .. SEASON_NAMES[season] .. ")." end
    return nil, "Nie masz nasion (kupisz je u kupca)."
end

-- what the square asks for now: the action; or nil, why not, and whether the window should say it
local function actionFor(player, field, index, stacks)
    local state, _, crop = view(field.squares[index])
    local held = exports.rp_inventory:heldItem(player) or nil
    local action
    if state == "unploughed" then
        action = (FERTILIZER and held == FERTILIZER) and "fertilize" or "plough"
    elseif state == "fertilized" then
        action = "plough"
    elseif state == "ploughed" then
        action = "sow"
    elseif state == "ready" then
        action = "harvest"
    elseif state == "growing" and crop then
        local square = field.squares[index]
        return nil, "Rośnie: " .. crop.name .. ", zbiór " .. SEASON_WHEN[harvestSeason(crop, square.season)] .. "."
    else
        return nil, "Tu teraz nie ma nic do zrobienia."
    end
    if not toolIn(stacks, ACTIONS[action].tool, held) then
        return nil, "Potrzebujesz " .. TOOL_NAMES[ACTIONS[action].tool] .. "."
    end
    if action == "fertilize" and have(stacks, FERTILIZER) < number("fertilizerPerSquare", 1, 100, 1) then
        return nil, "Brakuje nawozu."
    end
    if action == "sow" then
        local seed, why, choose = seedFor(player, stacks)
        if not seed then return nil, why, choose end
        return action, nil, false, seed
    end
    return action
end

-- the bar at the bottom of the screen (nil: none); false when the character is busy with something else
local function say(player, job)
    if not job then return exports.rp_ui:endWork(player, "farming") end
    return exports.rp_ui:startWork(player, "farming",
        cut(ACTIONS[job.action].doing .. (job.action == "sow" and ": " .. job.crop.name or ""), 200), job.left)
end

-- going: the work goes on to another square, and the bar stays for it
local function stopJob(player, why, going)
    local job = jobs[player]
    if not job then return end
    jobs[player] = nil
    if job.field.claimed[job.square] == player then job.field.claimed[job.square] = nil end
    if not isElement(player) then return end
    if not going then say(player, nil) end
    if why then tell(player, why) end
end

local function begin(player, field, index, action, crop)
    local left = math.floor(number(ACTIONS[action].setting, 1, 600, 2))
    local x, y = getPlayerPosition(player)
    local job = { field = field, square = index, action = action, crop = crop, left = left, from = { x = x, y = y },
        started = true }
    jobs[player] = job
    field.claimed[index] = player
    if not say(player, job) then stopJob(player, "Najpierw skończ to, co robisz.", true) end
end

-- the nearest square within reach that asks for the same work (when sowing: of the same seed, so that one running out
-- never starts another) and that nobody works on; nil: none
local function nextSquare(player, field, action, sown, stacks)
    local reach = number("workReach", 150, 1000, 300)
    local best, how
    for index = 1, field.across * field.along do
        local far = away(player, field, index)
        if far <= reach and (not how or far < how) and not field.claimed[index] then
            local wanted, _, _, crop = actionFor(player, field, index, stacks)
            if wanted == action and crop == sown then best, how = index, far end
        end
    end
    return best
end

local WHY = { full = "Nie masz już miejsca na plon.", ["too-heavy"] = "Więcej nie udźwigniesz.",
    ["not-enough"] = "Brakuje tego, co miało pójść w ziemię.", ["no-item"] = "Tego już nie masz.",
    ["no-uses"] = "Tym narzędziem się nie da." }

local function listed(got)
    local parts = {}
    for item, amount in pairs(got) do parts[#parts + 1] = amount .. " × " .. nameOfItem(item) end
    table.sort(parts)
    return table.concat(parts, ", ")
end

-- the time of the work on a square is over: all of it in one transaction, or nothing
local function complete(player, job, stacks)
    local field, index = job.field, job.square
    local action, why, _, crop = actionFor(player, field, index, stacks)
    if action ~= job.action or (action == "sow" and crop ~= job.crop) then
        return stopJob(player, why or "Praca przerwana: kwadrat jest już inny.")
    end
    local character, key = idOf(player), keyOf(player)
    local tool = toolIn(stacks, ACTIONS[action].tool, exports.rp_inventory:heldItem(player) or nil)
    local known = ITEMS[tool.item]
    local wear = known.wear and math.floor(number("workWear", 0, 100000, 1)) or 0
    local before = field.squares[index]
    local after, got, operations = nil, {}, {}
    if action == "plough" then
        after = { kind = "ploughed", fertilized = before ~= nil and before.fertilized == true }
    elseif action == "fertilize" then
        after = { kind = "fertilized", fertilized = true }
        operations[#operations + 1] = { "remove", key, FERTILIZER, math.floor(number("fertilizerPerSquare", 1, 100, 1)) }
    elseif action == "sow" then
        after = { kind = "sown", crop = crop.row, season = seasonNow(), sown = clock.passed,
            fertilized = before ~= nil and before.fertilized == true }
        operations[#operations + 1] = { "remove", key, crop.item, math.floor(number("seedsPerSquare", 1, 100, 1)) }
    else
        local _, stage = view(before)
        local more = before.fertilized and number("fertilizerBonus", 0, 1000, 50) or 0
        for _, one in ipairs(stage.gives) do
            local amount = math.random(one[2], one[3])
            amount = math.floor(amount * (100 + more) / 100 + math.random())
            if amount > 0 then
                got[one[1]] = (got[one[1]] or 0) + amount
                operations[#operations + 1] = { "add", key, one[1], amount }
            end
        end
    end
    -- the tool last: what comes of the work has found its room before it wears
    operations[#operations + 1] = { "spend", key, tool.id, wear, known.broken }
    local statements
    if after then
        statements = { { "INSERT INTO rp_squares(field, square, kind, crop, season, sown, fertilized) " ..
            "VALUES(?, ?, ?, ?, ?, ?, ?) ON CONFLICT(field, square) DO UPDATE SET kind = excluded.kind, " ..
            "crop = excluded.crop, season = excluded.season, sown = excluded.sown, fertilized = excluded.fertilized",
            { field.number, index, after.kind, after.crop or "", after.season or "", after.sown or 0,
                after.fertilized and 1 or 0 } } }
    else
        statements = { { "DELETE FROM rp_squares WHERE field = ? AND square = ?", { field.number, index } } }
    end
    local taught = exports.rp_skills:reward(character, { skill = { "farming", number("skillPerWork", 0, 1000, 1) },
        technology = { { "farming", number("techPerWork", 0, 1000, 0.5) } } })
    for _, statement in ipairs(taught.statements) do statements[#statements + 1] = statement end
    job.writing = true
    inventoryTransaction(operations, statements, function(ok, problem)
        if ok then
            if fields[field.number] == field then
                field.squares[index] = after
                show(field, index)
            end
            if isElement(player) then
                exports.rp_skills:rewarded(player, character, taught.parts)
                exports.rp_inventory:changed(player)
                if next(got) then tell(player, "Zebrano: " .. listed(got) .. ".") end
            end
        elseif not WHY[problem] then
            print("cannot work on a field: " .. problem)
        end
        if jobs[player] ~= job then return refreshWindows(field) end
        local more = ok and able(player) and fields[field.number] == field
        stopJob(player, not ok and (WHY[problem] or "Nie udało się.") or nil, more)
        refreshWindows(field)
        if not more then return end
        -- on to the next square within reach, with what is carried now
        getContainerItems(key, function(read, now)
            if jobs[player] or not isElement(player) then return end
            local following = read and not windows[player] and able(player) and fields[field.number] == field and
                nextSquare(player, field, action, job.crop, now)
            if following then
                begin(player, field, following, action, job.crop)
            else
                say(player, nil)
            end
        end)
    end)
end

addEventHandler("onPlayerUseField", function(handle, index)
    local player = source
    local field = byHandle[handle]
    if not field or field.writing or not clock or jobs[player] or windows[player] or placing[player] or
        not able(player) or not idOf(player) then
        return
    end
    if not mayWork(player, field) then return tell(player, "To pole należy do: " .. field.owner .. ".") end
    if field.claimed[index] then return tell(player, "Ktoś już nad tym pracuje.") end
    if away(player, field, index) > number("workReach", 150, 1000, 300) then return tell(player, "Za daleko.") end
    local job = { field = field, square = index }   -- one thing at a time, also while the things are read
    jobs[player] = job
    getContainerItems(keyOf(player), function(ok, stacks)
        if jobs[player] ~= job or not isElement(player) then return end
        jobs[player] = nil
        if not ok then
            print("cannot read the things for farming: " .. stacks)
            return tell(player, "Nie udało się.")
        end
        if fields[field.number] ~= field or field.claimed[index] or not able(player) then return end
        local action, why, choose, crop = actionFor(player, field, index, stacks)
        if not action then
            if choose then return openWindow(player, field, why) end
            return tell(player, why)
        end
        begin(player, field, index, action, crop)
    end)
end)

-- ---- removing ----
local function remove(field, why)
    if fields[field.number] ~= field or field.writing then return false end
    field.writing = true
    local working = {}
    for player, job in pairs(jobs) do
        if job.field == field then working[#working + 1] = player end
    end
    for _, player in ipairs(working) do stopJob(player, "Pole zostało usunięte.") end
    dbBatch({ { "DELETE FROM rp_squares WHERE field = ?", { field.number } },
        { "DELETE FROM rp_fields WHERE id = ?", { field.number } } }, function(ok, problem)
        field.writing = false
        if fields[field.number] ~= field then return end
        if not ok then return print("cannot remove a field: " .. problem) end
        fields[field.number] = nil
        if field.handle then
            byHandle[field.handle] = nil
            destroyField(field.handle)
        end
        if field.object then
            byObject[field.object] = nil
            destroyWorldObject(field.object)
        end
        exports.rp_gathering:uncover("field " .. field.number)
        local looking = {}
        for player, state in pairs(windows) do
            if state.field == field then looking[#looking + 1] = player end
        end
        for _, player in ipairs(looking) do closeWindow(player) end
        print("[farming] field " .. field.number .. " is gone: " .. why)
    end)
    return true
end

-- for the rest of the gamemode: the field of that number goes
function removeField(number)
    local field = fields[number]
    return field ~= nil and remove(field, "asked for")
end

-- ---- the windows' asking ----
addEventHandler("onPlayerInteract", function(object)
    local field = byObject[object]
    if field then openWindow(source, field) end
end)

addEventHandler("onPlayerUIEvent", function(file, action)
    local player = source
    local state = file == WINDOW and windows[player]
    if not state then return end
    if action == "close" then return closeWindow(player) end
    local row = action:match("^seed_([%w_]+)$")
    if row and crops[row] then
        chosen[player] = row
        state.message = "Siejesz: " .. crops[row].name .. "."
        return refreshWindow(player, state)
    end
    if action == "remove" and mayRemove(player, state.field) then
        state.confirm = true
        return refreshWindow(player, state)
    end
    if action == "remove_confirm" and state.confirm and mayRemove(player, state.field) then
        local field = state.field
        if remove(field, "its owner or the staff (" .. getPlayerName(player) .. ")") then
            closeWindow(player)
            tell(player, "Pole usunięte.")
        end
    end
end)

addEventHandler("rp:workCancelled", function(kind)
    local job = jobs[source]
    if kind ~= "farming" then return end
    if not job then return say(source, nil) end
    if not job.writing then stopJob(source, "Przerywasz pracę.") end
end)

-- once a second: the work goes on; who steps away gives it up
setTimer(function()
    local going = {}
    for player, job in pairs(jobs) do going[#going + 1] = { player, job } end
    for _, one in ipairs(going) do
        local player, job = one[1], one[2]
        if jobs[player] == job and job.started and not job.writing then
            local x, y = getPlayerPosition(player)
            if not able(player) then
                stopJob(player, "Praca przerwana.")
            elseif away(player, job.field, job.square) > number("workReach", 150, 1000, 300) or
                (x - job.from.x) ^ 2 + (y - job.from.y) ^ 2 > 150 ^ 2 then
                stopJob(player, "Odchodzisz: praca przerwana.")
            else
                job.left = job.left - 1
                if job.left <= 0 then
                    job.writing = true
                    getContainerItems(keyOf(player), function(ok, stacks)
                        if jobs[player] ~= job or not isElement(player) then return end
                        job.writing = false
                        if not ok then return stopJob(player, "Nie udało się.") end
                        if not able(player) or fields[job.field.number] ~= job.field then
                            return stopJob(player, "Praca przerwana.")
                        end
                        complete(player, job, stacks)
                    end)
                end
            end
        end
    end
end, 1000, 0)

-- ---- the way in and out ----
addEventHandler("rp:characterEntered", function()
    closeWindow(source)
    stopJob(source)
    endPlacing(source)
    chosen[source] = nil
end)

addEventHandler("onPlayerWasted", function()
    closeWindow(source)
    stopJob(source, "Praca przerwana.")
    endPlacing(source)
end)

addEventHandler("onPlayerQuit", function()
    local job = jobs[source]
    if job and job.field.claimed[job.square] == source then job.field.claimed[job.square] = nil end
    jobs[source], windows[source], placing[source], chosen[source] = nil, nil, nil, nil
end)

addEventHandler("onResourceStop", function()
    for player in pairs(jobs) do
        if isElement(player) then say(player, nil) end
    end
    for _, field in pairs(fields) do exports.rp_gathering:uncover("field " .. field.number) end
    exports.rp_building:setFieldMenu(false)
end)

addEventHandler("rp:help", function()
    if open() then
        exports.rp_chat:notice(source, "B, potem Pole — wytyczanie pola; E na kwadracie: orka, siew, zbiór.")
    end
end)

load()
if open() then
    setFieldPrompts({ unploughed = "Zaorz (z nawozem w ręce: nawieź)", fertilized = "Zaorz",
        ploughed = "Zasiej", growing = "Sprawdź, co rośnie", ready = "Zbierz plon" })
    exports.rp_building:setFieldMenu(true)
    startClock()
    setTimer(function()
        if not clock then return startClock() end
        pass()
    end, 2000, 0)
end
