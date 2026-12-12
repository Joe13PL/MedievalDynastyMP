-- Riding. Every character may have one horse: a figure of the server (createNpc) that everyone sees as the game's horse
-- (setNpcCreature "horse"). /kon calls it and sits on it (mountPlayer), the same again gets off (the horse stays where
-- it stands, and comes when it is called). Whoever rides is seen on it by the others and moves as before; the horse goes
-- where the rider goes, with the rider's pace, so a gallop is a sprint. A blow or an arrow hurts the horse (rp_combat
-- calls hit): at no health it throws the rider off and lies dead where it fell; it is gone after a while, and so is a horse
-- whose owner leaves.
local MOUNTED_HEALTH = 3.0   -- the game's: DT_ListOfAnimals' Horse_Male health

local horses = {}    -- player -> { npc, owner, health, dead, till }
local saved = {}     -- player -> the movement limits it had before it rode
local byNpc = {}     -- npc -> the same
local serial = 0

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
    return isElement(player) and isPlayerSpawned(player) and not isPlayerDead(player) and
        exports.rp_characters:getCharacterId(player) ~= nil
end

-- the game's horse gallops faster than a man sprints: a rider is checked by the horse's pace until it is off again
local function speedUp(player)
    local now = getPlayerMovementLimits(player)
    if not now then return end
    saved[player] = saved[player] or now
    pcall(setPlayerMovementLimits, player, { speed = math.max(now.speed, number("ridingSpeed", 100, 100000, 1300)) })
end

local function speedBack(player)
    local old = saved[player]
    saved[player] = nil
    if old and isElement(player) then
        pcall(setPlayerMovementLimits, player, { speed = old.speed, rise = old.rise, fall = old.fall, check = old.check })
    end
end

-- whoever is off its horse (the game's own key, death, a new entry ...) is checked as before
setTimer(function()
    for player in pairs(saved) do
        if not isElement(player) or not getPlayerMount(player) then speedBack(player) end
    end
end, 1000, 0)

local function forget(horse)
    if byNpc[horse.npc] == horse then byNpc[horse.npc] = nil end
    if horses[horse.owner] == horse then horses[horse.owner] = nil end
    if isElement(horse.npc) then destroyNpc(horse.npc) end
end

-- a new horse at the player's side
local function summon(player)
    local x, y, z = getPlayerPosition(player)
    if not x then return nil end
    local yaw = getPlayerRotation(player) or 0
    local rad = math.rad(yaw + 90)
    serial = serial + 1
    local npc = createNpc(("Koń %d"):format(serial), x + math.cos(rad) * 200, y + math.sin(rad) * 200, z, yaw,
        getPlayerDimension(player) or 0)
    if not npc then return nil end
    setNpcCreature(npc, "horse")
    local horse = { npc = npc, owner = player, health = MOUNTED_HEALTH * number("healthScale", 1, 1000, 50), dead = false }
    horses[player] = horse
    byNpc[npc] = horse
    return horse
end

local function dismount(player, said)
    if getPlayerMount(player) and dismountPlayer(player) and said then tell(player, said) end
end

addCommandHandler("kon", function(player)
    if not enabled() or not able(player) then return end
    if getPlayerMount(player) then return dismount(player, "Zsiadasz z konia.") end
    if isPlayerFrozen(player) then return tell(player, "Najpierw skończ to, co robisz.") end
    local horse = horses[player]
    if horse and horse.dead then return tell(player, "Twój koń nie żyje.") end
    local x, y, z = getPlayerPosition(player)
    if horse then
        local hx, hy = getPlayerPosition(horse.npc)
        if not hx then horse = nil
        elseif (hx - x) ^ 2 + (hy - y) ^ 2 > number("callRange", 100, 100000, 2500) ^ 2 then
            -- too far to come at once: it is brought to the side
            local rad = math.rad((getPlayerRotation(player) or 0) + 90)
            setNpcPosition(horse.npc, x + math.cos(rad) * 200, y + math.sin(rad) * 200, z, getPlayerRotation(player) or 0)
            tell(player, "Koń przybiega na twój gwizd.")
        end
    end
    horse = horse or summon(player)
    if not horse then return tell(player, "Nie możesz teraz przywołać konia.") end
    local hx, hy = getPlayerPosition(horse.npc)
    if (hx - x) ^ 2 + (hy - y) ^ 2 > 400 ^ 2 then return tell(player, "Koń jest za daleko.") end
    local ok, why = mountPlayer(player, horse.npc)
    if not ok then return tell(player, "Nie możesz wsiąść: " .. tostring(why)) end
    speedUp(player)
    tell(player, "Wsiadasz na konia. /kon: zsiadasz.")
end)

addCommandHandler("zsiadz", function(player) dismount(player, "Zsiadasz z konia.") end)

-- a blow or an arrow (rp_combat): true when it was a horse of these
function hit(attacker, npc, amount)
    local horse = byNpc[npc]
    amount = tonumber(amount)
    if not horse or horse.dead or not amount or amount ~= amount then return false end
    -- the rider's own blows and arrows go past the horse under him
    if getNpcRider(npc) == attacker then return false end
    horse.health = horse.health - math.max(0, amount)
    if horse.health <= 0 then
        horse.dead = true
        local rider = getNpcRider(npc)
        if rider then
            dismountPlayer(rider)
            tell(rider, "Koń pada pod tobą.")
        end
        stopNpc(npc)
        setNpcCreature(npc, "horse", true)
        tell(horse.owner, "Twój koń zginął.")
        setTimer(function() forget(horse) end, number("carcassMinutes", 1, 100000, 10) * 60000, 1)
    end
    return true
end

function horseOf(player)
    local horse = horses[player]
    return horse and horse.npc or false
end

addEventHandler("onPlayerQuit", function()
    local horse = horses[source]
    if horse then forget(horse) end
end)

addEventHandler("onResourceStop", function()
    for _, horse in pairs(horses) do
        if isElement(horse.owner) then dismountPlayer(horse.owner) end
    end
end)
