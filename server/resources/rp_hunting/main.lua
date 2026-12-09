-- Game in the woods. Each animal is a figure of the server (createNpc) that everyone sees as one of the game's animals
-- (setNpcCreature); what it does is decided here, twice a second: it grazes, walks about its place, runs from people
-- who come near (deer, hares) or goes for them (a boar that is hurt or crowded, a wolf). A swing of a weapon reaches it
-- (rp_combat calls hit); at no health it lies down dead where it is, and whoever killed it learns hunting. E by a dead
-- one skins it with a knife: what it gives, the knife's wear and what skinning teaches are one transaction. The numbers
-- are the game's (DT_ListOfAnimals: health, damage, what it gives; the hunting skill for a kill and for skinning).
local MAP = getServerMap()
local TICK = 500

-- the kinds: the game's numbers; fear = how far it notices people (cm), angry = how near it does not suffer them
local KINDS = {
    doe = { name = "Sarna", dead = "Martwa sarna", health = 1.3, fear = 2500, walk = 150, run = 650,
        loot = { { "meat", 10 }, { "leather", 4 }, { "skull_deer", 1 } }, setting = "does" },
    buck = { name = "Jeleń", dead = "Martwy jeleń", health = 1.6, fear = 2500, walk = 160, run = 700,
        loot = { { "meat", 12 }, { "leather", 6 }, { "skull_deer", 1 } }, setting = "bucks" },
    boar = { name = "Dzik", dead = "Martwy dzik", health = 1.4, damage = 0.35, angry = 500, walk = 120, run = 500,
        loot = { { "meat", 21 }, { "leather", 5 } }, setting = "boars" },
    hare = { name = "Zając", dead = "Martwy zając", health = 0.02, fear = 1500, walk = 60, run = 450,
        loot = { { "meat", 2 }, { "fur", 2 } }, setting = "hares" },
    wolf = { name = "Wilk", dead = "Martwy wilk", health = 1.2, damage = 0.25, angry = 1500, walk = 130, run = 550,
        loot = { { "meat", 10 }, { "fur", 4 } }, setting = "wolves" },
}
local ORDER = { "doe", "buck", "boar", "hare", "wolf" }
local KILL_XP, SKIN_XP = 12, 3          -- the game's SkillForKillValue and SkillForSkinningValue
local CENTRES = { valley = { 39400, 12100 } }   -- about the crossroads (Rozstaje)
local STAND = 110                       -- a figure's middle above the ground

local animals = {}    -- npc -> { npc, key, kind, home = {x, y}, health, state, till, target, aim, bitten, by }
local carcasses = {}  -- world object -> the animal
local comings = {}    -- { { key, at } }: animals that come in place of killed ones
local working = {}    -- player -> { animal, left, from = {x, y, z}, started, writing }
local now = 0         -- ms since the start, counted by the tick
local serial = 0      -- for the figures' names, which must differ

local ITEMS = exports.rp_inventory:describeItems()
local KNIFE = false   -- whether the catalog has knives at all: then skinning needs one
for _, item in pairs(ITEMS) do
    if item.tool == "knife" then KNIFE = true end
end

local function number(name, least, most, otherwise)
    local value = tonumber(get(name))
    if not value then return otherwise end
    return math.max(least, math.min(most, value))
end

local function enabled()
    local on = tostring(get("enabled"))
    return on ~= "false" and on ~= "0"
end

local function tell(player, text)
    if isElement(player) then exports.rp_chat:notice(player, text) end
end

local function able(player)
    return isElement(player) and isPlayerSpawned(player) and not isPlayerDead(player)
end

local function centre()
    local x, y = tostring(get("centre") or ""):match("^%s*(%-?[%d.]+)%s+(%-?[%d.]+)%s*$")
    if x then return { tonumber(x), tonumber(y) } end
    return CENTRES[MAP]
end

