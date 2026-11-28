# Definicje dla edytora (LuaLS)

[`library\mdmp.lua`](library/mdmp.lua) opisuje wszystkie funkcje i zdarzenia serwera dla
[Lua Language Server](https://luals.github.io/) (w VS Code: rozszerzenie „Lua” od sumneko). Edytor podpowiada wtedy
nazwy, argumenty i wyniki. Ten plik się nie uruchamia.

1. Zainstaluj rozszerzenie „Lua” (samo, MDMP go nie dostarcza).
2. Skopiuj [`.luarc.json`](.luarc.json) do folderu, który otwierasz w edytorze (np. folderu serwera), i popraw w nim
   `workspace.library` na ścieżkę do `sdk/library`, np. `["sdk/library"]`.

`.luarc.json` wyłącza też to, czego w piaskownicy serwera nie ma (`io`, `package`, `debug`).

Zgodność z serwerem (te same funkcje i zdarzenia, nic więcej) sprawdza test `test_coverage`. Typów argumentów test
nie sprawdza, a w samym LuaLS definicje **nie były jeszcze wypróbowane**.
