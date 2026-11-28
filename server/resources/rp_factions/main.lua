-- Who is in which faction, with which rank, and what leaders may do. Only those in the world are managed: a command
-- names them by their number on the server (/gracze). What a command may do is checked when it runs.
local members = {}  -- player -> { id, name, faction = key or nil, rank, loaded }
local invites = {}  -- who is asked -> { faction, from = the leader's name, seconds }

dbMigrate({
    "CREATE TABLE rp_factions(`character` INTEGER PRIMARY KEY, faction TEXT NOT NULL, `rank` INTEGER NOT NULL)",
})

local function tell(player, text, kind)
    exports.rp_chat:notice(player, text, kind or "faction")
end

local function rankName(key, rank)
    return FACTIONS[key].ranks[rank] or "?"
end

local function leads(member)
    return member.faction ~= nil and member.rank == #FACTIONS[member.faction].ranks
end

-- the members of a faction who are in the world
local function online(key)
    local list = {}
    for player, member in pairs(members) do
        if member.faction == key then list[#list + 1] = player end
    end
    table.sort(list, function(a, b) return members[a].name < members[b].name end)
    return list
end

local function announce(key, text)
    for _, player in ipairs(online(key)) do tell(player, text) end
end

-- the name over a member's head has the faction's colour
local function colour(player, member)
    exports.rp_characters:setNametagColor(player, member.faction and FACTIONS[member.faction].color or nil)
end

local function put(player, member, key, rank)
    member.faction, member.rank = key, key and rank or nil
    colour(player, member)
    local ok = function(done, problem)
        if not done then print("cannot save the faction of " .. member.name .. ": " .. tostring(problem)) end
    end
    if key then
        dbQuery("INSERT INTO rp_factions(`character`, faction, `rank`) VALUES(?, ?, ?) " ..
            "ON CONFLICT(`character`) DO UPDATE SET faction = excluded.faction, `rank` = excluded.`rank`",
            { member.id, key, rank }, ok)
    else
        dbQuery("DELETE FROM rp_factions WHERE `character` = ?", { member.id }, ok)
    end
end

-- ---- for the rest of the gamemode ----
-- { key, name, rank, rankName, leader } of the character's faction, or false
function getFaction(player)
    local member = members[player]
    if not member or not member.faction then return false end
    return { key = member.faction, name = FACTIONS[member.faction].name, rank = member.rank,
        rankName = rankName(member.faction, member.rank), leader = leads(member) }
end

-- { { key, name, ranks }, ... } in their order
function factionList()
    local out = {}
    for i, key in ipairs(ORDER) do out[i] = { key = key, name = FACTIONS[key].name, ranks = #FACTIONS[key].ranks } end
    return out
end

-- for the administration (which checks who may): into the faction with a rank (default: its leader), or out of any
-- with key = nil. Returns the rank's name, true when out, or false when there is no such thing.
function setFaction(player, key, rank)
    local member = members[player]
    if not member or not member.loaded then return false end
    if not key then
        if member.faction then announce(member.faction, member.name .. " opuszcza frakcję.") end
        put(player, member, nil)
        tell(player, "Nie należysz teraz do żadnej frakcji.")
        return true
    end
    local faction = FACTIONS[key]
    if not faction then return false end
    rank = math.max(1, math.min(#faction.ranks, math.tointeger(tonumber(rank)) or #faction.ranks))
    put(player, member, key, rank)
    announce(key, member.name .. ": " .. faction.ranks[rank] .. ".")
    return faction.ranks[rank]
end

-- ---- the way in and out ----
local function start(player)
    local id = exports.rp_characters:getCharacterId(player)
    if not id or (members[player] and members[player].id == id) then return end
    local member = { id = id, name = exports.rp_characters:getCharacterName(player) }
    members[player] = member
    dbQuery("SELECT faction, `rank` FROM rp_factions WHERE `character` = ?", { id }, function(ok, rows)
        if not ok then return print("cannot read a faction: " .. rows) end
        if members[player] ~= member then return end
        member.loaded = true
        local row = rows[1]
        if row and FACTIONS[row.faction] then
            member.faction = row.faction
            member.rank = math.max(1, math.min(#FACTIONS[row.faction].ranks, row.rank))
            if isElement(player) then colour(player, member) end
            if isElement(player) then
                tell(player, "Twoja frakcja: " .. FACTIONS[row.faction].name .. " (" .. rankName(row.faction, member.rank) ..
                    "). /f pisze do niej.")
            end
        end
    end)
end

addEventHandler("onResourceStop", function()
    for player in pairs(members) do exports.rp_characters:setNametagColor(player, nil) end
end)
addEventHandler("rp:characterEntered", function() start(source) end)
addEventHandler("onPlayerReady", function() start(source) end)
addEventHandler("onPlayerQuit", function() members[source], invites[source] = nil, nil end)

setTimer(function()
    for player, invite in pairs(invites) do
        invite.seconds = invite.seconds - 1
        if invite.seconds <= 0 then invites[player] = nil end
    end
end, 1000, 0)

-- ---- commands ----
local function command(name, with)
    addCommandHandler(name, function(player, _, ...)
        local member = members[player]
        if member and member.loaded then with(player, member, ...) end
    end)
end

command("frakcje", function(player)
    for _, key in ipairs(ORDER) do
        tell(player, string.format("%s (%s) — w świecie: %d", FACTIONS[key].name, key, #online(key)))
    end
end)

command("frakcja", function(player, member)
    if not member.faction then return tell(player, "Nie należysz do żadnej frakcji. /frakcje pokazuje listę.") end
    local names = {}
    for _, other in ipairs(online(member.faction)) do
        names[#names + 1] = members[other].name .. " (" .. rankName(member.faction, members[other].rank) .. ", " ..
            getPlayerID(other) .. ")"
    end
    tell(player, FACTIONS[member.faction].name .. ": " .. rankName(member.faction, member.rank) .. ". W świecie: " ..
        table.concat(names, ", "))
end)

command("f", function(player, member, ...)
    local text = table.concat({ ... }, " ")
    if not member.faction then return tell(player, "Nie należysz do żadnej frakcji.") end
    if text == "" then return tell(player, "Użycie: /f tekst") end
    if isPlayerDead(player) then return tell(player, "Teraz twoja postać nic nie powie.") end
    if not exports.rp_chat:mayTalk(player, "faction", text) then return end
    announce(member.faction, "[" .. FACTIONS[member.faction].name .. "] " .. rankName(member.faction, member.rank) ..
        " " .. member.name .. ": " .. text)
end)

-- the other character a leader's command names, and its entry; nil (and why) when there is none
local function named(player, number)
    local other = number and exports.rp_characters:findPlayer(number)
    local theirs = other and members[other]
    if not theirs or not theirs.loaded then
        tell(player, "Podaj numer gracza w świecie (/gracze).")
        return nil
    end
    return other, theirs
end

command("zapros", function(player, member, number)
    if not leads(member) then return tell(player, "Zaprasza tylko przywódca frakcji.") end
    local other, theirs = named(player, number)
    if not other then return end
    if theirs.faction then return tell(player, theirs.name .. " należy już do frakcji.") end
    invites[other] = { faction = member.faction, seconds = math.max(10, math.tointeger(tonumber(get("inviteSeconds"))) or 60) }
    tell(player, "Zaproszenie wysłane: " .. theirs.name .. ".")
    tell(other, member.name .. " zaprasza cię do: " .. FACTIONS[member.faction].name .. ". /dolacz przyjmuje.")
end)

command("dolacz", function(player, member)
    local invite = invites[player]
    invites[player] = nil
    if not invite then return tell(player, "Nie masz zaproszenia.") end
    if member.faction then return tell(player, "Należysz już do frakcji.") end
    put(player, member, invite.faction, 1)
    announce(invite.faction, member.name .. " dołącza do frakcji.")
end)

command("opusc", function(player, member)
    local key = member.faction
    if not key then return tell(player, "Nie należysz do żadnej frakcji.") end
    announce(key, member.name .. " opuszcza frakcję.")
    put(player, member, nil)
end)

-- may `member` change `theirs`: the leader, and only those of their faction below them
local function manages(player, member, theirs)
    if not leads(member) then
        tell(player, "To może tylko przywódca frakcji.")
    elseif theirs.faction ~= member.faction then
        tell(player, theirs.name .. " nie należy do twojej frakcji.")
    elseif theirs.rank >= member.rank then
        tell(player, "Równych sobie nie zmieniasz.")
    else
        return true
    end
    return false
end

local function promote(by)
    return function(player, member, number)
        local other, theirs = named(player, number)
        if not other or not manages(player, member, theirs) then return end
        local rank = math.max(1, math.min(member.rank - 1, theirs.rank + by))
        if rank == theirs.rank then return tell(player, "Ranga się nie zmienia.") end
        put(other, theirs, theirs.faction, rank)
        announce(member.faction, theirs.name .. " ma teraz rangę: " .. rankName(member.faction, rank) .. ".")
    end
end
command("awansuj", promote(1))
command("zdegraduj", promote(-1))

command("wydal", function(player, member, number)
    local other, theirs = named(player, number)
    if not other or not manages(player, member, theirs) then return end
    announce(member.faction, theirs.name .. " — koniec we frakcji.")
    put(other, theirs, nil)
end)

addEventHandler("rp:help", function()
    exports.rp_chat:notice(source, "/frakcje, /frakcja, /f tekst, /dolacz, /opusc; przywódca: /zapros, /awansuj, " ..
        "/zdegraduj, /wydal (numer)")
end)
