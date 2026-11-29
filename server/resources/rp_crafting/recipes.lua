-- Which workshop makes what, as in the game (the workshops' own settings, read in the game, 2.7.0.5), what the
-- categories and tools are called here, and the recipes themselves: data/rp_crafting/recipes.json, the game's content,
-- made from the owner's copy of the game by tools/make_items.py.

-- what is made without a workshop
HAND = { name = "Rzemiosło pod ręką", categories = { "Survival", "Handcrafts" } }

-- kind -> { name, categories }: the kinds a server's workshops can be (the setting workshops<Map>)
WORKSHOPS = {
    -- with the carpenter's planks: building takes them, and a server's world may have no carpenter's table
    smithy = { name = "Stół warsztatowy", categories = { "WoodenTools", "StoneTools", "Carpenting", "WoodenWeapons",
        "StoneWeapons", "LegendaryWeapons_Workbench" } },
    anvil = { name = "Kowadło", categories = { "CopperTools", "BronzeTools", "IronTools", "CopperWeapons",
        "BronzeWeapons", "IronWeapons", "EliteWeapons", "LegendaryWeapons_Anvil", "BronzeArmourSet", "IronArmourSet",
        "EliteArmourSet" } },
    forge = { name = "Piec hutniczy", categories = { "Smelting" } },
    campfire = { name = "Ognisko", categories = { "Roasting" } },
    cauldron = { name = "Kocioł", categories = { "Soups", "Porridges", "Other_Cooking" } },
    stove = { name = "Piec chlebowy", categories = { "Bread", "Pie", "Tart" } },
    salting = { name = "Beczka do solenia", categories = { "Salting" } },
    drying = { name = "Suszarnia", categories = { "Drying" } },
    quern = { name = "Żarna", categories = { "Flour" } },
    millstone = { name = "Kamień młyński", categories = { "Flour_Mill" } },
    threshing = { name = "Klepisko", categories = { "Grains" } },
    barn = { name = "Stół w stodole", categories = { "AnimalsAndOther" } },
    spinning = { name = "Kołowrotek", categories = { "Threads" } },
    loom = { name = "Krosno", categories = { "Fabrics" } },
    tailoring = { name = "Stół krawiecki", categories = { "BasicClothes", "SimpleClothes", "WinterClothes",
        "LightClothes", "FineClothes", "WarmClothes", "NobleClothes", "RichClothes", "ThinPaddedArmour",
        "ThickPaddedArmour", "ExcellentPaddedArmour", "SeamsterClothes", "BlacksmithClothes", "CookClothes",
        "LegendaryClothes", "BackpacksAndPouches", "HorseTack", "TailoringOther" } },
    carpenter = { name = "Stół ciesielski", categories = { "Carpenting" } },
    woodworking = { name = "Stół stolarski", categories = { "WickerAndWooden", "VasesWithFlowers" } },
    pottery = { name = "Koło garncarskie", categories = { "Pottery" } },
    hunting = { name = "Stół myśliwski", categories = { "Archery" } },
    fishing = { name = "Chata rybacka", categories = { "Fishing" } },
    herbalist = { name = "Stół zielarza", categories = { "PotionsHealing", "PotionsEnhancement", "PotionsOther",
        "PoisonedAmmo", "Dyes" } },
    brewing = { name = "Stanowisko piwowara", categories = { "BeersAndMead" } },
    juice = { name = "Prasa do soków", categories = { "Juices" } },
    wine = { name = "Beczka na wino", categories = { "Wines" } },
    well = { name = "Żuraw studzienny", categories = { "WellWater" } },
}

-- the game names only some of its categories in Polish; here all of them are
local CATEGORY_NAMES = {
    Survival = "Przetrwanie", Handcrafts = "Rękodzieło", Roasting = "Pieczenie", Soups = "Zupy",
    Porridges = "Kasze", Other_Cooking = "Inne potrawy", Salting = "Solenie", Drying = "Suszenie",
    Bread = "Chleby", Pie = "Placki", Tart = "Tarty", Flour = "Mąka", Flour_Mill = "Mąka", Grains = "Ziarna",
    AnimalsAndOther = "Zwierzęta i inne", Threads = "Nici", Fabrics = "Tkaniny", Carpenting = "Ciesielstwo",
    WickerAndWooden = "Z wikliny i drewna", VasesWithFlowers = "Wazony z kwiatami", Pottery = "Garncarstwo",
    Archery = "Łucznictwo", Fishing = "Rybactwo", Juices = "Soki", Wines = "Wina", BeersAndMead = "Piwa i miody",
    Smelting = "Wytapianie", WellWater = "Woda ze studni", PotionsHealing = "Mikstury lecznicze",
    PotionsEnhancement = "Mikstury wzmacniające", PotionsOther = "Inne mikstury", PoisonedAmmo = "Zatruta amunicja",
    Dyes = "Barwniki", WoodenTools = "Narzędzia drewniane", StoneTools = "Narzędzia kamienne",
    CopperTools = "Narzędzia miedziane", BronzeTools = "Narzędzia z brązu", IronTools = "Narzędzia żelazne",
    WoodenWeapons = "Broń drewniana", StoneWeapons = "Broń kamienna", CopperWeapons = "Broń miedziana",
    BronzeWeapons = "Broń z brązu", IronWeapons = "Broń żelazna", EliteWeapons = "Broń elitarna",
    LegendaryWeapons_Anvil = "Legendarna broń", LegendaryWeapons_Workbench = "Legendarna broń",
    BronzeArmourSet = "Zbroja z brązu", IronArmourSet = "Zbroja żelazna", EliteArmourSet = "Zbroja elitarna",
    BasicClothes = "Ubrania podstawowe", SimpleClothes = "Ubrania proste", WinterClothes = "Ubrania zimowe",
    LightClothes = "Ubrania lekkie", FineClothes = "Ubrania porządne", WarmClothes = "Ubrania ciepłe",
    NobleClothes = "Ubrania szlacheckie", RichClothes = "Ubrania bogate", ThinPaddedArmour = "Lekkie przeszywanice",
    ThickPaddedArmour = "Grube przeszywanice", ExcellentPaddedArmour = "Wyborne przeszywanice",
    SeamsterClothes = "Strój krawca", BlacksmithClothes = "Strój kowala", CookClothes = "Strój kucharza",
    LegendaryClothes = "Legendarne ubrania", BackpacksAndPouches = "Plecaki i sakwy", HorseTack = "Rząd koński",
    TailoringOther = "Różne",
}

TOOL_NAMES = {
    axe = "siekiera", pickaxe = "kilof", knife = "nóż", hammer = "młotek", hoe = "motyka", scythe = "sierp",
    scissors = "nożyce", shovel = "łopata", spear = "włócznia", fishingspear = "oszczep rybacki",
    fishingrod = "wędka", bucket = "wiadro", torch = "pochodnia", basket = "koszyk",
}

local FILE = "recipes.json"

-- The items of this gamemode, as rp_inventory describes them. The catalog speaks of the game's items by their own
-- names; some of them are the gamemode's (its `game` says which of the game's it stands for).
ITEMS = exports.rp_inventory:describeItems()
local here = {}
for name, item in pairs(ITEMS) do here[item.game or name] = name end

