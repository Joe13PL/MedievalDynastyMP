-- What characters carry, and what lies on the ground. Each character and each pile is a container of the platform's
-- items, and every change is a transaction: it happens whole or not at all, also when the same stack is asked for twice
-- at once or the server is killed. The window only asks; who may do what is decided here, and whether the things are
-- there, inside the transaction.
local WINDOW = "ui/inventory.rml"

-- player -> { id, key, open, selected, items = id -> stack, offered = id -> player, busy, message, holding, shownInHand }
-- holding: the kind of item the player took into the hand; shownInHand: a model another part of the gamemode puts there
-- for a while (a job's tool), over it
local playing = {}
local piles = {}     -- the world's object -> { number, item, amount }: things lying on the ground
local lying = 0      -- how many
local nextPile       -- the number of the next one; nil until the database has said which are taken

dbMigrate({
    "CREATE TABLE rp_inventory_kits(`character` INTEGER PRIMARY KEY, given INTEGER NOT NULL)",
    [[CREATE TABLE rp_ground(
        id INTEGER PRIMARY KEY,
        map TEXT NOT NULL, x REAL NOT NULL, y REAL NOT NULL, z REAL NOT NULL, dimension INTEGER NOT NULL,
        item TEXT NOT NULL, amount INTEGER NOT NULL)]],
    -- the books: every coin made or destroyed, written in the same transaction that makes or destroys it. All coins in
    -- all containers and in the bank (rp_economy) add up to this.
    [[CREATE TABLE rp_ledger(
        id INTEGER PRIMARY KEY, at INTEGER NOT NULL, kind TEXT NOT NULL, amount INTEGER NOT NULL,
        `character` INTEGER NOT NULL, note TEXT NOT NULL)]],
})

-- ---- for the rest of the gamemode ----
-- The statement for the books, for the transaction that makes (amount > 0) or destroys (amount < 0) coins.
-- character: whose, or 0.
function ledgerStatement(kind, amount, character, note)
    return { "INSERT INTO rp_ledger(at, kind, amount, `character`, note) VALUES(?, ?, ?, ?, ?)",
        { os.time(), kind, amount, character or 0, note or "" } }
end

-- name -> { name = as shown, weight = grams, stack = the most in one }
function describeItems()
    local out = {}
    for name, item in pairs(ITEMS) do out[name] = { name = item.name, weight = item.weight, stack = item.stack } end
    return out
end

local function limits()
    local slots = math.max(1, math.min(1000, math.tointeger(tonumber(get("slots"))) or 20))
    local kilograms = math.max(0, math.min(100000, tonumber(get("capacity")) or 30))
    return { slots = slots, capacity = math.floor(kilograms * 1000) }
end

local function kilograms(grams)
    return (string.format("%.1f", grams / 1000):gsub("%.", ","))
end

local function nameOf(item)
    return ITEMS[item] and ITEMS[item].name or item
end

local function usable(item)
    local known = ITEMS[item]
    return known ~= nil and (known.hunger ~= nil or known.thirst ~= nil)
end

-- in the world and alive: only then does a character do anything with its things, or take any
local function able(player)
    return isElement(player) and isPlayerSpawned(player) and not isPlayerDead(player)
end

local function near(a, b)
    local x, y, z = getPlayerPosition(a)
    local bx, by, bz = getPlayerPosition(b)
    local range = tonumber(get("giveRange")) or 0
    return x and bx and getPlayerDimension(a) == getPlayerDimension(b) and
        (x - bx) ^ 2 + (y - by) ^ 2 + (z - bz) ^ 2 <= range * range or false
end

-- ---- in the hand ----
-- what others see there now
local function showHand(player, bag)
    if not isElement(player) then return end
    local held = bag.holding and ITEMS[bag.holding]
    setPlayerHeldItem(player, bag.shownInHand or (held and held.model) or false)
end

-- what is held goes back when the character no longer has one: given, eaten, sold, traded or thrown away
local function checkHand(player, bag)
    local item = bag.holding
    if not item then return end
    getContainerItems(bag.key, function(ok, stacks)
        if not ok or playing[player] ~= bag or bag.holding ~= item then return end
        for _, stack in ipairs(stacks) do
            if stack.item == item then return end
        end
        bag.holding = nil
        showHand(player, bag)
        if bag.shown then setUIData(player, WINDOW, { inHand = "" }) end
    end)
end

-- for the rest of the gamemode: this model of the game's in the hand for now (false: back to the player's own choice)
function showInHand(player, model)
    local bag = playing[player]
    if not bag then return false end
    model = type(model) == "string" and model or nil
    if bag.shownInHand ~= model then
        bag.shownInHand = model
        showHand(player, bag)
    end
    return true
