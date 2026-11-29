-- Skills and technology. Others ask for the statements of a work's reward, put them into the transaction that makes
-- what the work makes, and say afterwards that it was done: then it is shown. What is kept: for every character, the
-- experience of its skills and its technology points (in hundredths) and the schemes it has bought.
local WINDOW = "ui/skills.rml"
local SKILLS = { "extraction", "hunting", "farming", "diplomacy", "survival", "crafting" }
local TECHNOLOGIES = { "building", "survival", "farming", "crafting" }
local TECHNOLOGY_NAMES = { building = "Budownictwo", survival = "Przetrwanie", farming = "Rolnictwo",
    crafting = "Produkcja" }
-- the gamemode's own, where the game's table is not there
local OWN_NAMES = { extraction = "Wydobycie", hunting = "Łowiectwo", farming = "Rolnictwo", diplomacy = "Dyplomacja",
    survival = "Przetrwanie", crafting = "Produkcja" }
local OWN_NEEDED = { 100, 200, 300, 400, 500, 600, 700, 800, 900, 1000 }
local FILE = "skills.json"

local skills = {}     -- id -> { name, needed = { experience for level 1, then for level 2, ... } }
local progress = {}   -- player -> { id, ready, again, open, skill = {}, technology = {}, scheme = {} }

dbMigrate({
    "CREATE TABLE rp_progress(`character` INTEGER NOT NULL, kind VARCHAR(16) NOT NULL, name VARCHAR(64) NOT NULL, " ..
        "amount INTEGER NOT NULL, PRIMARY KEY(`character`, kind, name))",
})

-- ---- the skills ----
for _, id in ipairs(SKILLS) do skills[id] = { name = OWN_NAMES[id], needed = OWN_NEEDED } end

local function readSkills()
    if not fileExists(FILE) then return end
    local text, why = fileRead(FILE)
    local data = text and fromJSON(text)
    if type(data) ~= "table" or data.format ~= 1 or type(data.skills) ~= "table" then
        return print("the skills in " .. FILE .. " cannot be read: " .. tostring(why or "not skills"))
    end
    local count = 0
    for _, entry in ipairs(data.skills) do
        local own = type(entry) == "table" and skills[entry.id]
        if own then
            local needed = {}
            for i, value in ipairs(type(entry.needed) == "table" and entry.needed or {}) do
                local amount = tonumber(value)
                if i > 100 or not amount or not (amount >= 1 and amount <= 1000000) then break end
                needed[i] = amount
            end
            if #needed > 0 then
                skills[entry.id] = { name = type(entry.name) == "string" and entry.name ~= "" and entry.name or own.name,
                    needed = needed }
                count = count + 1
            end
        end
    end
    print("the game's skills: " .. count)
end

-- -> the level reached with this much experience, the experience gone into the next one, and what the next one takes
-- (nil at the last level)
local function levelOf(skill, experience)
    local level, left = 0, experience
    local needed = skills[skill].needed
    while needed[level + 1] and left >= needed[level + 1] do
        left = left - needed[level + 1]
        level = level + 1
    end
    return level, left, needed[level + 1]
end

-- ---- the window ----
-- a number of hundredths as it is shown: "12", "12,5"
local function shown(hundredths)
    local whole, rest = hundredths // 100, hundredths % 100
    if rest == 0 then return tostring(whole) end
    if rest % 10 == 0 then return whole .. "," .. rest // 10 end
    return whole .. "," .. string.format("%02d", rest)
end

