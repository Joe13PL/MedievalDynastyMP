-- The items of this gamemode. The few below are its own: what they are called, what one weighs (grams), how many fit in
-- a stack, what using one gives (hunger and thirst, of 100), and the game's own item whose model others see when it is
-- held in the hand (setPlayerHeldItem).
--
-- With the game's own catalog (data/rp_inventory/items.json, made from the owner's copy of the game by
-- tools/make_items.py and never shipped with the gamemode) every item of the game is there too, with its weight, food
-- and drink, strength, portions and going off. The gamemode's own ones then take what the game says of the item they
-- stand for (`game`), and keep their names here.
--
-- An item: { name, weight, stack, hunger, thirst, health, model, category, tool, about, price,
--            wear = a new one's strength (it wears out in use), broken = { { item, amount } } it leaves behind,
--            portions = how many times it can be used, exhausted = what is left then,
--            fresh = the part of its freshness lost in a season, expired = { { item, amount } } it goes off into,
--            slot = where on the body it is worn, cold, heat = how it keeps from cold and from heat (the game's: a
--            hundredth is a little, as a shirt's 0.04),
--            outfit = the game's clothing it is (a row of the game's table of items): while it is worn the body shows it
--            as the game shows its own character's (setPlayerOutfit), and is bare where nothing is worn,
--            look = the model everyone sees over the body while it is worn: a .glb <file> of this resource, made in
--            Blender on the template of the character (docs/clothes.md),
--            weapon = what it does held in the hand in a fight (rp_combat; the game's DT_WeaponDamage): { damage = the
--            game's 0..1, angle = the arc it sweeps (degrees), reach = cm, next = the share the next one hit takes,
--            kind = "slashing" | "piercing" | "blunt", block = what a block with it takes off, 0..1 },
--            armour = how it keeps off each kind of blow while worn (the game's DT_Armors): { slashing =, piercing =,
--            blunt = }, 0..1,
--            holds = how many kilograms more the character carries while it is worn (a backpack) }
ITEMS = {
    bread = { name = "Chleb", weight = 400, stack = 10, hunger = 25, model = "RyeBread", game = "ryebread",
        category = "food" },
    apple = { name = "Jabłko", weight = 150, stack = 20, hunger = 8, thirst = 7, model = "APPLE", game = "apple",
        category = "food" },
    water = { name = "Porcja wody", weight = 500, stack = 5, thirst = 35, model = "Waterskin", category = "food" },
    wood = { name = "Drewno", weight = 2000, stack = 20, model = "Log", game = "log", category = "crafting" },
    torch = { name = "Pochodnia", weight = 800, stack = 5, model = "SimpleTorch", game = "simpletorch",
        category = "tools", tool = "torch" },
    axe = { name = "Siekiera", weight = 2500, stack = 1, model = "StoneAxe", game = "stoneaxe", category = "tools",
        tool = "axe",
        weapon = { damage = 0.4, angle = 120, reach = 110, next = 0.5, kind = "slashing", block = 0.6 } },
    sword = { name = "Żelazny miecz", weight = 1250, stack = 1, model = "IronSword", game = "ironsword",
        category = "tools",
        weapon = { damage = 0.8, angle = 120, reach = 150, next = 0.5, kind = "slashing", block = 0.95 } },
    -- a bow (rp_combat): drawn with the left button, let go it shoots an arrow of the quiver (any item named ...arrow)
    bow = { name = "Łuk", weight = 900, stack = 1, model = "Bow", game = "bow", category = "tools", tool = "bow",
        weapon = { damage = 0.2, angle = 25, reach = 200, next = 0.25, kind = "piercing", block = 0 } },
    stonearrow = { name = "Kamienna strzała", weight = 30, stack = 50, model = "StoneArrow", game = "stonearrow",
        category = "tools" },
    ironarrow = { name = "Żelazna strzała", weight = 40, stack = 50, model = "IronArrow", game = "ironarrow",
        category = "tools" },
    coin = { name = "Moneta", weight = 5, stack = 1000000, game = "coin", category = "misc" },
    -- hunting (rp_hunting): what an animal gives, and the knife that skins it
    meat = { name = "Mięso", weight = 200, stack = 30, hunger = 6, game = "meat", category = "food" },
    leather = { name = "Skóra", weight = 250, stack = 20, game = "leather", category = "crafting" },
    fur = { name = "Futro", weight = 250, stack = 20, game = "fur", category = "crafting" },
    knife = { name = "Kamienny nóż", weight = 500, stack = 1, game = "stoneskinningknife", category = "tools",
        tool = "knife", wear = 40 },
    -- the game's plain clothes, which a new character wears (the setting starterClothes)
    shirt = { name = "Zwykła koszula", weight = 250, stack = 1, slot = "chest", cold = 0.04, heat = 0.02,
        category = "clothes", outfit = "Shirt_A", game = "shirt_a" },
    trousers = { name = "Zwykłe spodnie", weight = 300, stack = 1, slot = "legs", cold = 0.04, heat = 0.02,
        category = "clothes", outfit = "Pants", game = "pants" },
    shoes = { name = "Zwykłe buty", weight = 150, stack = 1, slot = "feet", cold = 0.08, heat = 0.02,
        category = "clothes", outfit = "SimpleShoes", game = "simpleshoes" },
    tunic = { name = "Prosta tunika", weight = 250, stack = 1, slot = "chest", cold = 0.06, heat = 0.03,
        category = "clothes", outfit = "Shirt_B", game = "shirt_b" },
    wraps = { name = "Proste spodnie", weight = 350, stack = 1, slot = "legs", cold = 0.06, heat = 0.03,
        category = "clothes", outfit = "PantsWraps", game = "pantswraps" },
    plainshoes = { name = "Proste buty", weight = 150, stack = 1, slot = "feet", cold = 0.14, heat = 0,
        category = "clothes", outfit = "Shoes", game = "shoes" },
    dress = { name = "Prosta sukienka", weight = 600, stack = 1, slot = "chest", cold = 0.06, heat = 0.03,
        category = "clothes", outfit = "SimpleDress", game = "simpledress" },
    -- the gamemode's own armour: not of the game, made in Blender (tools/blender/make_test_armour.py). It takes the place
    -- of the shirt: the bare torso under it, the arms bare. It keeps as the game's iron armour does.
    cuirass = { name = "Kirys", weight = 8000, stack = 1, slot = "chest", cold = 0.04, heat = -0.34, category = "clothes",
        look = "models/kirys.glb", about = "Żelazne płyty na tułów. Własny model serwera.",
        armour = { slashing = 0.6, piercing = 0.4, blunt = 0.2 } },
    -- a backpack on the back, the gamemode's own model (tools/blender/make_backpack.py; "Vintage Leather Adventurer's
    -- Backpack" by Mobashir Tahsin, CC-BY-4.0: models/plecak-CREDITS.txt): while worn, more is carried
    backpack = { name = "Skórzany plecak", weight = 2500, stack = 1, slot = "backpack", category = "clothes",
        look = "models/plecak.glb", holds = 20, about = "Skórzany plecak ze zwiniętym kocem: +20 kg udźwigu." },
}