end

-- ---- the window ----
-- who is close enough to be given something
local function people(player, bag)
    local list = {}
    bag.offered = {}
    for other, theirs in pairs(playing) do
        if other ~= player and theirs.ready and able(other) and near(player, other) then
            local id = tostring(getPlayerID(other))
            local name = exports.rp_characters:getCharacterName(other)
            if name then
                list[#list + 1] = { id = id, name = name }
                bag.offered[id] = other
            end
        end
    end
    table.sort(list, function(a, b) return a.name < b.name end)
    return list
end

local function described(list)
    local parts = {}
    for i, person in ipairs(list) do parts[i] = person.id .. " " .. person.name end
    return table.concat(parts, "|")
end

local function selection(bag)
    local stack = bag.selected and bag.items[bag.selected]
    if not stack then bag.selected = nil end
    local known = stack and ITEMS[stack.item]
    return {
        selected = bag.selected or "",
        selectedName = stack and nameOf(stack.item) or "",
        selectedAmount = stack and stack.amount or 0,
        usable = stack ~= nil and usable(stack.item),
        holdable = known ~= nil and known.model ~= nil and bag.holding ~= stack.item,
        held = stack ~= nil and bag.holding == stack.item,
        inHand = bag.holding and nameOf(bag.holding) or "",
    }
end

-- what is in the container now, into the window (which is shown with it the first time)
local function refresh(player, bag)
    checkHand(player, bag)
    if not bag.open then return end
    getContainerItems(bag.key, function(ok, stacks, info)
        if playing[player] ~= bag or not bag.open or not isElement(player) then return end
        if not ok then return print("cannot read an inventory: " .. stacks) end
        bag.items = {}
        local rows = {}
        for _, stack in ipairs(stacks) do
            local id = tostring(stack.id)
            local known = ITEMS[stack.item]
            bag.items[id] = stack
            rows[#rows + 1] = { id = id, name = nameOf(stack.item), amount = stack.amount,
                weight = kilograms(known and known.weight * stack.amount or 0) }
        end
        local data = selection(bag)
        data.items, data.used, data.slots = rows, #rows, info.slots
        data.weight, data.capacity = kilograms(info.weight), info.capacity > 0 and kilograms(info.capacity) or "∞"
        data.message = bag.message or ""
        local list = people(player, bag)
        data.people, bag.shownPeople = list, described(list)
        if bag.shown then
            setUIData(player, WINDOW, data)
        else
            bag.shown = true
            showUI(player, WINDOW, { data = data })
        end
    end)
end

local function close(player, bag)
    if bag.shown then hideUI(player, WINDOW) end
    bag.open, bag.shown, bag.selected, bag.message = false, false, nil, nil
end

local function toggle(player)
    local bag = playing[player]
    if not bag or not bag.ready then return end
    if bag.open then return close(player, bag) end
    if not able(player) then return end
    bag.open = true
    refresh(player, bag)
end

local function say(player, bag, message)
    bag.message = message
    if bag.shown then setUIData(player, WINDOW, { message = message }) end
end

-- ---- using ----
local function use(player, bag, id)
    local stack = bag.items[id]
    if bag.busy or not stack or not usable(stack.item) or not able(player) then return end
    local known = ITEMS[stack.item]
    local meal = { hunger = known.hunger or 0, thirst = known.thirst or 0 }
    local statement = exports.rp_needs:mealStatement(player, meal)
    if not statement then return end
    bag.busy = true
    -- the food goes and what it gives is written down in one transaction
    inventoryTransaction({ { "take", bag.key, stack.id, 1 } }, { statement }, function(ok, why)
        bag.busy = false
        if ok then
            exports.rp_needs:ate(player, bag.id, meal)
        elseif why ~= "no-item" and why ~= "not-enough" then
            print("cannot use an item: " .. why)
        end
        if playing[player] ~= bag or not isElement(player) then return end
        say(player, bag, ok and ("Użyto: " .. known.name .. ".") or "Tego już nie masz.")
        refresh(player, bag)
    end)
end

-- ---- giving ----
local WHY = {
    ["no-item"] = "Tego już nie masz.",
    ["not-enough"] = "Tyle nie masz.",
    ["full"] = "Ta osoba nie ma już wolnego miejsca.",
    ["too-heavy"] = "Ta osoba więcej nie udźwignie.",
}

local function give(player, bag, id, whom, typed)
    local stack = bag.items[id]
    if bag.busy or not stack or not able(player) then return end
    local amount = math.tointeger(tonumber(typed))
    if not amount or amount < 1 or amount > stack.amount then
        return say(player, bag, "Podaj liczbę od 1 do " .. stack.amount .. ".")
    end
    -- the button says who was near when the list was made: it is asked again now
    local other = bag.offered[whom]
    local theirs = other and playing[other]
    if not theirs or not theirs.ready or not able(other) or not near(player, other) then
        say(player, bag, "Tej osoby nie ma już w pobliżu.")
        return refresh(player, bag)
    end
    local from = exports.rp_characters:getCharacterName(player)
    local to = exports.rp_characters:getCharacterName(other)
    bag.busy = true
    inventoryTransaction({ { "move", bag.key, stack.id, theirs.key, amount } }, function(ok, result)
        bag.busy = false
        if not ok and not WHY[result] then print("cannot give an item: " .. result) end
        local what = ok and (result[1].amount .. " × " .. nameOf(result[1].item))
        -- either of them may have left while the transaction was on its way: what it did stays done
        if ok and playing[other] == theirs and isElement(other) then
            exports.rp_chat:notice(other, "Dostajesz: " .. what .. " (" .. from .. ").")
            refresh(other, theirs)
        end
        if playing[player] ~= bag or not isElement(player) then return end
        if ok then exports.rp_chat:notice(player, "Przekazano: " .. what .. " (" .. to .. ").") end
        say(player, bag, ok and ("Przekazano: " .. what .. ".") or WHY[result] or "Nie udało się.")
        refresh(player, bag)
    end)
end

-- ---- on the ground ----
local function pileKey(number)
    return "rp:ground:" .. number
end

local function putDown(number, x, y, z, dimension, item, amount)
    local what = nameOf(item) .. " × " .. amount
    -- the prompt says what it takes: a pile at the character's feet is often out of sight
    local object = createWorldObject(x, y, z, { label = what, prompt = "Podnieś: " .. amount .. " × " .. nameOf(item),
        dimension = dimension, showRange = 2000 })
    if not object then return print("too many things lie in the world: pile " .. number .. " is not shown") end
    piles[object] = { number = number, item = item, amount = amount }
    lying = lying + 1
end

-- what lay there when the server stopped
dbQuery("SELECT COALESCE(MAX(id), 0) AS last FROM rp_ground", function(ok, rows)
    if not ok then return print("cannot read what lies on the ground: " .. rows) end
    nextPile = rows[1].last + 1
end)
dbQuery("SELECT id, x, y, z, dimension, item, amount FROM rp_ground WHERE map = ? ORDER BY id", { getServerMap() },
    function(ok, rows)
        if not ok then return print("cannot read what lies on the ground: " .. rows) end
        for _, row in ipairs(rows) do
            putDown(row.id, row.x, row.y, row.z, row.dimension, row.item, row.amount)
        end
    end)

-- Out of the character's things, onto the ground where it stands: a container of its own, written down in the same
-- transaction, so a thing is never in both places or in neither.
local function drop(player, bag, id, typed)
    local stack = bag.items[id]
    if bag.busy or not stack or not nextPile or not able(player) then return end
    local amount = math.tointeger(tonumber(typed))
    if not amount or amount < 1 or amount > stack.amount then
        return say(player, bag, "Podaj liczbę od 1 do " .. stack.amount .. ".")
    end
    if lying >= (math.tointeger(tonumber(get("maxPiles"))) or 500) then
        return say(player, bag, "Na świecie leży już za dużo rzeczy.")
    end
    local x, y, z = getPlayerPosition(player)
    if not x then return end
    z = z - 60   -- the position is the middle of the character
    local dimension, map, number = getPlayerDimension(player), getServerMap(), nextPile
    nextPile = number + 1
    bag.busy = true
    createContainer(pileKey(number), { slots = 4 })
    inventoryTransaction({ { "move", bag.key, stack.id, pileKey(number), amount } },
        { { "INSERT INTO rp_ground(id, map, x, y, z, dimension, item, amount) VALUES(?, ?, ?, ?, ?, ?, ?, ?)",
            { number, map, x, y, z, dimension, stack.item, amount } } },
        function(ok, result)
            bag.busy = false
            if ok then
                putDown(number, x, y, z, dimension, result[1].item, result[1].amount)
            else
                inventoryTransaction({ { "destroy", pileKey(number) } })   -- the container made for it stays empty
                if result ~= "no-item" and result ~= "not-enough" then print("cannot drop an item: " .. result) end
            end
            if playing[player] ~= bag or not isElement(player) then return end
            say(player, bag, ok and ("Wyrzucono: " .. result[1].amount .. " × " .. nameOf(result[1].item) .. ".")
                or WHY[result] or "Nie udało się.")
            refresh(player, bag)
        end)
end

local TAKEN = "Ktoś był szybszy."
local FULL = { full = "Nie masz już wolnego miejsca.", ["too-heavy"] = "Więcej nie udźwigniesz." }

-- Two may reach for the same pile at once: the transaction lets one of them have it.
local function pickUp(player, bag, object)
    local pile = piles[object]
    if not pile or bag.busy or not able(player) then return end
    bag.busy = true
    local key = pileKey(pile.number)
    getContainerItems(key, function(ok, stacks)
        if not ok or #stacks == 0 then
            bag.busy = false
            if isElement(player) then exports.rp_chat:notice(player, TAKEN) end
            return
        end
        local operations = {}
        for _, stack in ipairs(stacks) do operations[#operations + 1] = { "move", key, stack.id, bag.key } end
        operations[#operations + 1] = { "destroy", key }
        inventoryTransaction(operations, { { "DELETE FROM rp_ground WHERE id = ?", { pile.number } } },
            function(ok, why)
                bag.busy = false
                if ok then
                    destroyWorldObject(object)
                    piles[object] = nil
                    lying = lying - 1
                elseif not FULL[why] and why ~= "no-container" and why ~= "no-item" then
                    print("cannot pick up: " .. why)
                end
                if playing[player] ~= bag or not isElement(player) then return end
                exports.rp_chat:notice(player, ok and ("Podnosisz: " .. pile.amount .. " × " .. nameOf(pile.item) .. ".")
                    or FULL[why] or TAKEN)
                refresh(player, bag)
            end)
    end)
end

-- another part of the gamemode changed what the character carries: an open window shows it
function changed(player)
    local bag = playing[player]
    if bag then refresh(player, bag) end
end

addEventHandler("onPlayerInteract", function(object)
    local bag = playing[source]
    if bag and bag.ready then pickUp(source, bag, object) end
end)

addEventHandler("onPlayerUIEvent", function(file, action, values)
    local bag = playing[source]
    if file ~= WINDOW or not bag or not bag.open then return end
    if action == "close" then return close(source, bag) end
    local id = action:match("^select_(%d+)$")
    if id then
        if bag.items[id] then
            bag.selected, bag.message = id, nil
            local data = selection(bag)
            data.message = ""
            setUIData(source, WINDOW, data)
        end
        return
    end
    id = action:match("^use_(%d+)$")
    if id then return use(source, bag, id) end
    id = action:match("^hold_(%d+)$")
    if id then
        local stack = bag.items[id]
        local known = stack and ITEMS[stack.item]
        if not known or not known.model or not able(source) then return end
        bag.holding, bag.message = stack.item, ""
        showHand(source, bag)
        return refresh(source, bag)
    end
    if action == "unhold" then
        bag.holding, bag.message = nil, ""
        showHand(source, bag)
        return refresh(source, bag)
    end
    id = action:match("^drop_(%d+)$")
    if id then return drop(source, bag, id, values.amount) end
    local what, whom = action:match("^give_(%d+)_(%d+)$")
    if what then give(source, bag, what, whom, values.amount) end
end)

-- who is near changes while the window is open
setTimer(function()
    for player, bag in pairs(playing) do
        if bag.shown then
            local list = people(player, bag)
            local now = described(list)
            if now ~= bag.shownPeople then
                bag.shownPeople = now
                setUIData(player, WINDOW, { people = list })
            end
        end
    end
end, 1000, 0)

-- ---- the way in and out ----
-- once in the character's life; the row written in the same transaction keeps it that way
local function starterKit(player, bag)
    local operations = {}
    for name, amount in tostring(get("starterKit")):gmatch("([%w_.-]+):(%d+)") do
        if ITEMS[name] and tonumber(amount) >= 1 then
            operations[#operations + 1] = { "add", bag.key, name, math.tointeger(tonumber(amount)) }
        else
            print("starterKit: there is no item '" .. name .. "'")
        end
    end
    if #operations == 0 then return end
    local statements = { { "INSERT INTO rp_inventory_kits(`character`, given) VALUES(?, ?)", { bag.id, os.time() } } }
    local coins = 0
    for _, operation in ipairs(operations) do
        if operation[3] == "coin" then coins = coins + operation[4] end
    end
    if coins > 0 then statements[2] = ledgerStatement("kit", coins, bag.id) end
    inventoryTransaction(operations, statements, function(ok, why)
        if ok then
            if playing[player] == bag then refresh(player, bag) end
        elseif not why:find("UNIQUE constraint failed: rp_inventory_kits", 1, true) then
            print("cannot give the starter kit: " .. why)
        end
    end)
end

local function start(player, id)
    if not id or (playing[player] and playing[player].id == id) then return end
    local bag = { id = id, key = "rp:character:" .. id, items = {}, offered = {} }
    playing[player] = bag
    createContainer(bag.key, limits(), function(ok, why)
        if not ok then return print("cannot make an inventory: " .. why) end
        if playing[player] ~= bag or not isElement(player) then return end
        bag.ready = true
        bindKey(player, "i", "down", toggle)
        starterKit(player, bag)
    end)
end

addEventHandler("rp:characterEntered", function()
    start(source, exports.rp_characters:getCharacterId(source))
    exports.rp_chat:notice(source, "I otwiera ekwipunek.")
end)

-- after a restart of this resource: those already in the world
addEventHandler("onPlayerReady", function() start(source, exports.rp_characters:getCharacterId(source)) end)

-- the dead have their things, but do nothing with them, and hold nothing
addEventHandler("onPlayerWasted", function()
    local bag = playing[source]
    if not bag then return end
    bag.holding = nil
    showHand(source, bag)
    if bag.open then close(source, bag) end
end)

-- what this resource put into hands goes with it
addEventHandler("onResourceStop", function()
    for player in pairs(playing) do
        if isElement(player) then setPlayerHeldItem(player, false) end
    end
end)

addEventHandler("onSettingChange", function()
    for _, bag in pairs(playing) do createContainer(bag.key, limits()) end
end)

addEventHandler("onPlayerQuit", function() playing[source] = nil end)
