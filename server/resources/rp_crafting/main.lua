-- Crafting. The window only asks for a recipe and a number of pieces. Here is decided whether the character may make
-- it where it is, what of its things is used, and how long it takes; when the time of a piece is over, what it takes
-- goes, the tool wears and what is made arrives in one transaction, which fails whole when anything of it is not so any
-- more. Spoiled ingredients and tools do not count. A piece teaches what the game says (rp_skills), in the same
-- transaction; a recipe the game locks is made only by who has bought its scheme, which takes technology points.
local WINDOW = "ui/crafting.rml"
local MOST_OPERATIONS = 64   -- what a transaction takes

-- player -> { player, place, open, shown, category, selected, stacks, held, job, message, buying }
-- place: HAND or { name, categories, x, y, z, dimension }
-- job: { recipe, count, made, left = seconds of this piece, timer, x, y, z, dimension, range }
local crafting = {}
local workshops = {}     -- the world's object -> its place

local function number(name, least, most, otherwise)
    return math.max(least, math.min(most, math.tointeger(tonumber(get(name))) or otherwise))
end

local function able(player)
    return isElement(player) and isPlayerSpawned(player) and not isPlayerDead(player)
end

local function keyOf(player)
    local id = exports.rp_characters:getCharacterId(player)
    return id and "rp:character:" .. id or nil
end

local function nameOf(item)
    return ITEMS[item] and ITEMS[item].name or item
end