-- the categories of the inventory window, as the game's
CATEGORIES = {
    { id = "all", label = "Wszystko" }, { id = "food", label = "Jedzenie" }, { id = "tools", label = "Narzędzia" },
    { id = "clothes", label = "Ubrania" }, { id = "crafting", label = "Surowce" }, { id = "misc", label = "Różne" },
}

-- the places on the body where the game shows its clothes: an item of the catalog worn there is its own `outfit`
OUTFIT_SLOTS = { head = true, hood = true, chest = true, gloves = true, legs = true, feet = true }
-- (the game's own backpacks, slot "backpack", are worn on the back too, without a model and without more to carry:
-- what they add in the game is not in its catalog)

local CATALOG = "items.json"
KINDS = { slashing = true, piercing = true, blunt = true }   -- of blows (weapon.kind, armour)
local STACK = 1000   -- the game counts weight, not stacks: a stack is as large as makes no difference

local function copy(list, name)
    local out = {}
    for _, entry in ipairs(list or {}) do
        local item = name(entry[1])
        local amount = math.tointeger(entry[2])
        if item and amount and amount > 0 then out[#out + 1] = { item, amount } end
    end
    return #out > 0 and out or nil
end

-- an entry of the catalog as an item here; `name` says what the gamemode calls an item the catalog speaks of
local function fromCatalog(entry, name)
    local item = {
        name = tostring(entry.name), weight = math.tointeger(entry.weight) or 0,
        category = tostring(entry.category or "misc"), tool = entry.tool, slot = entry.slot,
        outfit = OUTFIT_SLOTS[entry.slot] and type(entry.row) == "string" and entry.row:match("^[%w_]+$") and entry.row or nil,
        model = entry.model and entry.row or nil, about = entry.about, price = tonumber(entry.price),
        quest = entry.quest, dlc = entry.dlc,
    }
    local function protection(value)
        local amount = tonumber(value) or 0
        return amount >= -10 and amount <= 10 and amount or 0
    end
    item.cold, item.heat = protection(entry.cold), protection(entry.heat)
    local function share(value)
        local amount = tonumber(value)
        return amount and amount >= 0 and amount <= 1 and amount or nil
    end
    local weapon = type(entry.weapon) == "table" and entry.weapon
    local kind = weapon and KINDS[weapon.kind] and weapon.kind
    local reach, angle = weapon and tonumber(weapon.reach), weapon and tonumber(weapon.angle)
    if kind and share(weapon.damage) and reach and reach >= 10 and reach <= 500 and angle and angle >= 1 and angle <= 360 then
        item.weapon = { damage = share(weapon.damage), angle = angle, reach = reach, next = share(weapon.next) or 0.5,
            kind = kind, block = share(weapon.block) or 0 }
    end
    if type(entry.armour) == "table" and item.outfit then
        local armour = {}
        for name in pairs(KINDS) do armour[name] = share(entry.armour[name]) end
        if next(armour) then item.armour = armour end
    end
    local function meal(value) return math.floor((tonumber(value) or 0) * 100 + 0.5) end
    -- what is poisonous is not eaten here: the game's poison is not worked out yet
    if (tonumber(entry.poison) or 0) <= 0 then
        item.hunger, item.thirst, item.health = meal(entry.food), meal(entry.water), meal(entry.health)
        if item.hunger == 0 then item.hunger = nil end
        if item.thirst == 0 then item.thirst = nil end
        if item.health == 0 then item.health = nil end
    end
    if math.tointeger(entry.portions) then
        item.portions = entry.portions
        item.exhausted = entry.exhausted and name(entry.exhausted) or nil
    elseif math.tointeger(entry.wear) then
        item.wear = entry.wear
        item.broken = copy(entry.broken, name)
    end
    if (tonumber(entry.fresh) or 0) > 0 then
        item.fresh = tonumber(entry.fresh)
        item.expired = copy(entry.expired, name)
    end
    item.stack = (item.wear or item.portions) and 1 or STACK
    return item
end

local function loadCatalog()
    if not fileExists(CATALOG) then return 0 end
    local text, why = fileRead(CATALOG)
    local data = text and fromJSON(text)
    if type(data) ~= "table" or data.format ~= 1 or type(data.items) ~= "table" then
        print("the item catalog " .. CATALOG .. " cannot be read: " .. tostring(why or "not a catalog"))
        return 0
    end
    local entries = {}
    for _, entry in ipairs(data.items) do
        if type(entry) == "table" and type(entry.id) == "string" and type(entry.name) == "string" and
            entry.id:match("^[a-z0-9_.%-]+$") and #entry.id <= 48 then
            entries[entry.id] = entry
        end
    end
    -- the catalog's items by the names of this gamemode: its own ones stand for some of the game's. An item of the
    -- game whose name one of those has already, standing for another (the game's torch beside "torch", which is its
    -- simple one), is "game." and its name.
    local own, taken = {}, {}
    for id, item in pairs(ITEMS) do
        taken[id] = true
        if item.game then own[item.game] = id end
    end
    local function name(id)
        if own[id] then return own[id] end
        if not entries[id] then return nil end
        return taken[id] and "game." .. id or id
    end
    local count = 0
    for id, entry in pairs(entries) do
        local here = name(id)
        local item = fromCatalog(entry, name)
        if here == "coin" then
            ITEMS.coin.model = item.model    -- money stays the gamemode's own: it is counted, not weighed
        else
            if own[id] then item.name = ITEMS[here].name end
            if here ~= id then item.game = id end   -- which of the game's it is
            ITEMS[here] = item
            count = count + 1
        end
    end
    return count
end

local fromGame = loadCatalog()
if fromGame > 0 then print("the game's item catalog: " .. fromGame .. " items") end

-- what can be carried on the shoulder (docs/gamemode.md): the game's things by their rows, also when the catalog has
-- replaced the item's entry; the game has no picture of carrying anything else but a log
local CARRIED = { log = true }
for _, item in pairs(ITEMS) do
    if item.game and CARRIED[item.game] then item.carry = true end
end

for name, item in pairs(ITEMS) do
    local weight = math.max(0, math.min(1000000, item.weight or 0))
    defineItem(name, { stack = item.stack, weight = weight, uses = item.portions or item.wear or 0,
        stamped = item.fresh ~= nil })
end
