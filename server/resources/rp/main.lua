-- The gamemode has little of its own: logging in, characters, the HUD and the chat are resources it includes
-- (meta.xml). Without a running gamemode the server lets nobody in.
addEventHandler("onResourceStart", function()
    if not pcall(getBans) then
        print("Roleplay needs accounts: take 'accounts off' out of server.cfg. Nobody can log in until then.")
        return
    end
    print("Roleplay: characters are kept in the database; players log in, choose a character and enter the world.")
end)
