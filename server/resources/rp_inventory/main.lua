-- What characters carry, and what lies on the ground. Each character and each pile is a container of the platform's
-- items, and every change is a transaction: it happens whole or not at all, also when the same stack is asked for twice
-- at once or the server is killed. The window only asks; who may do what is decided here, and whether the things are
-- there, inside the transaction. Clothes are worn where they are, one at each place on the body: what is worn keeps
-- from cold and heat (rp_needs), and is worn no more once it is not among the character's things.
-- As in the game, eight quick slots lie at the bottom of the screen: a slot keeps a kind of thing, and its number key
-- eats it, puts it on or takes it into the hand (and back).
local WINDOW = "ui/inventory.rml"
local QUICKBAR = "ui/quick.rml"
local QUICK = 8
-- the places on the body, in the order the window shows them
local PLACES = { { slot = "head", label = "Głowa", icon = "helmet" }, { slot = "hood", label = "Kaptur", icon = "helmet" },
    { slot = "chest", label = "Tułów", icon = "shirt" }, { slot = "gloves", label = "Dłonie", icon = "shield" },
    { slot = "legs", label = "Nogi", icon = "shirt" }, { slot = "feet", label = "Stopy", icon = "boot" },
    { slot = "backpack", label = "Plecy", icon = "backpack" } }
local WORN = {}
for _, place in ipairs(PLACES) do WORN[place.slot] = true end
-- the picture of a tool, by what it works as
local TOOL_ICONS = { axe = "axe", pickaxe = "pickaxe", hammer = "hammer", torch = "fire", knife = "sword", spear = "sword",
    blunt = "sword", fishingspear = "sword", bow = "combat", crossbow = "combat", hoe = "gather", shovel = "gather",
    scythe = "gather", scissors = "gather", bag = "backpack", waterskin = "water", bucket = "water", rock = "weight" }

-- player -> { id, key, open, selected, items = id -> stack, offered = id -> player, busy, message, holding, shownInHand,
--             worn = place on the body -> the stack's number, quick = slot 1..8 -> kind of item, barShown }
-- holding: the kind of item the player took into the hand; shownInHand: a model another part of the gamemode puts there
-- for a while (a job's tool), over it
local playing = {}
local piles = {}     -- the world's object -> { number, item, amount }: things lying on the ground
local lying = 0      -- how many
local nextPile       -- the number of the next one; nil until the database has said which are taken
local coming = {}    -- number -> a pile another part of the gamemode is making in a transaction of its own

-- source: the player; the item it holds now in its own hand (not what work shows there for a while), or false
addEvent("rp:hand")
addEvent("rp:arrows")
local expected = 0   -- how many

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
    "CREATE TABLE rp_worn(`character` INTEGER NOT NULL, slot VARCHAR(16) NOT NULL, stack BIGINT NOT NULL, " ..
        "PRIMARY KEY(`character`, slot))",
    "CREATE TABLE rp_quick(`character` INTEGER NOT NULL, slot INTEGER NOT NULL, item VARCHAR(64) NOT NULL, " ..
        "PRIMARY KEY(`character`, slot))",
    "CREATE TABLE rp_inventory_clothes(`character` INTEGER PRIMARY KEY, given INTEGER NOT NULL)",
})

-- ---- for the rest of the gamemode ----
-- The statement for the books, for the transaction that makes (amount > 0) or destroys (amount < 0) coins.
-- character: whose, or 0.
function ledgerStatement(kind, amount, character, note)
    return { "INSERT INTO rp_ledger(at, kind, amount, `character`, note) VALUES(?, ?, ?, ?, ?)",
        { os.time(), kind, amount, character or 0, note or "" } }
end

-- name -> { name = as shown, weight = grams, stack = the most in one, category, price = the game's, if it says,
--           game = the game's item it stands for (the gamemode's own ones), tool = what it works as, wear = a new one's
--           strength, broken = what it leaves behind, portions, exhausted = what is left when they are gone,
--           slot = where it is worn, weapon = what it does in a fight, armour = how it keeps off blows (items.lua) }
function describeItems()
    local out = {}
    for name, item in pairs(ITEMS) do
        out[name] = { name = item.name, weight = item.weight, stack = item.stack, category = item.category,
            price = item.price, game = item.game, tool = item.tool, wear = item.wear, broken = item.broken,
            portions = item.portions, exhausted = item.exhausted, model = item.model, slot = item.slot,
            weapon = item.weapon, armour = item.armour }
    end
    return out
end

-- the item the player took into the hand, or false
function heldItem(player)
    local bag = playing[player]
    return bag and bag.holding or false
end

-- the items the character wears now: place -> item (a table, maybe empty), or false when it is not there
function wornItems(player)
    local bag = playing[player]
    if not bag or not bag.ready then return false end
    local out = {}
    for slot, item in pairs(bag.wornItems or {}) do out[slot] = item end
    return out
end

-- ---- going off ----
local function seasonDays()
    return math.max(1, math.min(1000, math.tointeger(tonumber(get("daysPerSeason"))) or 3))
end