-- id -> { id, gives = { { item, amount } }, needs = { { item, amount } }, time, tool, toolCost,
--         reward = what a piece teaches (rp_skills), locked = { technology, points, price } or nil }
RECIPES = {}
CATEGORIES = {}   -- id -> { id, name, recipes = { ids } }

-- the stacks of a recipe's line in the gamemode's names, the same item once; nil when it names an item there is not
local function stacks(list)
    local out, at = {}, {}
    for _, entry in ipairs(type(list) == "table" and list or {}) do
        local name = type(entry) == "table" and here[entry[1]]
        local amount = name and math.tointeger(entry[2])
        if not amount or amount < 1 or amount > 1000 then return nil end
        if at[name] then
            at[name][2] = at[name][2] + amount
        else
            at[name] = { name, amount }
            out[#out + 1] = at[name]
        end
    end
    return out
end

-- what must be known and paid before the recipe can be made; the technology may be none
local function lockOf(locked)
    if type(locked) ~= "table" then return nil end
    return { technology = type(locked.tech) == "string" and exports.rp_skills:technologyName(locked.tech) and
            locked.tech or nil,
        points = math.max(0, math.min(1000000, math.tointeger(locked.points) or 0)),
        price = math.max(0, math.min(1000000000, math.tointeger(locked.price) or 0)) }
end

local function load()
    if not fileExists(FILE) then return end
    local text, why = fileRead(FILE)
    local data = text and fromJSON(text)
    if type(data) ~= "table" or data.format ~= 1 or type(data.recipes) ~= "table" or
        type(data.categories) ~= "table" then
        return print("the recipes in " .. FILE .. " cannot be read: " .. tostring(why or "not a list of recipes"))
    end
    local count, skipped, old = 0, 0, false
    for _, entry in ipairs(data.recipes) do
        local id = type(entry) == "table" and entry.id
        if type(id) == "string" and id:match("^[a-z0-9_.%-]+$") and #id <= 48 and not RECIPES[id] then
            local gives, needs = stacks(entry.gives), stacks(entry.needs)
            if gives and gives[1] and needs then
                RECIPES[id] = { id = id, gives = gives, needs = needs,
                    time = math.max(1, math.min(3600, math.tointeger(entry.time) or 1)),
                    tool = type(entry.tool) == "string" and entry.tool or nil,
                    toolCost = math.max(0, math.min(100000, math.tointeger(entry.toolCost) or 0)),
                    reward = { skill = entry.skill, technology = entry.tech }, locked = lockOf(entry.locked) }
                old = old or entry.locked == true
                count = count + 1
            else
                skipped = skipped + 1
            end
        end
    end
    for _, category in ipairs(data.categories) do
        local id = type(category) == "table" and category.id
        if type(id) == "string" and id:match("^[%w_]+$") and #id <= 48 then
            local list = {}
            for _, recipe in ipairs(type(category.recipes) == "table" and category.recipes or {}) do
                if RECIPES[recipe] then list[#list + 1] = recipe end
            end
            if #list > 0 then
                CATEGORIES[id] = { id = id, name = CATEGORY_NAMES[id] or tostring(category.name or id), recipes = list }
            end
        end
    end
    if old then
        print("the recipes are from an older version of tools/make_items.py: none of them is locked and no work " ..
            "teaches anything; make the catalog again")
    end
    print("the game's recipes: " .. count .. (skipped > 0 and " (" .. skipped .. " name items there are not)" or ""))
end

load()
