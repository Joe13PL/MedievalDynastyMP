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

-- also after this resource was restarted: those who are logged in are not asked again
addEventHandler("onPlayerReady", function()
    if not getPlayerAccount(source) then ask(source) end
end)

addEventHandler("onPlayerLogin", function(account)
    hideUI(source, WINDOW)
    local groups = getPlayerGroups(source)
    print(getPlayerName(source) .. " zalogowany na konto " .. account ..
        (#groups > 0 and " (grupy: " .. table.concat(groups, ", ") .. ")" or ""))
end)

addEventHandler("onPlayerAuthFailed", function(action, code, account, reason)
    local message = MESSAGES[code] or "Nie udało się."
    if reason ~= "" then message = message .. " " .. reason end
    ask(source, message)
end)