-- how fresh a stack is, 1 to 0; nil for what does not go off (or was made before the days were counted)
local function freshness(stack)
    local known, today = ITEMS[stack.item], getItemStamp()
    if not known or not known.fresh or not stack.stamp or today <= 0 then return nil end
    return math.max(0, 1 - known.fresh * math.max(0, today - stack.stamp) / seasonDays())
end

local function spoiled(stack)
    return freshness(stack) == 0
end

-- how much of a stack's worth is left, 1 to 0: its strength or portions, and its freshness
function stackWorth(stack)
    local known = type(stack) == "table" and ITEMS[stack.item]
    if not known then return 1 end
    local full = known.portions or known.wear
    local part = full and stack.uses and math.min(1, stack.uses / full) or 1
    return part * (freshness(stack) or 1)
end

-- what is said about a stack beside its name: "stan 40%", "porcje 2/4", "świeżość 66%"; "" for nothing
function stackState(stack)
    local known = type(stack) == "table" and ITEMS[stack.item]
    if not known then return "" end
    local parts = {}
    if known.portions and stack.uses then
        parts[#parts + 1] = "porcje " .. stack.uses .. "/" .. known.portions
    elseif known.wear and stack.uses then
        parts[#parts + 1] = "stan " .. math.ceil(math.min(1, stack.uses / known.wear) * 100) .. "%"
    end
    local fresh = freshness(stack)
    if fresh then parts[#parts + 1] = "świeżość " .. math.ceil(fresh * 100) .. "%" end
    return table.concat(parts, ", ")
end

local expiring = {}   -- container -> true while what went off in it is being replaced

-- What went off in a container turns into what it leaves (nothing, rot ...), in one transaction. Calls done(changed)
-- when that is through; false: there is nothing to do now.
local function expire(key, stacks, done)
    if expiring[key] then return false end
    local operations, count = {}, 0
    for _, stack in ipairs(stacks) do
        if count < 12 and spoiled(stack) then   -- the rest the next time: a transaction takes 64 operations
            count = count + 1
            operations[#operations + 1] = { "take", key, stack.id, stack.amount }
            for _, into in ipairs(ITEMS[stack.item].expired or {}) do
                operations[#operations + 1] = { "add", key, into[1], into[2] * stack.amount }
            end
        end
    end
    if count == 0 then return false end
    expiring[key] = true
    inventoryTransaction(operations, function(ok, why)
        expiring[key] = nil
        -- "too-heavy" and "full": what is left of it does not fit; it goes off all the same later
        if not ok and why ~= "no-item" and why ~= "not-enough" and why ~= "too-heavy" and why ~= "full" then
            print("cannot let things go off: " .. why)
        end
        if done then done(ok) end
    end)
    return true
end

-- what a character may carry: the settings, and more by what it wears (a backpack's `holds`, bag.holds)
local function limits(bag)
    local slots = math.max(1, math.min(1000, math.tointeger(tonumber(get("slots"))) or 20))
    local kilograms = math.max(0, math.min(100000, tonumber(get("capacity")) or 30))
    if kilograms > 0 then kilograms = kilograms + (bag and bag.holds or 0) end   -- 0: no limit, and so it stays
    return { slots = slots, capacity = math.floor(kilograms * 1000) }
end

local function kilograms(grams)
    return (string.format("%.1f", grams / 1000):gsub("%.", ","))
end

local function nameOf(item)
    return ITEMS[item] and ITEMS[item].name or item
end

-- eaten or drunk
local function usable(item)
    local known = ITEMS[item]
    return known ~= nil and (known.hunger ~= nil or known.thirst ~= nil or known.health ~= nil)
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
    -- what the character fights with (rp_combat): only what it really holds, not what work shows in the hand
    local weapon = not bag.shownInHand and bag.holding or false
    if bag.weaponSaid ~= weapon then
        bag.weaponSaid = weapon
        triggerEvent("rp:hand", player, weapon)
    end
end

-- ---- on the shoulder ----
-- Thick things (the items with carry = true: logs) can be carried on the shoulder, one (the most the protocol
-- shows). It is a picture and a burden, not a move: the things stay among the character's. The hands are taken by it, so
-- nothing is held, no work is done (rp_ui) and the character does not sprint (rp_policy) while there is anything there.
local MAX_CARRY = 1

local function carriedCount(bag)
    return bag.carried and bag.carriedCount or 0
end

-- what is carried now (item nil: nothing), to the others' eyes and the burden to the rules
local function setCarry(player, bag, item, count)
    count = item and count or 0
    if count <= 0 then item, count = nil, 0 end
    bag.carried, bag.carriedCount = item, count
    if not isElement(player) then return end
    local known = item and ITEMS[item]
    if known and known.game then
        setPlayerCarry(player, known.game, count)
    else
        setPlayerCarry(player, false)
    end
    exports.rp_ui:setBurden(player, count > 0)
    exports.rp_policy:setBurden(player, count > 0)
end

-- ---- what is worn ----
-- the place on the body a stack is worn at, or nil
local function placeOf(stack)
    local known = stack and ITEMS[stack.item]
    return known and WORN[known.slot] and known.slot or nil
end

local function isWorn(bag, stack)
    local slot = placeOf(stack)
    return slot ~= nil and bag.worn[slot] == stack.id
end

-- how what is worn keeps from cold and heat, told to rp_needs, and how it looks: the body dressed as the game dresses
-- its own character, in the game's clothes of what is worn (items with `outfit`) and bare where nothing of them is, and
-- the models of the gamemode's own clothes (items with `look`, a .glb file of this resource) over it, in the order of
-- the places; stacks: what the character carries now
local function protect(player, bag, stacks)
    local cold, heat, holds = 0, 0, 0
    local looks, outfit = {}, {}
    bag.wornItems = {}
    for _, stack in ipairs(stacks) do
        if isWorn(bag, stack) then
            local known = ITEMS[stack.item]
            bag.wornItems[known.slot] = stack.item
            cold, heat = cold + (known.cold or 0), heat + (known.heat or 0)
            holds = holds + (known.holds or 0)
            if known.look then looks[known.slot] = known.look end
            if known.outfit then outfit[known.slot] = known.outfit end
        end
    end
    exports.rp_needs:setProtection(player, cold, heat)
    if holds ~= (bag.holds or 0) then   -- a backpack put on or taken off: what was carried stays, over or not
        bag.holds = holds
        createContainer(bag.key, limits(bag))
    end
    local models, pieces = {}, {}
    for _, place in ipairs(PLACES) do
        models[#models + 1] = looks[place.slot]
        pieces[#pieces + 1] = outfit[place.slot]
    end
    setPlayerClothing(player, models)
    setPlayerOutfit(player, pieces)
end

local function forget(bag, slot)
    bag.worn[slot] = nil
    dbQuery("DELETE FROM rp_worn WHERE `character` = ? AND slot = ?", { bag.id, slot })
end

-- ---- quick slots ----
-- the picture of a thing in a slot (the kit's icons)
local function iconOf(item)
    local known = ITEMS[item]
    if item == "coin" then return "coin" end
    if not known then return "backpack" end
    if known.tool then return TOOL_ICONS[known.tool] or "hammer" end
    if known.hunger or known.thirst then
        return (known.thirst or 0) > (known.hunger or 0) and "water" or "food"
    end
    if known.health then return "potion" end
    if WORN[known.slot] then
        return known.slot == "feet" and "boot" or (known.slot == "head" or known.slot == "hood") and "helmet" or
            known.slot == "backpack" and "backpack" or "shirt"
    end
    return known.category == "crafting" and "anvil" or "backpack"
end

-- the eight quick slots as they are shown, from what the character carries now
local function quickRows(bag, stacks)
    local rows = {}
    for n = 1, QUICK do
        local item = bag.quick[n]
        local amount, worn = 0, false
        for _, stack in ipairs(item and stacks or {}) do
            if stack.item == item then
                amount = amount + stack.amount
                worn = worn or isWorn(bag, stack)
            end
        end
        rows[n] = { n = n, filled = item ~= nil, icon = item and iconOf(item) or "", name = item and nameOf(item) or "",
            amount = amount > 1 and tostring(amount) or "", missing = item ~= nil and amount == 0,
            used = item ~= nil and (bag.holding == item or worn) }
    end
    return rows
end

local function described(list)
    local parts = {}
    for i, one in ipairs(list) do
        parts[i] = table.concat({ tostring(one.filled), one.icon, one.name, one.amount, tostring(one.missing),
            tostring(one.used) }, "/")
    end
    return table.concat(parts, "|")
end

-- the bar at the bottom of the screen
local function showBar(player, bag, stacks)
    if not isElement(player) then return end
    local rows = quickRows(bag, stacks)
    local now = described(rows)
    if now == bag.barShown then return end
    if bag.barShown then
        setUIData(player, QUICKBAR, { slots = rows })
    else
        showUI(player, QUICKBAR, { modal = false, data = { slots = rows } })
    end
    bag.barShown = now
end

-- What is held goes back, and what is worn comes off, when the character no longer has it: given, eaten, sold, traded
-- or thrown away. The quick bar says what there is of each slot's thing. When the character appears in the world or picks
-- something up (bag.takeLog), a thick thing (a log) among their things that they do not carry yet goes onto the shoulder by
-- itself, as in the game: with a log in the bag they walk carrying it. Not at other times: work that gives wood (the
-- lumberjack's) must not end up with a burden the next swing cannot be done with.
-- an arrow: anything of the catalog named ...arrow, but a poisoned one (the game's poison is not worked out yet)
local function isArrow(item)
    return type(item) == "string" and item:match("arrow$") ~= nil and item:match("^poisoned") == nil
end

local function checkHand(player, bag)
    if not bag.ready then return end
    getContainerItems(bag.key, function(ok, stacks)
        if not ok or playing[player] ~= bag then return end
        local item = bag.holding
        local there, found, owned, thick = {}, false, 0, nil
        local arrows, arrowItem = 0, nil
        for _, stack in ipairs(stacks) do
            if isArrow(stack.item) and stack.amount > 0 then
                arrows = arrows + stack.amount
                arrowItem = arrowItem or stack.item
            end
            if isWorn(bag, stack) then there[placeOf(stack)] = true end
            if stack.item == item then found = true end
            if stack.item == bag.carried then owned = owned + stack.amount end
            local known = ITEMS[stack.item]
            if known and known.carry and stack.amount > 0 and not thick then thick = stack.item end
        end
        if bag.arrows ~= arrows or bag.arrowItem ~= arrowItem then   -- the quiver, for a bow (rp_combat)
            bag.arrows, bag.arrowItem = arrows, arrowItem
            triggerEvent("rp:arrows", player, arrows, arrowItem)
        end
        if bag.carried and owned < bag.carriedCount then setCarry(player, bag, bag.carried, owned) end
        if bag.takeLog and able(player) then
            bag.takeLog = nil
            if thick and not bag.carried then
                bag.holding = nil
                showHand(player, bag)
                if bag.shown then setUIData(player, WINDOW, { inHand = "" }) end
                setCarry(player, bag, thick, 1)
            end
        end
        local gone = {}
        for slot in pairs(bag.worn) do
            if not there[slot] then gone[#gone + 1] = slot end
        end
        for _, slot in ipairs(gone) do forget(bag, slot) end
        if #gone > 0 then protect(player, bag, stacks) end
        if item and bag.holding == item and not found then
            bag.holding = nil
            showHand(player, bag)
            if bag.shown then setUIData(player, WINDOW, { inHand = "" }) end
        end
        showBar(player, bag, stacks)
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

local function listed(list)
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
        selectedState = stack and stackState(stack) or "",
        selectedAbout = known and known.about or "",
        usable = stack ~= nil and usable(stack.item) and not spoiled(stack),
        holdable = known ~= nil and known.model ~= nil and bag.holding ~= stack.item,
        held = stack ~= nil and bag.holding == stack.item,
        carryable = stack ~= nil and known.carry == true and (bag.carried == nil or bag.carried == stack.item) and
            carriedCount(bag) < MAX_CARRY and stack.amount > carriedCount(bag),
        carried = stack ~= nil and bag.carried == stack.item,
        inHand = bag.holding and nameOf(bag.holding) or "",
        wearable = placeOf(stack) ~= nil and not isWorn(bag, stack),
        worn = stack ~= nil and isWorn(bag, stack),
        protection = placeOf(stack) and ("Chroni przed zimnem: " .. math.floor((known.cold or 0) * 100 + 0.5) ..
            ", przed upałem: " .. math.floor((known.heat or 0) * 100 + 0.5) .. ".") or "",
    }
end

-- what is in the container now, into the window (which is shown with it the first time); what has gone off first
local function refresh(player, bag, checked)
    checkHand(player, bag)
    if not bag.open then return end
    getContainerItems(bag.key, function(ok, stacks, info)
        if playing[player] ~= bag or not bag.open or not isElement(player) then return end
        if not ok then return print("cannot read an inventory: " .. stacks) end
        if not checked and expire(bag.key, stacks, function()
            if playing[player] == bag and isElement(player) then refresh(player, bag, true) end
        end) then
            return
        end
        bag.items = {}
        local rows = {}
        for _, stack in ipairs(stacks) do
            local id = tostring(stack.id)
            local known = ITEMS[stack.item]
            bag.items[id] = stack
            if bag.category == "all" or (known and known.category == bag.category) then
                local state = stackState(stack)
                if isWorn(bag, stack) then state = state == "" and "założone" or "założone, " .. state end
                rows[#rows + 1] = { id = id, name = nameOf(stack.item), amount = stack.amount, state = state,
                    weight = kilograms(known and known.weight * stack.amount or 0) }
            end
        end
        local data = selection(bag)
        data.items, data.used, data.slots = rows, #stacks, info.slots
        data.quick = quickRows(bag, stacks)
        data.body = {}
        for i, place in ipairs(PLACES) do
            local name = ""
            for _, stack in ipairs(stacks) do
                if bag.worn[place.slot] == stack.id then name = nameOf(stack.item) end
            end
            data.body[i] = { slot = place.slot, label = place.label, icon = place.icon, name = name, filled = name ~= "" }
        end
        data.categories, data.category = CATEGORIES, bag.category
        data.weight, data.capacity = kilograms(info.weight), info.capacity > 0 and kilograms(info.capacity) or "∞"
        data.message = bag.message or ""
        local list = people(player, bag)
        data.people, bag.shownPeople = list, listed(list)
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

-- in the window while it is open, else in the chat
local function say(player, bag, message)
    if not bag.open then return exports.rp_chat:notice(player, message) end
    bag.message = message
    if bag.shown then setUIData(player, WINDOW, { message = message }) end
end

-- this stack on that place of the body (what was there comes off), or nothing there; the stack must still be among
-- the character's things
local function wear(player, bag, slot, stack)
    if bag.busy then return end
    bag.busy = true
    getContainerItems(bag.key, function(ok, stacks)
        bag.busy = false
        if not ok or playing[player] ~= bag or not isElement(player) or not able(player) then return end
        local there = stack == nil
        for _, one in ipairs(stacks) do
            if stack and one.id == stack.id then there = true end
        end
        if not there then
            say(player, bag, "Tego już nie masz.")
            return refresh(player, bag)
        end
        if stack then
            bag.worn[slot] = stack.id
            dbQuery("INSERT INTO rp_worn(`character`, slot, stack) VALUES(?, ?, ?) " ..
                "ON CONFLICT(`character`, slot) DO UPDATE SET stack = excluded.stack", { bag.id, slot, stack.id })
        else
            forget(bag, slot)
        end
        protect(player, bag, stacks)
        bag.message = ""
        refresh(player, bag)
    end)
end

-- what the character wore when it was last here
local function dress(player, bag)
    dbQuery("SELECT slot, stack FROM rp_worn WHERE `character` = ?", { bag.id }, function(ok, rows)
        if not ok then return print("cannot read what is worn: " .. rows) end
        if playing[player] ~= bag or not isElement(player) then return end
        for _, row in ipairs(rows) do
            if WORN[row.slot] then bag.worn[row.slot] = row.stack end
        end
        dbQuery("SELECT slot, item FROM rp_quick WHERE `character` = ?", { bag.id }, function(read, kept)
            if not read then return print("cannot read the quick slots: " .. kept) end
            if playing[player] ~= bag or not isElement(player) then return end
            for _, row in ipairs(kept) do
                if row.slot >= 1 and row.slot <= QUICK and ITEMS[row.item] then bag.quick[row.slot] = row.item end
            end
            getContainerItems(bag.key, function(there, stacks)
                if not there or playing[player] ~= bag or not isElement(player) then return end
                protect(player, bag, stacks)
                checkHand(player, bag)   -- what is not there any more comes off
            end)
        end)
    end)
end

-- ---- using ----
local function use(player, bag, id)
    local stack = bag.items[id]
    if bag.busy or not stack or not usable(stack.item) or not able(player) then return end
    if spoiled(stack) then
        say(player, bag, "To się już zepsuło.")
        return refresh(player, bag)
    end
    local known = ITEMS[stack.item]
    local meal = { hunger = known.hunger or 0, thirst = known.thirst or 0, health = known.health or 0 }
    local statement = exports.rp_needs:mealStatement(player, meal)
    if not statement then return end
    -- one portion of what has portions (the last leaves what held them), else one of the stack
    local operation = { "take", bag.key, stack.id, 1 }
    if known.portions then
        operation = { "spend", bag.key, stack.id, 1, known.exhausted and { { known.exhausted, 1 } } or nil }
    end
    bag.busy = true
    -- the food goes and what it gives is written down in one transaction
    inventoryTransaction({ operation }, { statement }, function(ok, result)
        bag.busy = false
        if ok then
            exports.rp_needs:ate(player, bag.id, meal)
        elseif result ~= "no-item" and result ~= "not-enough" then
            print("cannot use an item: " .. result)
        end
        if playing[player] ~= bag or not isElement(player) then return end
        local left = ok and known.portions and result[1].uses or 0
        say(player, bag, ok and ("Użyto: " .. known.name .. (left > 0 and " (zostało porcji: " .. left .. ")" or "") .. ".")
            or "Tego już nie masz.")
        refresh(player, bag)
    end)
end

-- ---- the quick slots' keys ----
-- what a slot can keep: what is eaten or drunk, held in the hand or worn
local function slottable(item)
    local known = ITEMS[item]
    return known ~= nil and (usable(item) or known.model ~= nil or WORN[known.slot] == true)
end

local function forgetSlot(bag, n)
    bag.quick[n] = nil
    dbQuery("DELETE FROM rp_quick WHERE `character` = ? AND slot = ?", { bag.id, n })
end

-- a kind of thing into a slot (it leaves any other), or the slot emptied (item nil)
local function assign(bag, n, item)
    if not item then return forgetSlot(bag, n) end
    for other = 1, QUICK do
        if other ~= n and bag.quick[other] == item then forgetSlot(bag, other) end
    end
    bag.quick[n] = item
    dbQuery("INSERT INTO rp_quick(`character`, slot, item) VALUES(?, ?, ?) " ..
        "ON CONFLICT(`character`, slot) DO UPDATE SET item = excluded.item", { bag.id, n, item })
end

-- into the hand, or back out of it
local function take(player, bag, item)
    if item and carriedCount(bag) > 0 then return say(player, bag, "Masz ręce zajęte tym, co niesiesz na ramieniu.") end
    bag.holding = item
    if bag.open then bag.message = "" end
    showHand(player, bag)
    refresh(player, bag)
end

-- a slot's number key: its thing is eaten or drunk, put on or off, or taken into the hand or back
local function quickUse(player, bag, n)
    local item = bag.quick[n]
    if not item or bag.busy or not able(player) then return end
    if isPlayerFrozen(player) then return exports.rp_chat:notice(player, "Najpierw skończ to, co robisz.") end
    getContainerItems(bag.key, function(ok, stacks)
        if not ok or playing[player] ~= bag or not isElement(player) or not able(player) or bag.busy then return end
        local found, worn
        for _, stack in ipairs(stacks) do
            if stack.item == item then
                if isWorn(bag, stack) then worn = stack end
                if not found or spoiled(found) then found = stack end
            end
        end
        if not found then
            exports.rp_chat:notice(player, "Nie masz już: " .. nameOf(item) .. ".")
            return refresh(player, bag)
        end
        local place = placeOf(found)
        if place then
            if not bag.open then
                exports.rp_chat:notice(player, (worn and "Zdejmujesz: " or "Zakładasz: ") .. nameOf(item) .. ".")
            end
            return wear(player, bag, place, not worn and found or nil)
        end
        if usable(item) then
            bag.items[tostring(found.id)] = found
            return use(player, bag, tostring(found.id))
        end
        if ITEMS[item].model then take(player, bag, bag.holding ~= item and item or nil) end
    end)
end

local function quickKey(player, key)
    local bag = playing[player]
    local n = math.tointeger(tonumber(key))
    if bag and bag.ready and n then quickUse(player, bag, n) end
end

-- ---- tools in use ----
-- Work with a tool of this kind wears one the character carries: the one in the hand first, else the most worn one.
-- Gone when nothing is left of it (what it leaves behind takes its place). false: the character is not there.
function wearTool(player, tool, by)
    local bag = playing[player]
    by = math.tointeger(by)
    if not bag or not bag.ready or not by or by < 1 then return false end
    getContainerItems(bag.key, function(ok, stacks)
        if not ok or playing[player] ~= bag then return end
        local best
        for _, stack in ipairs(stacks) do
            local known = ITEMS[stack.item]
            if known and known.tool == tool and known.wear then
                if stack.item == bag.holding then
                    best = stack
                    break
                end
                if not best or (stack.uses or known.wear) < (best.uses or ITEMS[best.item].wear) then best = stack end
            end
        end
        if not best then return end
        local known = ITEMS[best.item]
        inventoryTransaction({ { "spend", bag.key, best.id, by, known.broken } }, function(done, result)
            if not done then
                if result ~= "no-item" then print("cannot wear a tool: " .. result) end
                return
            end
            if playing[player] ~= bag or not isElement(player) then return end
            if result[1].uses == 0 then exports.rp_chat:notice(player, "Zepsuło się: " .. known.name .. ".") end
            refresh(player, bag)
        end)
    end)
    return true
end

-- A bow lets an arrow go (rp_combat): one is taken from the quiver. false: the character is not there.
function spendArrow(player)
    local bag = playing[player]
    if not bag or not bag.ready then return false end
    getContainerItems(bag.key, function(ok, stacks)
        if not ok or playing[player] ~= bag then return end
        local best
        for _, stack in ipairs(stacks) do
            if isArrow(stack.item) and stack.amount > 0 and (not best or stack.item == bag.arrowItem) then best = stack end
        end
        if not best then return end
        inventoryTransaction({ { "take", bag.key, best.id, 1 } }, function(done)
            if done and playing[player] == bag and isElement(player) then refresh(player, bag) end
        end)
    end)
    return true
end

-- A fight wears the weapon in the hand (rp_combat). false: the character is not there.
function wearHeld(player, by)
    local bag = playing[player]
    by = math.tointeger(by)
    if not bag or not bag.ready or not bag.holding or not by or by < 1 then return false end
    local item = bag.holding
    local known = ITEMS[item]
    if not known or not known.wear then return true end
    getContainerItems(bag.key, function(ok, stacks)
        if not ok or playing[player] ~= bag then return end
        local held
        for _, stack in ipairs(stacks) do
            if stack.item == item and (not held or (stack.uses or known.wear) < (held.uses or known.wear)) then held = stack end
        end
        if not held then return end
        inventoryTransaction({ { "spend", bag.key, held.id, by, known.broken } }, function(done, result)
            if not done then
                if result ~= "no-item" then print("cannot wear a weapon: " .. result) end
                return
            end
            if playing[player] ~= bag or not isElement(player) then return end
            if result[1].uses == 0 then exports.rp_chat:notice(player, "Zepsuło się: " .. known.name .. ".") end
            refresh(player, bag)
        end)
    end)
    return true
end

-- ---- water ----
local NO_ROOM = { full = "Nie masz już wolnego miejsca.", ["too-heavy"] = "Więcej nie udźwigniesz." }
-- what holds water: filled from empty, or topped up (the game's catalog; without it a portion of water is given)
local VESSELS = { { full = "waterskinwithwater", empty = "waterskin", said = "Napełniasz bukłak." },
    { full = "bucketwithwater", empty = "bucket", said = "Napełniasz wiadro." } }

function drawWater(player)
    local bag = playing[player]
    if not bag or not bag.ready or not able(player) then return false end
    getContainerItems(bag.key, function(ok, stacks)
        if not ok or playing[player] ~= bag or not isElement(player) then return end
        local operations, said
        for _, vessel in ipairs(VESSELS) do
            local full = ITEMS[vessel.full]
            for _, stack in ipairs(full and full.portions and stacks or {}) do
                -- a half-empty one first, else an empty one
                if not operations and stack.item == vessel.full and (stack.uses or full.portions) < full.portions then
                    operations, said = { { "take", bag.key, stack.id, 1 }, { "add", bag.key, vessel.full, 1 } }, vessel.said
                end
            end
            for _, stack in ipairs(full and stacks or {}) do
                if not operations and stack.item == vessel.empty then
                    operations, said = { { "take", bag.key, stack.id, 1 }, { "add", bag.key, vessel.full, 1 } }, vessel.said
                end
            end
        end
        if not operations then operations, said = { { "add", bag.key, "water", 1 } }, "Nabierasz porcję wody." end
        inventoryTransaction(operations, function(done, why)
            if not done and not NO_ROOM[why] and why ~= "no-item" then print("cannot give water: " .. why) end
            if not isElement(player) then return end
            exports.rp_chat:notice(player, done and said or NO_ROOM[why] or "Nie udało się.")
            if playing[player] == bag then refresh(player, bag) end
        end)
    end)
    return true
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

-- For the rest of the gamemode: a pile made in a transaction of theirs (a felled tree's logs). newPile makes its
-- container and gives { number, operation, statement } for the transaction; afterwards pileDone(number, ok) shows it,
-- or takes the empty container away. false: there is no room for one more.
function newPile(x, y, z, dimension, item, amount)
    if not nextPile or not ITEMS[item] or lying + expected >= (math.tointeger(tonumber(get("maxPiles"))) or 500) then
        return false
    end
    local number = nextPile
    nextPile = number + 1
    expected = expected + 1
    coming[number] = { x = x, y = y, z = z, dimension = dimension, item = item, amount = amount }
    createContainer(pileKey(number), { slots = 4 })
    return { number = number, operation = { "add", pileKey(number), item, amount },
        statement = { "INSERT INTO rp_ground(id, map, x, y, z, dimension, item, amount) VALUES(?, ?, ?, ?, ?, ?, ?, ?)",
            { number, getServerMap(), x, y, z, dimension, item, amount } } }
end

function pileDone(number, ok)
    local pile = coming[number]
    if not pile then return false end
    coming[number] = nil
    expected = expected - 1
    if ok then
        putDown(number, pile.x, pile.y, pile.z, pile.dimension, pile.item, pile.amount)
    else
        inventoryTransaction({ { "destroy", pileKey(number) } })
    end
    return true
end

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
                if ok then bag.takeLog = true end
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
    local category = action:match("^category_(%a+)$")
    if category then
        for _, one in ipairs(CATEGORIES) do
            if one.id == category and bag.category ~= category then
                bag.category, bag.selected, bag.message = category, nil, ""
                return refresh(source, bag)
            end
        end
        return
    end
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
        return take(source, bag, stack.item)
    end
    if action == "unhold" then return take(source, bag, nil) end
    -- a thick thing onto the shoulder (a second one beside the first), or all that is carried put down
    id = action:match("^carry_(%d+)$")
    if id then
        local stack = bag.items[id]
        local known = stack and ITEMS[stack.item]
        if not known or not known.carry or not able(source) then return end
        local now = carriedCount(bag)
        if bag.carried and bag.carried ~= stack.item then return say(source, bag, "Na barku jest już co innego.") end
        if now >= MAX_CARRY then return say(source, bag, "Na barku zmieści się tylko jedna kłoda.") end
        if stack.amount <= now then return say(source, bag, "Nie masz tyle, żeby wziąć więcej na ramię.") end
        bag.message = ""
        bag.holding = nil
        showHand(source, bag)
        setCarry(source, bag, stack.item, now + 1)
        return refresh(source, bag)
    end
    if action == "uncarry" then
        bag.message = ""
        setCarry(source, bag, nil, 0)
        return refresh(source, bag)
    end
    -- a click on a quick slot: the chosen thing goes in (or, if it is there already, out); with nothing chosen the
    -- slot is emptied
    local slot = math.tointeger(tonumber(action:match("^slot_(%d)$")))
    if slot and slot >= 1 and slot <= QUICK then
        local stack = bag.selected and bag.items[bag.selected]
        bag.message = ""
        if stack and bag.quick[slot] ~= stack.item then
            if not slottable(stack.item) then return say(source, bag, "Tego nie da się trzymać pod ręką.") end
            assign(bag, slot, stack.item)
        elseif bag.quick[slot] then
            assign(bag, slot, nil)
        end
        return refresh(source, bag)
    end
    -- a click on a place of the body: what is worn there comes off, or the chosen thing goes on
    local place = action:match("^body_(%a+)$")
    if place then
        if not WORN[place] or not able(source) then return end
        if bag.worn[place] then return wear(source, bag, place, nil) end
        local stack = bag.selected and bag.items[bag.selected]
        if stack and placeOf(stack) == place then return wear(source, bag, place, stack) end
        return
    end
    id = action:match("^wear_(%d+)$")
    if id then
        local stack = bag.items[id]
        local slot = placeOf(stack)
        if not slot or not able(source) then return end
        return wear(source, bag, slot, stack)
    end
    id = action:match("^unwear_(%d+)$")
    if id then
        local stack = bag.items[id]
        if not stack or not isWorn(bag, stack) or not able(source) then return end
        return wear(source, bag, placeOf(stack), nil)
    end
    id = action:match("^drop_(%d+)$")
    if id then return drop(source, bag, id, values.amount) end
    local what, whom = action:match("^give_(%d+)_(%d+)$")
    if what then give(source, bag, what, whom, values.amount) end
end)

-- what goes off, goes off while its owner is in the world too
setTimer(function()
    for player, bag in pairs(playing) do
        if bag.ready then
            getContainerItems(bag.key, function(ok, stacks)
                if not ok or playing[player] ~= bag then return end
                expire(bag.key, stacks, function(done)
                    if done and playing[player] == bag and isElement(player) then
                        exports.rp_chat:notice(player, "Coś w twoich rzeczach się zepsuło.")
                        refresh(player, bag, true)
                    end
                end)
            end)
        end
    end
end, math.max(1, math.min(3600, math.tointeger(tonumber(get("spoilSeconds"))) or 60)) * 1000, 0)

-- who is near changes while the window is open
setTimer(function()
    for player, bag in pairs(playing) do
        if bag.shown then
            local list = people(player, bag)
            local now = listed(list)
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

-- The clothes a character starts in, as in the game: once in its life, worn at once (the row written in the same
-- transaction keeps it so). Those chosen in the creator (rp_characters), or else the setting starterClothes; one for
-- each place of the body. The setting left empty: none at all, also not the creator's.
local function starterClothes(player, bag)
    local list = {}
    for name in tostring(get("starterClothes") or ""):gmatch("[%w_.-]+") do list[#list + 1] = name end
    if #list == 0 then return end
    pcall(function()
        local chosen = exports.rp_characters:startingClothes(player)
        if type(chosen) == "table" and #chosen > 0 then list = chosen end
    end)
    local operations, places = {}, {}
    for _, name in ipairs(list) do
        local known = ITEMS[name]
        if not known or not WORN[known.slot] then
            print("starterClothes: there are no clothes '" .. tostring(name) .. "'")
        elseif not places[known.slot] then
            places[known.slot] = name
            operations[#operations + 1] = { "add", bag.key, name, 1 }
        end
    end
    if #operations == 0 then return end
    local statements = { { "INSERT INTO rp_inventory_clothes(`character`, given) VALUES(?, ?)", { bag.id, os.time() } } }
    inventoryTransaction(operations, statements, function(ok, why)
        if not ok then
            if not why:find("UNIQUE constraint failed: rp_inventory_clothes", 1, true) and not why:find("Duplicate entry", 1, true) then
                print("cannot give the starting clothes: " .. why)
            end
            return
        end
        if playing[player] ~= bag or not isElement(player) then return end
        getContainerItems(bag.key, function(there, stacks)
            if not there or playing[player] ~= bag or not isElement(player) then return end
            for _, stack in ipairs(stacks) do
                local slot = ITEMS[stack.item] and ITEMS[stack.item].slot
                if slot and places[slot] == stack.item and not bag.worn[slot] then
                    bag.worn[slot] = stack.id
                    dbQuery("INSERT INTO rp_worn(`character`, slot, stack) VALUES(?, ?, ?) " ..
                        "ON CONFLICT(`character`, slot) DO UPDATE SET stack = excluded.stack", { bag.id, slot, stack.id })
                end
            end
            protect(player, bag, stacks)
            refresh(player, bag)
        end)
    end)
end

-- what is given once in a character's life (`given` names its table) goes only to who has not had it: tried at every
-- entry, it would otherwise fail on the weight of what the character carries before the table could say so
local function once(player, bag, given, give)
    dbQuery("SELECT 1 FROM " .. given .. " WHERE `character` = ?", { bag.id }, function(ok, rows)
        if ok and #rows == 0 and playing[player] == bag and isElement(player) then give(player, bag) end
    end)
end

local function start(player, id)
    if not id or (playing[player] and playing[player].id == id) then return end
    local bag = { id = id, key = "rp:character:" .. id, items = {}, offered = {}, category = "all", worn = {}, quick = {} }
    playing[player] = bag
    setCarry(player, bag, nil, 0)
    createContainer(bag.key, limits(bag), function(ok, why)
        if not ok then return print("cannot make an inventory: " .. why) end
        if playing[player] ~= bag or not isElement(player) then return end
        bag.ready = true
        bindKey(player, "i", "down", toggle)
        for n = 1, QUICK do bindKey(player, tostring(n), "down", quickKey) end
        once(player, bag, "rp_inventory_kits", starterKit)
        once(player, bag, "rp_inventory_clothes", starterClothes)
        dress(player, bag)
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
    setCarry(source, bag, nil, 0)
    if bag.open then close(source, bag) end
    checkHand(source, bag)
end)

-- a log in the bag goes onto the shoulder when the character appears in the world (entering, or after a death)
addEventHandler("onPlayerSpawn", function()
    local bag = playing[source]
    if bag then
        bag.takeLog = true
        checkHand(source, bag)
    end
end)

-- what this resource put into hands goes with it
addEventHandler("onResourceStop", function()
    for player in pairs(playing) do
        if isElement(player) then
            setPlayerHeldItem(player, false)
            setPlayerCarry(player, false)
            setPlayerClothing(player, false)
            setPlayerOutfit(player, false)
            pcall(function()
                exports.rp_ui:setBurden(player, false)
                exports.rp_policy:setBurden(player, false)
            end)
        end
    end
end)

addEventHandler("onSettingChange", function()
    for _, bag in pairs(playing) do createContainer(bag.key, limits(bag)) end
end)

addEventHandler("onPlayerQuit", function() playing[source] = nil end)

-- the quiver of a bow in the hand (rp:arrows, rp_combat): the arrows may come into the bag in many ways, none of which
-- need open the window, so it is looked at every second while a bow is held
setTimer(function()
    for player, bag in pairs(playing) do
        local held = bag.holding and ITEMS[bag.holding]
        if held and held.tool == "bow" and bag.ready and isElement(player) then checkHand(player, bag) end
    end
end, 1000, 0)
