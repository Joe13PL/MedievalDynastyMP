-- Fighting with what is in the hand. The server finds whom a swing reaches (setPlayerWeapon, onPlayerSwing): in front of
-- the attacker within the weapon's arc and reach, where the attacker saw them, nearest first. What it takes is decided
-- here, with the game's numbers (rp_inventory's catalog): the weapon's damage and kind of blow (DT_WeaponDamage), the
-- share the next one hit takes, what each piece worn keeps off of that kind (DT_Armors), and the block of the weapon of
-- the one hit when it holds it up facing the blow (BlockDamageReduction). How the game adds these up is not known: the
-- scale, how much of the body each place covers and how fast a weapon swings are the gamemode's rules, with settings.
-- A blow has a direction (right, left, overhead, thrust: where the mouse went while it was wound up); a block keeps off
-- only a blow from the side it is held on (the server judges that: hit.blocked). An overhead blow and a thrust take a
-- little more; a blow taken without a block breaks the wind-up or the blow of the one hit.
-- A bow (a tool "bow") is drawn the same way and shoots an arrow of the quiver: the server flies the arrow and says what
-- it hit (onPlayerSwing, ranged); how much it takes follows how far the bow was drawn and the arrow. A rider's blow takes
-- more the faster the horse goes.

-- how much of a blow each place of the body takes; a helmet and a hood cover the same head: the better one counts
local COVER = { chest = 0.45, legs = 0.25, feet = 0.10, gloves = 0.05 }
local HEAD = 0.15

local items = {}   -- name -> what rp_inventory says of it
local quiver = {}  -- player -> how many arrows it has, and of what kind first (rp_inventory tells)
local ARROWS = { ironarrow = 1.4, bronzearrow = 1.25, copperarrow = 1.15 }   -- what an arrow takes more than a stone one

local function number(name, default, low, high)
    local value = tonumber(get(name))
    return value and value >= low and value <= high and value or default
end

local function enabled()
    local on = tostring(get("enabled"))   -- a setting comes as a boolean when it reads as one
    return on ~= "false" and on ~= "0"
end

-- what the character fights with now: the weapon in its hand, or nothing
local function arm(player, item)
    if not isElement(player) then return end
    local known = item and items[item]
    local weapon = known and known.weapon
    if not weapon or not enabled() then
        setPlayerWeapon(player, false)
        return
    end
    if known.tool == "bow" then
        -- with an empty quiver the bow is not drawn (nil, not counted yet: it is, and onPlayerShoot looks again)
        setPlayerWeapon(player, { arrows = quiver[player] and quiver[player].count, ranged = number("arrowSpeed", 4500, 500, 12000), draw = math.floor(number("drawMs", 1200, 100, 10000)),
            windup = math.floor(number("drawMinMs", 350, 0, 1000)), cooldown = math.floor(number("shotMs", 1200, 200, 10000)) })
        return
    end
    setPlayerWeapon(player, { reach = weapon.reach, angle = weapon.angle,
        cooldown = math.floor(number("swingMs", 900, 200, 10000)), targets = math.floor(number("targets", 3, 1, 8)),
        windup = math.floor(number("windupMs", 350, 0, 3000)), strike = math.floor(number("strikeMs", 250, 0, 1000)) })
end

-- what the character's clothes and armour keep off a blow of this kind, 0..1
local function resistance(player, kind)
    local worn = exports.rp_inventory:wornItems(player)
    if not worn then return 0 end
    local function of(item)
        local armour = item and items[item] and items[item].armour
        return armour and armour[kind] or 0
    end
    local kept = HEAD * math.max(of(worn.head), of(worn.hood))
    for place, share in pairs(COVER) do kept = kept + share * of(worn[place]) end
    return math.min(1, kept)
end

-- what the weapon the one hit holds up takes off the blow, 0..1
local function block(player)
    local item = exports.rp_inventory:heldItem(player)
    local weapon = item and items[item] and items[item].weapon
    return weapon and weapon.block or 0
end

local function nameOf(player)
    return exports.rp_characters:getCharacterName(player) or getPlayerName(player)
end

local function hurt(attacker, victim, amount, blocked)
    local health = getPlayerStat(victim, "health")
    if not health then return end
    local left = math.max(0, health - amount)
    setPlayerStat(victim, "health", left)
    showPlayerHurt(victim, blocked, amount)
    print(("%s hit %s: %.1f%s, health %.1f left"):format(nameOf(attacker), nameOf(victim), amount,
        blocked and " (blocked)" or "", left))
    if left <= 0 then killPlayer(victim, "zabity przez: " .. nameOf(attacker)) end
end

-- what a blow of this direction takes, times a side blow
local function scaleOf(blow)
    if blow == "overhead" then return number("overhead", 1.2, 0, 10) end
    if blow == "thrust" then return number("thrust", 1.1, 0, 10) end
    return 1
end

