-- Example resource: a login window. The password never comes here: the server's core takes the "login" and "register"
-- actions of a window shown with auth = true, checks them, and only says how it ended.
local WINDOW = "ui/login.rml"

local MESSAGES = {
    ["wrong-credentials"] = "Zła nazwa konta albo hasło.",
    ["name-taken"] = "Ta nazwa konta jest zajęta.",
    ["bad-name"] = "Nazwa konta: 3-24 znaki, litery, cyfry, _ i -.",
    ["bad-password"] = "Hasło jest za krótkie albo za długie.",
    ["banned"] = "To konto jest zbanowane.",
    ["already-logged-in"] = "Ktoś jest już zalogowany na to konto.",
    ["too-many-attempts"] = "Za dużo prób. Poczekaj chwilę.",
    ["busy"] = "Serwer jest zajęty, spróbuj za chwilę.",
}

local function ask(player, message)
    showUI(player, WINDOW, { auth = true, data = { message = message or "" } })
end

addEventHandler("onPlayerReady", function() ask(source) end)

addEventHandler("onPlayerLogin", function(account)
    hideUI(source, WINDOW)
    local groups = getPlayerGroups(source)
    outputChatBox("Zalogowano na konto " .. account ..
        (#groups > 0 and " (grupy: " .. table.concat(groups, ", ") .. ")" or "") .. ".", source)
end)

addEventHandler("onPlayerAuthFailed", function(action, code, account, reason)
    local message = MESSAGES[code] or "Nie udało się."
    if reason ~= "" then message = message .. " " .. reason end
    outputChatBox(message, source)
    ask(source, message)
end)

addCommandHandler("konto", function(player)
    local account = getPlayerAccount(player)
    outputChatBox(account and "Twoje konto: " .. account or "Nie jesteś zalogowany.", player)
end)

addCommandHandler("wyloguj", function(player)
    if logoutPlayer(player) then ask(player) end
end)

-- /kick <id> [powód]: only for accounts whose group may "admin.kick"
-- (in the server's console: grant admin admin.*   and   group <account> add admin)
addCommandHandler("kick", function(player, command, id, ...)
    if not hasPermission(player, "admin.kick") then
        outputChatBox("Nie masz do tego uprawnień.", player)
        return
    end
    for _, other in ipairs(getPlayers()) do
        if tostring(getPlayerID(other)) == id then
            local reason = table.concat({ ... }, " ")
            kickPlayer(other, reason ~= "" and reason or "wyrzucony przez administratora")
            return
        end
    end
    outputChatBox("Nie ma gracza o tym numerze.", player)
end)