-- the living characters in the animals' world, with where they are
local function people()
    local out = {}
    for _, player in ipairs(getPlayers()) do
        if able(player) and (getPlayerDimension(player) or 0) == 0 and exports.rp_characters:getCharacterId(player) then
            local x, y, z = getPlayerPosition(player)
            if x then out[#out + 1] = { player = player, x = x, y = y, z = z } end
        end
    end
    return out
end

local function nearest(list, x, y)
    local best, bestDistance
    for _, one in ipairs(list) do
        local d = math.sqrt((one.x - x) ^ 2 + (one.y - y) ^ 2)
        if not best or d < bestDistance then best, bestDistance = one, d end
    end
    return best, bestDistance
end

-- a place in the ring about the centre where an animal can stand, away from people; nil when none was found
local function place(list, away)
    local middle = centre()
    if not middle then return nil end
    local near, far = number("near", 0, 200000, 6000), number("far", 100, 200000, 25000)
    if far < near then near, far = far, near end
    for _ = 1, 40 do
        local angle, distance = math.random() * 2 * math.pi, near + math.random() * (far - near)
        local x, y = middle[1] + math.cos(angle) * distance, middle[2] + math.sin(angle) * distance
        local _, from = nearest(list, x, y)
        if isWalkable(x, y) and (not from or from >= away) then return math.floor(x), math.floor(y) end
    end
    return nil
end

-- ---- the animals ----
local function graze(animal, shortly)
    animal.state = "graze"
    animal.till = now + (shortly and 1000 or math.random(5000, 20000))
    animal.target = nil
end

-- away: how far from people it must come (one in place of a killed one comes where nobody sees it)
local function spawn(key, list, away)
    local kind = KINDS[key]
    local x, y = place(list, away or 5000)
    if not x then return false end
    local ground = getGroundZ(x, y)
    if not ground then return false end
    serial = serial + 1
    local npc, why = createNpc(kind.name .. " " .. serial, x, y, ground + STAND, math.random(0, 359), 0)
    if not npc then
        print("rp_hunting: " .. kind.name .. ": " .. tostring(why))
        return false
    end
    setNpcCreature(npc, key)
    local animal = { npc = npc, key = key, kind = kind, home = { x, y },
        health = kind.health * number("healthScale", 0.01, 100000, 50) }
    animals[npc] = animal
    graze(animal)
    return true
end

local function goTo(animal, x, y, speed)
    local ok = walkNpcTo(animal.npc, x, y, speed)
    return ok == true
end

local function wander(animal)
    for _ = 1, 10 do
        local angle, distance = math.random() * 2 * math.pi, 300 + math.random() * 1500
        local x, y = animal.home[1] + math.cos(angle) * distance, animal.home[2] + math.sin(angle) * distance
        if isWalkable(x, y) and goTo(animal, x, y, animal.kind.walk) then
            animal.state = "wander"
            return
        end
    end
    graze(animal)
end

-- away from (fx, fy), as far as a run
local function flee(animal, fx, fy)
    local x, y = getPlayerPosition(animal.npc)
    if not x then return end
    local away = math.atan(y - fy, x - fx)
    for try = 1, 12 do
        local angle = away + (math.random() - 0.5) * (try <= 6 and 1.2 or 2.4)
        local distance = (try <= 8 and 4000 or 2000) + math.random() * 2000
        local tx, ty = x + math.cos(angle) * distance, y + math.sin(angle) * distance
        if isWalkable(tx, ty) and goTo(animal, tx, ty, animal.kind.run) then
            animal.state = "flee"
            animal.target = nil
            return
        end
    end
end

local function charge(animal, player)
    if animal.state ~= "charge" or animal.target ~= player then animal.aim = nil end
    animal.state = "charge"
    animal.target = player
    animal.till = now + 20000
end

local function nameOf(player)
    return exports.rp_characters:getCharacterName(player) or getPlayerName(player)
end

local function bite(animal, player)
    if animal.bitten and now - animal.bitten < number("biteMs", 200, 60000, 2000) then return end
    animal.bitten = now
    local health = getPlayerStat(player, "health")
    if not health then return end
    local amount = (animal.kind.damage or 0) * number("bite", 0, 1000, 40)
    local left = math.max(0, health - amount)
    setPlayerStat(player, "health", left)
    showPlayerHurt(player, false, amount)
    if left <= 0 then killPlayer(player, "zabity przez: " .. animal.kind.name) end
end

-- the one who killed it learns hunting
local function teach(player, amount)
    local id = isElement(player) and exports.rp_characters:getCharacterId(player)
    if not id then return end
    local taught = exports.rp_skills:reward(id, { skill = { "hunting", amount } })
    if #taught.statements == 0 then return end
    dbBatch(taught.statements, function(ok)
        if ok and isElement(player) then exports.rp_skills:rewarded(player, id, taught.parts) end
    end)
end

local function forget(animal)
    animals[animal.npc] = nil
    if animal.object then
        carcasses[animal.object] = nil
        destroyWorldObject(animal.object)
    end
    destroyNpc(animal.npc)
    comings[#comings + 1] = { animal.key, now + number("respawnMinutes", 0, 100000, 10) * 60000 }
end

local function die(animal, killer)
    animal.state = "dead"
    animal.target = nil
    stopNpc(animal.npc)
    setNpcCreature(animal.npc, animal.key, true)
    local x, y, z = getPlayerPosition(animal.npc)
    if x then
        animal.object = createWorldObject(x, y, z, { label = animal.kind.dead, prompt = "Oprawić",
            useRange = number("reach", 100, 1000, 300), showRange = 2000 })
        if animal.object then carcasses[animal.object] = animal end
    end
    animal.till = now + number("carcassMinutes", 1, 100000, 15) * 60000
    if killer then
        print(("%s killed %s"):format(nameOf(killer), animal.kind.name))
        teach(killer, KILL_XP)
    end
end

-- a weapon's blow (rp_combat): true when it was an animal of these
function hit(attacker, npc, amount)
    local animal = animals[npc]
    amount = tonumber(amount)
    if not animal or animal.state == "dead" or not amount or amount ~= amount then return false end
    animal.health = animal.health - math.max(0, amount)
    if animal.health <= 0 then
        die(animal, isElement(attacker) and attacker or nil)
    elseif animal.kind.damage and isElement(attacker) then
        charge(animal, attacker)
    elseif isElement(attacker) then
        local x, y = getPlayerPosition(attacker)
        if x then flee(animal, x, y) end
    end
    return true
end

function isAnimal(npc)
    local animal = animals[npc]
    return animal ~= nil and animal.state ~= "dead"
end

local function think(animal, list)
    local kind = animal.kind
    if animal.state == "dead" then
        if now >= animal.till and not animal.skinner then forget(animal) end
        return
    end
    local x, y, z = getPlayerPosition(animal.npc)
    if not x then return end
    local closest, distance = nearest(list, x, y)
    if animal.state == "charge" then
        local player = animal.target
        local px, py, pz
        if able(player) and (getPlayerDimension(player) or 0) == 0 then px, py, pz = getPlayerPosition(player) end
        local d = px and math.sqrt((px - x) ^ 2 + (py - y) ^ 2)
        if not d or d > 4000 or now >= animal.till then
            stopNpc(animal.npc)
            graze(animal, true)
            return
        end
        if d <= 200 and math.abs(pz - z) < 200 then
            if animal.aim then
                stopNpc(animal.npc)
                animal.aim = nil
            end
            bite(animal, player)
        elseif not animal.aim or (animal.aim[1] - px) ^ 2 + (animal.aim[2] - py) ^ 2 > 150 * 150 then
            if goTo(animal, px, py, kind.run) then animal.aim = { px, py } end
        end
        return
    end
    if closest and kind.angry and distance < kind.angry then
        charge(animal, closest.player)
        return
    end
    local fear = (kind.fear or 0) * number("fear", 0, 1000, 100) / 100
    if closest and distance < fear and animal.state ~= "flee" then
        flee(animal, closest.x, closest.y)
        return
    end
    if animal.state == "graze" and now >= animal.till then wander(animal) end
end

addEventHandler("onNpcArrive", function()
    local animal = animals[source]
    if not animal or animal.state == "dead" or animal.state == "charge" then return end
    graze(animal, animal.state == "flee")
end)

local function spawnAll()
    if not enabled() then return end
    if not centre() then return print("rp_hunting: no place for animals on the map " .. MAP .. " (the setting centre)") end
    local list, wanted, made = people(), 0, 0
    for _, key in ipairs(ORDER) do
        local count = math.floor(number(KINDS[key].setting, 0, 50, 0))
        wanted = wanted + count
        for _ = 1, count do
            if spawn(key, list, 0) then made = made + 1 end
        end
    end
    if wanted > 0 and made == 0 then
        print("rp_hunting: no animals: the server has no ground of the map " .. MAP .. " (data/terrain), or no place")
    end
end

local function clearAll()
    for player in pairs(working) do
        if isElement(player) then exports.rp_ui:endWork(player, "hunting") end
    end
    working = {}
    for npc, animal in pairs(animals) do
        if animal.object then destroyWorldObject(animal.object) end
        destroyNpc(npc)
    end
    animals, carcasses, comings = {}, {}, {}
end

setTimer(function()
    now = now + TICK
    local list = people()
    local all = {}
    for _, animal in pairs(animals) do all[#all + 1] = animal end
    for _, animal in ipairs(all) do
        if animals[animal.npc] == animal then think(animal, list) end
    end
    -- the ones that come in place of the killed, where nobody sees them come
    local still = {}
    for _, coming in ipairs(comings) do
        if now < coming[2] or not enabled() or not spawn(coming[1], list) then
            if now >= coming[2] then coming[2] = now + 60000 end   -- no place now: in a minute
            still[#still + 1] = coming
        end
    end
    comings = still
end, TICK, 0)

-- ---- skinning ----
local WHY = { full = "Nie masz już miejsca na to, co oprawiasz.", ["too-heavy"] = "Tyle nie udźwigniesz.",
    ["no-item"] = "Noża już nie masz.", ["no-uses"] = "Tym nożem się nie da." }

local function finish(player, why)
    local job = working[player]
    if not job then return end
    working[player] = nil
    if job.animal.skinner == player then job.animal.skinner = nil end
    if isElement(player) then exports.rp_ui:endWork(player, "hunting") end
    if why then tell(player, why) end
end

-- the knife skinning wears: the one in the hand first, else the most worn one that is not spoiled
local function knifeIn(stacks, held)
    local best, bestLeft
    for _, stack in ipairs(stacks) do
        local known = ITEMS[stack.item]
        if known and known.tool == "knife" and exports.rp_inventory:stackWorth(stack) > 0 then
            if stack.item == held then return stack end
            local left = stack.uses or known.wear or 0
            if not best or left < bestLeft then best, bestLeft = stack, left end
        end
    end
    return best
end

local function listed(things)
    local parts = {}
    for _, one in ipairs(things) do parts[#parts + 1] = one[2] .. " × " .. (ITEMS[one[1]].name or one[1]) end
    return table.concat(parts, ", ")
end

local function complete(player, job, stacks)
    local animal = job.animal
    local id = exports.rp_characters:getCharacterId(player)
    if not id then return finish(player) end
    local key = "rp:character:" .. id
    local operations, got = {}, {}
    if KNIFE then
        local knife = knifeIn(stacks, exports.rp_inventory:heldItem(player) or nil)
        if not knife then return finish(player, "Potrzebujesz noża.") end
        local wear = math.floor(number("skinWear", 0, 100000, 2))
        if ITEMS[knife.item].wear and wear > 0 then
            operations[#operations + 1] = { "spend", key, knife.id, wear, ITEMS[knife.item].broken }
        end
    end
    for _, one in ipairs(animal.kind.loot) do
        if ITEMS[one[1]] then
            got[#got + 1] = one
            operations[#operations + 1] = { "add", key, one[1], one[2] }
        end
    end
    local taught = exports.rp_skills:reward(id, { skill = { "hunting", SKIN_XP } })
    job.writing = true
    inventoryTransaction(operations, taught.statements, function(ok, why)
        if ok and isElement(player) then exports.rp_skills:rewarded(player, id, taught.parts) end
        if working[player] == job then finish(player) end
        if ok then
            if animals[animal.npc] == animal then forget(animal) end
        elseif not WHY[why] then
            print("cannot skin: " .. tostring(why))
        end
        if not isElement(player) then return end
        if ok then
            tell(player, #got > 0 and ("Oprawiono: " .. listed(got) .. ".") or "Oprawiono.")
        else
            tell(player, WHY[why] or "Nie udało się.")
        end
        exports.rp_inventory:changed(player)
    end)
end

addEventHandler("onPlayerInteract", function(object)
    local player = source
    local animal = carcasses[object]
    if not animal or animal.state ~= "dead" or working[player] or not able(player) then return end
    local id = exports.rp_characters:getCharacterId(player)
    if not id then return end
    if animal.skinner then return tell(player, "Ktoś już to oprawia.") end
    local x, y, z = getPlayerPosition(player)
    if not x then return end
    local job = { animal = animal, left = math.floor(number("skinSeconds", 1, 600, 6)), from = { x = x, y = y, z = z } }
    working[player] = job
    animal.skinner = player
    getContainerItems("rp:character:" .. id, function(ok, stacks)
        if working[player] ~= job or not isElement(player) then return end
        if not ok then
            print("cannot read the things for skinning: " .. tostring(stacks))
            return finish(player, "Nie udało się.")
        end
        if KNIFE and not knifeIn(stacks, exports.rp_inventory:heldItem(player) or nil) then
            return finish(player, "Potrzebujesz noża.")
        end
        if not exports.rp_ui:startWork(player, "hunting", "Oprawiasz: " .. animal.kind.name, job.left, false, false,
            "craft") then
            return finish(player, "Najpierw skończ to, co robisz.")
        end
        job.started = true
    end)
end)

-- once a second: the skinning goes on; who steps away gives it up
setTimer(function()
    local going = {}
    for player, job in pairs(working) do going[#going + 1] = { player, job } end
    for _, one in ipairs(going) do
        local player, job = one[1], one[2]
        if working[player] == job and job.started and not job.writing then
            local x, y, z = getPlayerPosition(player)
            local away = number("moveAway", 10, 100000, 150)
            if not able(player) then
                finish(player, "Praca przerwana.")
            elseif not x or (x - job.from.x) ^ 2 + (y - job.from.y) ^ 2 + (z - job.from.z) ^ 2 > away * away then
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
                            complete(player, job, stacks)
                        end)
                end
            end
        end
    end
end, 1000, 0)

addEventHandler("onPlayerWasted", function() finish(source, "Praca przerwana.") end)
addEventHandler("rp:workCancelled", function(kind)
    local job = working[source]
    if kind == "hunting" and job and not job.writing then finish(source, "Przerywasz oprawianie.") end
end)
addEventHandler("onPlayerQuit", function()
    local job = working[source]
    if job and job.animal.skinner == source then job.animal.skinner = nil end
    working[source] = nil
end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "Zwierzyna: bij ją bronią; E przy martwej — oprawianie (potrzebny nóż).")
end)

local SKINNING = { skinSeconds = true, skinWear = true, reach = true, moveAway = true, bite = true, biteMs = true,
    fear = true, respawnMinutes = true, carcassMinutes = true }
addEventHandler("onSettingChange", function(name)
    if SKINNING[name] then return end
    clearAll()
    spawnAll()
end)

addEventHandler("onResourceStop", function()
    for player in pairs(working) do
        if isElement(player) then exports.rp_ui:endWork(player, "hunting") end
    end
end)

spawnAll()