-- an animal that is no hunted one but a horse (rp_riding), when that runs
local function hitAnimal(attacker, victim, amount)
    local ok, animal = pcall(function() return exports.rp_hunting:hit(attacker, victim, amount) end)
    if ok and animal then return true end
    ok, animal = pcall(function() return exports.rp_riding:hit(attacker, victim, amount) end)
    return ok and animal and true or false
end

-- the speed of a horse's gallop, cm/s: what a rider's blow takes more at it is the setting rideBonus
local GALLOP = 700

addEventHandler("onPlayerSwing", function(hits, blow, heldMs, ranged, power, speed)
    local attacker = source
    local item = exports.rp_inventory:heldItem(attacker)
    local weapon = item and items[item] and items[item].weapon
    if not weapon or not enabled() or not exports.rp_characters:getCharacterId(attacker) then return end
    if ranged then
        -- an arrow: what the bow does, as far as it was drawn, as fast as it went, and what kind of arrow it was
        local arrow = ARROWS[quiver[attacker] and quiver[attacker].shot or ""] or 1
        local base = weapon.damage * number("arrowDamage", 150, 0, 1000) * (power or 1) * arrow
        for _, hit in ipairs(hits) do
            local victim = hit.player
            if isElement(victim) and isNpc(victim) then
                hitAnimal(attacker, victim, base)
            elseif isElement(victim) and not isPlayerDead(victim) and exports.rp_characters:getCharacterId(victim) then
                local amount = base * (1 - resistance(victim, "piercing"))
                if hit.blocked then amount = amount * (1 - number("arrowBlock", 0.5, 0, 1)) end
                hurt(attacker, victim, amount, hit.blocked)
                if not hit.blocked and isElement(victim) then stopPlayerSwing(victim) end
            end
        end
        return
    end
    local share, struck = scaleOf(blow), false
    -- From the saddle the blow is harder the faster the two go past or at each other: a horse galloping at one who
    -- stands hits hardest, one riding alongside at the same pace not at all.
    local rider = getPlayerMount(attacker) and true
    local ax, ay = 0, 0
    if rider then ax, ay = getPlayerVelocity(attacker) end
    local function bySpeed(victim)
        if not rider or not isElement(victim) then return 1 end
        local vx, vy = getPlayerVelocity(victim)
        local closing = math.sqrt(((ax or 0) - (vx or 0)) ^ 2 + ((ay or 0) - (vy or 0)) ^ 2)
        return 1 + number("rideBonus", 0.5, 0, 10) * math.min(1.5, closing / GALLOP)
    end
    for _, hit in ipairs(hits) do
        local victim = hit.player
        if isElement(victim) and isNpc(victim) then
            -- an animal of rp_hunting (when it runs), or a horse: no armour, no block
            local amount = weapon.damage * number("damage", 40, 0, 1000) * share * bySpeed(victim)
            if hitAnimal(attacker, victim, amount) then
                share = share * weapon.next
                struck = true
            end
        elseif isElement(victim) and not isPlayerDead(victim) and exports.rp_characters:getCharacterId(victim) then
            local amount = weapon.damage * number("damage", 40, 0, 1000) * share * bySpeed(victim) * (1 - resistance(victim, weapon.kind))
            if hit.blocked then amount = amount * (1 - block(victim)) end
            hurt(attacker, victim, amount, hit.blocked)
            if not hit.blocked and isElement(victim) then stopPlayerSwing(victim) end
            share = share * weapon.next
            struck = true
        end
    end
    local wear = math.floor(number("weaponWear", 1, 0, 1000))
    if struck and wear > 0 then exports.rp_inventory:wearHeld(attacker, wear) end
end)

addEventHandler("rp:hand", function(item) arm(source, item) end)

-- the quiver: how many arrows, and of what kind the next one is
addEventHandler("rp:arrows", function(count, kind)
    quiver[source] = { count = count, kind = kind }
    arm(source, exports.rp_inventory:heldItem(source))
end)

-- a bow is let go: an arrow of the quiver goes with it, or nothing does
addEventHandler("onPlayerShoot", function(power)
    local bag = quiver[source]
    if not bag or bag.count <= 0 then
        cancelEvent()
        exports.rp_chat:notice(source, "Nie masz strzał.")
        return
    end
    if (power or 0) <= 0 then return cancelEvent() end   -- only asked why nothing is drawn
    bag.count = bag.count - 1
    bag.shot = bag.kind
    print(("%s shoots (draw %.2f), %d arrows left"):format(getPlayerName(source), power or 0, bag.count))
    exports.rp_inventory:spendArrow(source)
    if bag.count <= 0 then arm(source, exports.rp_inventory:heldItem(source)) end
end)

addEventHandler("onPlayerQuit", function() quiver[source] = nil end)

addEventHandler("onResourceStart", function()
    items = exports.rp_inventory:describeItems()
    for _, player in ipairs(getPlayers()) do arm(player, exports.rp_inventory:heldItem(player)) end
end)

addEventHandler("onSettingChange", function()
    for _, player in ipairs(getPlayers()) do arm(player, exports.rp_inventory:heldItem(player)) end
end)