local function listed(list, times)
    local parts = {}
    for _, one in ipairs(list) do parts[#parts + 1] = one[2] * (times or 1) .. " × " .. nameOf(one[1]) end
    return table.concat(parts, ", ")
end

local function titleOf(recipe)
    local first = recipe.gives[1]
    return nameOf(first[1]) .. (first[2] > 1 and " × " .. first[2] or "")
end

-- ---- what there is ----
-- a stack with what the rest of the work asks of it, without what has spoiled
local function usableStacks(stacks)
    local out = {}
    for _, stack in ipairs(stacks) do
        if ITEMS[stack.item] and exports.rp_inventory:stackWorth(stack) > 0 then out[#out + 1] = stack end
    end
    return out
end

-- how much of an item there is: pieces, or portions of what has them
local function have(stacks, item)
    local portions, total = ITEMS[item].portions, 0
    for _, stack in ipairs(stacks) do
        if stack.item == item then
            total = total + stack.amount * (portions and (stack.uses or portions) or 1)
        end
    end
    return total
end

-- the stack with the tool the work would wear: the one in the hand first, else the most worn one. `used`: how many
-- pieces of a stack the ingredients take
local function toolFor(recipe, stacks, held, used)
    local best, bestLeft
    for _, stack in ipairs(stacks) do
        local known = ITEMS[stack.item]
        if known.tool == recipe.tool and stack.amount > (used[stack.id] or 0) then
            if stack.item == held then return stack end
            local left = stack.uses or known.wear or 0
            if not best or left < bestLeft then best, bestLeft = stack, left end
        end
    end
    return best
end

-- What making one piece does to these stacks: the operations of its transaction, or nil and why it cannot be made.
local function operationsFor(recipe, key, stacks, held)
    local operations, used = {}, {}
    for _, need in ipairs(recipe.needs) do
        local item, left = need[1], need[2]
        local known = ITEMS[item]
        if have(stacks, item) < left then return nil, "Brakuje: " .. nameOf(item) .. "." end
        local mine = {}
        for _, stack in ipairs(stacks) do
            if stack.item == item then mine[#mine + 1] = stack end
        end
        if known.portions then
            -- what is begun is finished first
            table.sort(mine, function(a, b)
                local one, other = a.uses or known.portions, b.uses or known.portions
                if one ~= other then return one < other end
                return a.id < b.id
            end)
        else
            -- the oldest goes first: it would be the first to spoil
            table.sort(mine, function(a, b)
                local one, other = a.stamp or 0, b.stamp or 0
                if one ~= other then return one < other end
                return a.id < b.id
            end)
        end
        for _, stack in ipairs(mine) do
            if left == 0 then break end
            if known.portions then
                local each = stack.uses or known.portions
                for _ = 1, stack.amount do
                    if left == 0 or #operations >= MOST_OPERATIONS then break end
                    local some = math.min(left, each)
                    operations[#operations + 1] = { "spend", key, stack.id, some,
                        known.exhausted and { { known.exhausted, 1 } } or nil }
                    left = left - some
                    if some == each then used[stack.id] = (used[stack.id] or 0) + 1 end
                end
            else
                local some = math.min(left, stack.amount)
                operations[#operations + 1] = { "take", key, stack.id, some }
                used[stack.id] = (used[stack.id] or 0) + some
                left = left - some
            end
        end
        if left > 0 then return nil, "Te rzeczy są w zbyt wielu kawałkach." end
    end
    if recipe.tool then
        local tool = toolFor(recipe, stacks, held, used)
        if not tool then return nil, "Potrzebne narzędzie: " .. (TOOL_NAMES[recipe.tool] or recipe.tool) .. "." end
        local known = ITEMS[tool.item]
        if known.wear and recipe.toolCost > 0 then
            operations[#operations + 1] = { "spend", key, tool.id, recipe.toolCost, known.broken }
        end
    end
    for _, gives in ipairs(recipe.gives) do operations[#operations + 1] = { "add", key, gives[1], gives[2] } end
    if #operations > MOST_OPERATIONS then return nil, "Te rzeczy są w zbyt wielu kawałkach." end
    return operations
end

-- ---- what is locked ----
local function locks()
    local value = tostring(get("locks"))
    return value ~= "false" and value ~= "0"
end

-- what keeps the player from the recipe: its lock with the points the player has, or nil
local function lockOf(player, recipe)
    local lock = recipe.locked
    if not lock or not locks() or exports.rp_skills:hasScheme(player, recipe.id) then return nil end
    return { technology = lock.technology, points = lock.points, price = lock.price,
        have = lock.technology and (exports.rp_skills:technology(player, lock.technology) or 0) or 0 }
end

local function enough(lock)
    return not lock.technology or lock.have >= lock.points
end

local function lockText(lock)
    local text = "Zablokowane."
    if lock.technology and lock.points > 0 then
        text = text .. " Technologia " .. exports.rp_skills:technologyName(lock.technology) .. ": " .. lock.have ..
            " z " .. lock.points .. " punktów."
    end
    return text .. " Schemat: " .. lock.price .. " monet."
end

-- ---- the window ----
-- the categories of a place that have recipes here
local function categoriesOf(place)
    local out = {}
    for _, id in ipairs(place.categories) do
        if CATEGORIES[id] then out[#out + 1] = CATEGORIES[id] end
    end
    return out
end

local function progressText(job)
    if not job then return "" end
    return "Wytwarzasz: " .. titleOf(job.recipe) .. " — sztuka " .. (job.made + 1) .. " z " .. job.count ..
        ", jeszcze " .. job.left .. " s."
end

local function detail(state)
    local recipe = state.selected and RECIPES[state.selected]
    local out = { selected = recipe and recipe.id or "", selectedName = "", gives = "", needs = {}, tool = "",
        toolMissing = false, time = 0, missing = "", locked = false, lock = "", canBuy = false }
    if not recipe then return out end
    out.selectedName, out.gives, out.time = titleOf(recipe), listed(recipe.gives), recipe.time
    for _, need in ipairs(recipe.needs) do
        local count = have(state.stacks, need[1])
        out.needs[#out.needs + 1] = { name = nameOf(need[1]), need = need[2], have = count, enough = count >= need[2],
            portions = ITEMS[need[1]].portions ~= nil }
    end
    if recipe.tool then
        out.tool = TOOL_NAMES[recipe.tool] or recipe.tool
        if recipe.toolCost > 0 then out.tool = out.tool .. " (zużycie " .. recipe.toolCost .. ")" end
        out.toolMissing = toolFor(recipe, state.stacks, state.held, {}) == nil
    end
    local operations, why = operationsFor(recipe, "", state.stacks, state.held)
    out.missing = operations and "" or why
    local lock = lockOf(state.player, recipe)
    if lock then
        out.locked, out.lock, out.canBuy, out.missing = true, lockText(lock), enough(lock), ""
    end
    return out
end

local function windowData(state)
    local categories, current = {}, nil
    for _, category in ipairs(categoriesOf(state.place)) do
        categories[#categories + 1] = { id = category.id, name = category.name }
        if category.id == state.category then current = category end
    end
    if not current then
        current = categories[1] and CATEGORIES[categories[1].id]
        state.category = current and current.id or nil
    end
    local rows = {}
    for _, id in ipairs(current and current.recipes or {}) do
        local recipe = RECIPES[id]
        local locked = lockOf(state.player, recipe) ~= nil
        rows[#rows + 1] = { id = id, name = titleOf(recipe), locked = locked,
            ready = not locked and operationsFor(recipe, "", state.stacks, state.held) ~= nil }
    end
    local data = detail(state)
    data.title, data.categories, data.category, data.recipes = state.place.name, categories, state.category or "", rows
    data.working, data.progress = state.job ~= nil, progressText(state.job)
    data.message = state.message or ""
    data.nothing = next(RECIPES) == nil and "Ten serwer nie ma receptur z gry." or "Nic tu nie można wytworzyć."
    return data
end

local function say(player, state, message)
    state.message = message
    if state.shown then setUIData(player, WINDOW, { message = message }) end
end

-- the character's things as they are now, into the window (which is shown with them the first time)
local function refresh(player, state)
    local key = keyOf(player)
    if not key or not state.open then return end
    getContainerItems(key, function(ok, stacks)
        if crafting[player] ~= state or not state.open or not isElement(player) then return end
        if not ok then return print("cannot read the things for crafting: " .. stacks) end
        state.stacks = usableStacks(stacks)
        state.held = exports.rp_inventory:heldItem(player) or nil
        local data = windowData(state)
        if state.shown then
            setUIData(player, WINDOW, data)
        else
            state.shown = true
            showUI(player, WINDOW, { data = data })
        end
    end)
end

-- ---- the work ----
local function stop(player, state, why)
    local job = state.job
    if not job then return end
    state.job = nil
    if job.timer then killTimer(job.timer) end
    if not isElement(player) then return end
    if job.activity and getPlayerActivity(player) == job.activity then setPlayerActivity(player, false) end
    if why then
        say(player, state, why)
        if not state.open then exports.rp_chat:notice(player, why) end
    end
    if state.shown then setUIData(player, WINDOW, { working = false, progress = "" }) end
end

-- whether the character is where the work is done
local function there(player, spot)
    local x, y, z = getPlayerPosition(player)
    if not x or getPlayerDimension(player) ~= spot.dimension then return false end
    return (x - spot.x) ^ 2 + (y - spot.y) ^ 2 + (z - spot.z) ^ 2 <= spot.range * spot.range
end

local WHY = { full = "Nie masz miejsca na to, co powstaje.", ["too-heavy"] = "Tego, co powstaje, nie udźwigniesz.",
    ["no-item"] = "Brakuje składników.", ["not-enough"] = "Brakuje składników." }

local finishPiece

-- the character's things as the work looks at them: without what has spoiled
local function things(player, state, job, then_)
    getContainerItems(keyOf(player), function(ok, stacks)
        if crafting[player] ~= state or state.job ~= job or not isElement(player) then return end
        if not ok then
            print("cannot read the things for crafting: " .. stacks)
            return stop(player, state, "Nie udało się.")
        end
        then_(usableStacks(stacks), exports.rp_inventory:heldItem(player) or nil)
    end)
end

-- what the others see a character at work doing (setPlayerActivity), by the kind of the workshop; else its hands work
local ACTIVITIES = { anvil = "anvil", forge = "forge", campfire = "campfire", cauldron = "cook", stove = "stove",
    quern = "quern", millstone = "quern", threshing = "thresh", spinning = "spin", loom = "loom", tailoring = "tailor",
    carpenter = "carpenter", woodworking = "wicker", pottery = "pottery", herbalist = "herbs", brewing = "brew",
    wine = "brew", juice = "brew", well = "well" }

local function startPiece(player, state, job)
    job.activity = state.place ~= HAND and state.place.activity or "craft"
    if getPlayerActivity(player) ~= job.activity then setPlayerActivity(player, job.activity) end
    job.left = job.recipe.time
    job.timer = setTimer(function()
        job.timer = nil
        finishPiece(player, state, job)
    end, job.recipe.time * 1000, 1)
    if state.shown then setUIData(player, WINDOW, { working = true, progress = progressText(job) }) end
end

-- the time of a piece is over: now it is looked at what is there, and the piece is made in one transaction
function finishPiece(player, state, job)
    if crafting[player] ~= state or state.job ~= job then return end
    if not able(player) or not there(player, job) then return stop(player, state, "Za daleko: praca przerwana.") end
    things(player, state, job, function(stacks, held)
        local operations, why = operationsFor(job.recipe, keyOf(player), stacks, held)
        if not operations then return stop(player, state, why) end
        local character = exports.rp_characters:getCharacterId(player)
        local taught = exports.rp_skills:reward(character, job.recipe.reward)
        inventoryTransaction(operations, taught.statements, function(done, result)
            if not done and not WHY[result] then print("cannot make " .. job.recipe.id .. ": " .. result) end
            if not isElement(player) then return end
            -- what the transaction did stays done, whatever happened while it was on its way
            if done then
                exports.rp_inventory:changed(player)
                exports.rp_skills:rewarded(player, character, taught.parts)
            end
            if crafting[player] ~= state then return end
            if done then job.made = job.made + 1 end
            if state.job == job then
                if not done then
                    stop(player, state, WHY[result] or "Nie udało się.")
                elseif job.made >= job.count then
                    stop(player, state, "Gotowe: " .. listed(job.recipe.gives, job.made) .. ".")
                else
                    -- the next piece's time begins only when there is all it takes
                    things(player, state, job, function(left, holding)
                        local possible, lacking = operationsFor(job.recipe, "", left, holding)
                        if not possible then return stop(player, state, lacking) end
                        startPiece(player, state, job)
                    end)
                end
            end
            refresh(player, state)
        end)
    end)
end

local function inPlace(state, id)
    for _, category in ipairs(categoriesOf(state.place)) do
        for _, recipe in ipairs(category.recipes) do
            if recipe == id then return true end
        end
    end
    return false
end

local function craft(player, state, id, typed)
    local recipe = RECIPES[id]
    if state.job or not recipe or not inPlace(state, id) or not able(player) then return end
    if lockOf(player, recipe) then return say(player, state, "Najpierw kup schemat.") end
    local most = number("maxBatch", 1, 1000, 20)
    local count = math.tointeger(tonumber(typed))
    if not count or count < 1 or count > most then return say(player, state, "Podaj liczbę od 1 do " .. most .. ".") end
    local job = { recipe = recipe, count = count, made = 0 }
    if state.place == HAND then
        local x, y, z = getPlayerPosition(player)
        if not x then return say(player, state, "Jeszcze chwila: serwer nie wie, gdzie stoisz.") end
        job.x, job.y, job.z, job.dimension = x, y, z, getPlayerDimension(player)
        job.range = number("handRange", 50, 100000, 300)
    else
        job.x, job.y, job.z, job.dimension = state.place.x, state.place.y, state.place.z, state.place.dimension
        job.range = state.place.range or number("workshopRange", 50, 100000, 400)
        if not there(player, job) then return say(player, state, "Za daleko od warsztatu.") end
    end
    -- the work begins only with all that a piece takes at hand; it is looked at again when it is done
    local operations, why = operationsFor(recipe, "", state.stacks, state.held)
    if not operations then return say(player, state, why) end
    state.job = job
    say(player, state, "")
    startPiece(player, state, job)
end

-- ---- buying a scheme ----
-- the coins go and the scheme is written down in one transaction; the books learn that the coins are gone
local function buy(player, state, id)
    local recipe = RECIPES[id]
    if state.buying or not recipe or not inPlace(state, id) or not able(player) then return end
    local lock = lockOf(player, recipe)
    if not lock then return end
    if not enough(lock) then return say(player, state, "Za mało punktów technologii.") end
    if state.place ~= HAND then
        local spot = { x = state.place.x, y = state.place.y, z = state.place.z, dimension = state.place.dimension,
            range = state.place.range or number("workshopRange", 50, 100000, 400) }
        if not there(player, spot) then return say(player, state, "Za daleko od warsztatu.") end
    end
    local character = exports.rp_characters:getCharacterId(player)
    local record = exports.rp_skills:schemeStatement(character, id)
    local function done(ok, why)
        state.buying = false
        if not isElement(player) then return end
        if ok then
            exports.rp_skills:schemeBought(player, character, id)
            exports.rp_inventory:changed(player)
        elseif why ~= "not-enough" and why ~= "no-item" then
            print("cannot buy the scheme of " .. id .. ": " .. tostring(why))
        end
        if crafting[player] ~= state then return end
        say(player, state, ok and "Schemat kupiony: " .. titleOf(recipe) .. "." or
            (why == "not-enough" or why == "no-item") and "Nie stać cię na ten schemat." or "Nie udało się.")
        refresh(player, state)
    end
    state.buying = true
    if lock.price <= 0 then return dbQuery(record[1], record[2], done) end
    inventoryTransaction({ { "remove", keyOf(player), "coin", lock.price } },
        { record, exports.rp_inventory:ledgerStatement("scheme", -lock.price, character, id) }, done)
end

-- ---- opening and closing ----
-- why: what is said of work that goes on, which ends with the window
local function close(player, state, why)
    if state.shown then hideUI(player, WINDOW) end
    state.open, state.shown, state.selected = false, false, nil
    stop(player, state, why or "Przerywasz pracę.")   -- the window gone, it is said in the chat
    state.message = nil
end

local function open(player, place)
    if not able(player) or not keyOf(player) then return end
    local state = crafting[player]
    if not state then
        state = { stacks = {}, player = player }
        crafting[player] = state
    end
    if state.open then return end
    state.open, state.place, state.category, state.selected, state.message = true, place, nil, nil, nil
    refresh(player, state)
end

addEventHandler("onPlayerInteract", function(object)
    if workshops[object] then open(source, workshops[object]) end
end)

-- for the rest of the gamemode: a workshop of that kind (recipes.lua, WORKSHOPS) at that place, as a piece of
-- furniture or a building there; range: how far from there its work goes on (else the setting); false: no such kind
function openAt(player, kind, x, y, z, range)
    local known = WORKSHOPS[kind]
    x, y, z, range = tonumber(x), tonumber(y), tonumber(z), tonumber(range)
    if not known or not x or not y or not z then return false end
    open(player, { name = known.name, categories = known.categories, activity = ACTIVITIES[kind], x = x, y = y, z = z,
        dimension = 0,
        range = range and math.max(50, math.min(100000, math.floor(range))) or nil })
    return true
end

-- the fewest workshops that make the recipes of the list which any workshop makes and no hands do: { { id, name } },
-- the one that makes the most of them first. Of two that make as many, the one with fewer kinds of work
function workshopsFor(list)
    local left, count = {}, 0
    local byHand = {}
    for _, id in ipairs(HAND.categories) do
        for _, recipe in ipairs(CATEGORIES[id] and CATEGORIES[id].recipes or {}) do byHand[recipe] = true end
    end
    for _, recipe in ipairs(type(list) == "table" and list or {}) do
        if type(recipe) == "string" and RECIPES[recipe] and not byHand[recipe] and not left[recipe] then
            left[recipe] = true
            count = count + 1
        end
    end
    local kinds = {}
    for kind in pairs(WORKSHOPS) do kinds[#kinds + 1] = kind end
    table.sort(kinds)
    local out = {}
    while count > 0 do
        local best, bestMade
        for _, kind in ipairs(kinds) do
            local made = {}
            for _, id in ipairs(WORKSHOPS[kind].categories) do
                for _, recipe in ipairs(CATEGORIES[id] and CATEGORIES[id].recipes or {}) do
                    if left[recipe] then made[#made + 1] = recipe end
                end
            end
            if #made > 0 and (not best or #made > #bestMade or
                    (#made == #bestMade and #WORKSHOPS[kind].categories < #WORKSHOPS[best].categories)) then
                best, bestMade = kind, made
            end
        end
        if not best then break end   -- what is left no workshop makes
        out[#out + 1] = { id = best, name = WORKSHOPS[best].name }
        for _, recipe in ipairs(bestMade) do
            if left[recipe] then
                left[recipe] = nil
                count = count - 1
            end
        end
    end
    return out
end

-- the workshop at that place is gone: whoever works there stops
function closeAt(x, y, z)
    local there = {}
    for player, state in pairs(crafting) do
        local place = state.place
        if state.open and place ~= HAND and place.x == x and place.y == y and place.z == z then
            there[#there + 1] = { player, state }
        end
    end
    for _, one in ipairs(there) do
        local working = one[2].job ~= nil
        close(one[1], one[2], "Warsztat został zabrany.")
        -- said with work that goes on; without, the window would go and nothing would say why
        if not working and isElement(one[1]) then exports.rp_chat:notice(one[1], "Warsztat został zabrany.") end
    end
end

local function byHand(player)
    open(player, HAND)
end

addEventHandler("onPlayerUIEvent", function(file, action, values)
    local state = crafting[source]
    if file ~= WINDOW or not state or not state.open then return end
    if action == "close" then return close(source, state) end
    if action == "stop" then return stop(source, state, "Przerywasz pracę.") end
    local category = action:match("^category_([%w_]+)$")
    if category then
        for _, one in ipairs(categoriesOf(state.place)) do
            if one.id == category and state.category ~= category then
                state.category, state.selected, state.message = category, nil, nil
                local data = windowData(state)
                return setUIData(source, WINDOW, data)
            end
        end
        return
    end
    local id = action:match("^select_([a-z0-9_.%-]+)$")
    if id then
        if RECIPES[id] and inPlace(state, id) then
            state.selected = id
            if not state.job then state.message = nil end
            local data = detail(state)
            data.message = state.message or ""
            setUIData(source, WINDOW, data)
        end
        return
    end
    id = action:match("^craft_([a-z0-9_.%-]+)$")
    if id then return craft(source, state, id, values.amount) end
    id = action:match("^buy_([a-z0-9_.%-]+)$")
    if id then return buy(source, state, id) end
end)

-- once a second: the time left, as the window shows it
setTimer(function()
    for player, state in pairs(crafting) do
        local job = state.job
        if job then
            if not able(player) then
                stop(player, state, "Praca przerwana.")
            else
                job.left = math.max(1, job.left - 1)
                if state.shown then setUIData(player, WINDOW, { progress = progressText(job) }) end
            end
        end
    end
end, 1000, 0)

-- ---- the way in and out ----
local bound = {}

local function start(player)
    if bound[player] or not exports.rp_characters:getCharacterId(player) then return end
    bound[player] = true
    bindKey(player, "c", "down", byHand)
end

addEventHandler("rp:characterEntered", function()
    local state = crafting[source]
    if state then
        close(source, state)
        crafting[source] = nil
    end
    start(source)
    exports.rp_chat:notice(source, "C otwiera rzemiosło pod ręką.")
end)

-- after a restart of this resource: those already in the world
addEventHandler("onPlayerReady", function() start(source) end)

addEventHandler("onPlayerWasted", function()
    local state = crafting[source]
    if not state then return end
    if state.open then return close(source, state, "Praca przerwana.") end
    stop(source, state, "Praca przerwana.")
end)

addEventHandler("onPlayerQuit", function()
    local state = crafting[source]
    if state and state.job and state.job.timer then killTimer(state.job.timer) end
    crafting[source], bound[source] = nil, nil
end)

-- what the others saw the workers doing goes with this resource
addEventHandler("onResourceStop", function()
    for player, state in pairs(crafting) do
        local job = state.job
        if job and job.activity and isElement(player) and getPlayerActivity(player) == job.activity then
            setPlayerActivity(player, false)
        end
    end
end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "C — rzemiosło pod ręką; w warsztacie klawisz E.")
end)

-- ---- the workshops of the server's map ----
local function placeWorkshops()
    local map = getServerMap()
    local text = tostring(get("workshops" .. map:sub(1, 1):upper() .. map:sub(2)) or "")
    for part in text:gmatch("[^;]+") do
        local kind, x, y, z = part:match("^%s*(%S+)%s+(%S+)%s+(%S+)%s+(%S+)%s*$")
        x, y, z = tonumber(x), tonumber(y), tonumber(z)
        local known = kind and WORKSHOPS[kind]
        if known and x and y and z then
            local object = createWorldObject(x, y, z,
                { label = known.name, prompt = "Pracuj: " .. known.name, showRange = 3000 })
            if object then
                workshops[object] = { name = known.name, categories = known.categories, activity = ACTIVITIES[kind],
                    x = x, y = y, z = z, dimension = 0 }
            end
        elseif part:match("%S") then
            print("a workshop that is not understood: '" .. part:match("^%s*(.-)%s*$") .. "'")
        end
    end
end

placeWorkshops()