local function windowData(state)
    local list = {}
    for _, id in ipairs(SKILLS) do
        local level, left, next_ = levelOf(id, (state.skill[id] or 0) / 100)
        list[#list + 1] = { name = skills[id].name, level = level,
            text = next_ and shown(math.floor(left * 100 + 0.5)) .. " / " .. math.floor(next_) or "najwyższy",
            part = next_ and math.max(0, math.min(1, left / next_)) or 1 }
    end
    local technologies = {}
    for _, id in ipairs(TECHNOLOGIES) do
        technologies[#technologies + 1] = { name = TECHNOLOGY_NAMES[id], points = shown(state.technology[id] or 0) }
    end
    local schemes = 0
    for _ in pairs(state.scheme) do schemes = schemes + 1 end
    return { skills = list, technologies = technologies, schemes = schemes }
end

local function refresh(player, state)
    if state.open then setUIData(player, WINDOW, windowData(state)) end
end

local function close(player, state)
    if not state.open then return end
    state.open = false
    hideUI(player, WINDOW)
end

local function toggle(player)
    local state = progress[player]
    if not state or not state.ready then return end
    if state.open then return close(player, state) end
    state.open = true
    showUI(player, WINDOW, { data = windowData(state) })
end

-- ---- reading what a character has ----
local function read(player, state)
    dbQuery("SELECT kind, name, amount FROM rp_progress WHERE `character` = ?", { state.id }, function(ok, rows)
        if progress[player] ~= state then return end
        if not ok then return print("cannot read the skills: " .. rows) end
        if state.again then
            -- something was rewarded while this was on its way: it may not be in it
            state.again = false
            return read(player, state)
        end
        state.skill, state.technology, state.scheme = {}, {}, {}
        for _, row in ipairs(rows) do
            if row.kind == "skill" or row.kind == "technology" then
                state[row.kind][row.name] = row.amount
            elseif row.kind == "scheme" then
                state.scheme[row.name] = true
            end
        end
        state.ready = true
        refresh(player, state)
    end)
end

local bound = {}

local function start(player)
    local id = exports.rp_characters:getCharacterId(player)
    if not id then return end
    local state = progress[player]
    if state then close(player, state) end
    state = { id = id, skill = {}, technology = {}, scheme = {} }
    progress[player] = state
    if not bound[player] then
        bound[player] = true
        bindKey(player, "k", "down", toggle)
    end
    read(player, state)
end

-- ---- for the rest of the gamemode ----
local function rate()
    local value = tonumber(get("rate")) or 1
    if value ~= value then return 1 end
    return math.max(0, math.min(1000, value))
end

-- What a work gives a character: reward = { skill = { skill, experience }, technology = { { kind, points }, ... } }
-- -> { statements = to put into the work's transaction, parts = to give rewarded() once it is done }
function reward(character, what)
    local statements, parts = {}, {}
    local function part(kind, name, value)
        local amount = math.floor((tonumber(value) or 0) * rate() * 100 + 0.5)
        if amount <= 0 or amount > 100000000 then return end
        parts[#parts + 1] = { kind, name, amount }
        statements[#statements + 1] = { "INSERT INTO rp_progress(`character`, kind, name, amount) VALUES(?, ?, ?, ?) " ..
            "ON CONFLICT(`character`, kind, name) DO UPDATE SET amount = amount + excluded.amount",
            { character, kind, name, amount } }
    end
    if type(what) == "table" and math.tointeger(character) then
        if type(what.skill) == "table" and skills[what.skill[1]] then part("skill", what.skill[1], what.skill[2]) end
        local seen = {}
        for _, one in ipairs(type(what.technology) == "table" and what.technology or {}) do
            local name = type(one) == "table" and one[1]
            if TECHNOLOGY_NAMES[name] and not seen[name] then
                seen[name] = true
                part("technology", name, one[2])
            end
        end
    end
    return { statements = statements, parts = parts }
end

-- the transaction with a reward's statements is done
function rewarded(player, character, parts)
    local state = progress[player]
    if not state or state.id ~= character then return end
    if not state.ready then
        state.again = true
        return
    end
    for _, one in ipairs(parts) do
        local kind, name, amount = one[1], one[2], one[3]
        local before = kind == "skill" and levelOf(name, (state.skill[name] or 0) / 100)
        state[kind][name] = (state[kind][name] or 0) + amount
        if before then
            local after = levelOf(name, state.skill[name] / 100)
            if after > before and isElement(player) then
                exports.rp_chat:notice(player, skills[name].name .. ": poziom " .. after .. ".")
            end
        end
    end
    refresh(player, state)
end

-- the whole points a character has of a kind of technology; false while it is not read
function technology(player, kind)
    local state = progress[player]
    if not state or not state.ready or not TECHNOLOGY_NAMES[kind] then return false end
    return (state.technology[kind] or 0) // 100
end

function technologyName(kind)
    return TECHNOLOGY_NAMES[kind] or false
end

function hasScheme(player, recipe)
    local state = progress[player]
    return state ~= nil and state.scheme[recipe] == true
end

-- the record of a bought scheme, for the transaction that pays for it: a second one of the same fails the transaction
function schemeStatement(character, recipe)
    return { "INSERT INTO rp_progress(`character`, kind, name, amount) VALUES(?, 'scheme', ?, 1)",
        { character, recipe } }
end

function schemeBought(player, character, recipe)
    local state = progress[player]
    if not state or state.id ~= character then return end
    if not state.ready then
        state.again = true
        return
    end
    state.scheme[recipe] = true
    refresh(player, state)
end

-- ---- the way in and out ----
addEventHandler("onPlayerUIEvent", function(file, action)
    local state = progress[source]
    if file == WINDOW and state and action == "close" then close(source, state) end
end)

addEventHandler("rp:characterEntered", function()
    start(source)
    exports.rp_chat:notice(source, "K pokazuje umiejętności.")
end)

-- after a restart of this resource: those already in the world
addEventHandler("onPlayerReady", function() start(source) end)

addEventHandler("onPlayerWasted", function()
    local state = progress[source]
    if state then close(source, state) end
end)

addEventHandler("onPlayerQuit", function()
    progress[source], bound[source] = nil, nil
end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "K — umiejętności i technologie.")
end)

readSkills()
