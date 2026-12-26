"""Writes docs/lua-reference.md, the list of every function and event a server gives its scripts, from the signatures in
sdk/library/mdmp.lua and the Polish descriptions here. A function or event without a description (or a description of
one that is not there) is an error, so the list stays whole; test_coverage checks mdmp.lua against the server.

    python tools/lua_reference.py          writes the document
    python tools/lua_reference.py --check  fails when the document is not what would be written
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "sdk" / "library" / "mdmp.lua"
TARGET = ROOT / "docs" / "lua-reference.md"

SECTIONS = {
    "events and commands": "Zdarzenia i komendy",
    "timers and output": "Timery i log",
    "the way into the world and the game's features": "Wejście do świata i funkcje gry",
    "players": "Gracze",
    "the interface (RmlUi windows, docs/ui.md)": "Okna (RmlUi, [ui.md](ui.md)) i klawisze",
    "movement": "Ruch",
    "fighting": "Walka",
    "stats and life: the server keeps them until the player leaves": "Statystyki i życie",
    "how the others see a player": "Wygląd, nick, przedmiot w ręce, kreator",
    "figures the server moves (NPCs): seen as players, with no game behind them": "Postacie prowadzone przez serwer (NPC)",
    "the world: places, zones, dimensions and time; what a resource put there goes with it":
        "Świat: obiekty, strefy, budynki, zasoby świata, wymiary, czas",
    "resources and settings": "Zasoby i ustawienia",
    "waiting": "Czekanie (async)",
    "JSON and files (data/<resource>/)": "JSON i pliki (`data/<zasób>/`)",
    "the database of the scripts: SQLite, or MariaDB (docs/database.md); values only through ?":
        "Baza danych skryptów (SQLite albo MariaDB, [database.md](database.md)); wartości tylko przez `?`",
    "items and containers: kept by the server, changed only by transactions": "Przedmioty i pojemniki",
    "accounts, permissions and bans: scripts never see a password": "Konta, uprawnienia, bany (skrypt nie widzi haseł)",
}

# name -> what it does, in Polish
FUNCTIONS = {
    "addEventHandler": "Dodaje słuchacza zdarzenia. Własne zdarzenia trzeba najpierw zgłosić (`addEvent`). W zdarzeniach graczy `source` to gracz.",
    "removeEventHandler": "Usuwa słuchaczy tego zasobu (wszystkich danej nazwy albo jednego).",
    "addEvent": "Zgłasza własne zdarzenie; potem każdy zasób może go słuchać i wywołać.",
    "triggerEvent": "Wywołuje własne zdarzenie. `false, powód`, gdy któryś słuchacz je zawetował.",
    "cancelEvent": "Wetuje obsługiwane zdarzenie, tam gdzie to coś znaczy (wejście, logowanie, własne zdarzenia, naruszenie ruchu).",
    "wasEventCancelled": "Czy któryś wcześniejszy słuchacz zawetował.",
    "getCancelReason": "Powód weta.",
    "addCommandHandler": "Komenda (np. `/praca`): czat gamemode'u przekazuje tu wiersze zaczynające się od `/`.",
    "removeCommandHandler": "Usuwa komendę.",
    "executeCommand": "Wykonuje komendę tak, jakby wpisał ją gracz. `false`: nie ma takiej.",
    "setTimer": "Wywołuje funkcję po czasie (10 ms – 24 h), raz albo wiele razy (`times` 0 = bez końca).",
    "killTimer": "Zatrzymuje timer.",
    "outputServerLog": "Wpis w logu serwera.",
    "print": "Wpis w logu serwera (wartości oddzielone tabulatorem).",
    "spawnPlayer": "Stawia postać w świecie (bez miejsca: start nowej gry). `onPlayerSpawn`, gdy gra potwierdzi.",
    "isPlayerSpawned": "Czy postać jest w świecie.",
    "getServerMap": "Mapa z `server.cfg`.",
    "setPlayerFeature": "Włącza funkcję gry (HUD, bieg, ekwipunek ...) albo to cofa. Domyślnie wszystko wyłączone. Dzieje się w grze gracza, więc nie zatrzyma oszusta.",
    "getPlayerFeatures": "Włączone funkcje gracza.",
    "getPlayers": "Wszyscy gracze na serwerze.",
    "isElement": "Czy to gracz, który nadal jest na serwerze.",
    "getPlayerName": "Nick.",
    "getPlayerID": "Krótki numer gracza (ten, który widzą inni).",
    "getPlayerPosition": "Ostatnie miejsce przyjęte przez serwer.",
    "getPlayerVelocity": "Prędkość (cm/s: vx, vy, vz), z jaką serwer ostatnio przyjął ruch; `false`, gdy gracza nigdzie nie ma.",
    "getPlayerRotation": "Obrót w stopniach.",
    "isPlayerReady": "Czy ma już pliki zasobów.",
    "kickPlayer": "Wyrzuca gracza.",
    "showUI": "Pokazuje okno tego zasobu (`<file>` z meta.xml). `modal` domyślnie `true`; `auth = true`: akcje `login`/`register` idą do kont, a pola `password…` nigdy nie trafiają do skryptu.",
    "hideUI": "Chowa okno.",
    "setUIData": "Podmienia podane pola danych okna (do 256 KB jako JSON).",
    "bindKey": "Klawisz gracza woła funkcję. Gdy okno przyjmuje pisanie, słychać tylko F1–F12.",
    "unbindKey": "Usuwa przypisanie.",
    "setPlayerMovementLimits": "Limity ruchu (cm/s) i tryb kontroli (`enforce`, `log`, `off`).",
    "getPlayerMovementLimits": "Obecne limity ruchu.",
    "setPlayerStat": "Statystyka gracza (np. zdrowie, głód), od 0 do `max`. Trzyma ją serwer.",
    "getPlayerStat": "Wartość i maksimum statystyki.",
    "killPlayer": "Postać umiera (`onPlayerWasted`); wraca przez `spawnPlayer`.",
    "isPlayerDead": "Czy postać nie żyje.",
    "setPlayerFrozen": "Trzyma postać w miejscu (rozgląda się, ale nie chodzi i nie skacze), dopóki któryś zasób tak chce. "
                       "Z `swing` macha przy tym narzędziem w ręce, jak w grze. "
                       "To zachowanie gry gracza: co zależy od stania w miejscu, skrypt sprawdza sam.",
    "isPlayerFrozen": "Czy któryś zasób trzyma postać w miejscu.",
    "setPlayerWeapon": "Uzbraja gracza (`false` rozbraja) do walki w czterech kierunkach: trzymany lewy przycisk myszy "
                       "bierze zamach w stronę, w którą idzie mysz (prawo, lewo, góra: z góry, dół: pchnięcie), puszczony "
                       "zadaje cios (nie wcześniej niż po `windup` ms zamachu i nie częściej niż `cooldown`; ląduje `strike` ms "
                       "później); prawy podnosi broń do bloku po stronie, w którą poszła mysz. Łuk (`ranged` = prędkość strzały przy pełnym naciągu, cm/s; "
                       "wtedy też `draw` i `cooldown`): trzymany przycisk naciąga, puszczony wypuszcza strzałę, jeśli naciąg trwał "
                       "co najmniej `windup` ms (pełny po `draw` ms); strzałę leci i trafia serwer (opada jak prawdziwa, "
                       "zachowuje ruch jeźdźca), zasób dostaje `onPlayerShoot` przed wystrzałem (`cancelEvent()` = brak strzały) "
                       "i `onPlayerSwing` z trafieniem. Łuk nie blokuje. Kogo cios sięga, ustala serwer: "
                       "przed atakującym, w łuku `angle` i zasięgu `reach`, tam gdzie atakujący go widział; ten zasób dostaje "
                       "`onPlayerSwing`. Ile cios zabiera, decyduje skrypt. Znika z zasobem.",
    "getPlayerWeapon": "Broń gracza (`reach`, `angle`, `cooldown`, `targets`, `windup`, `strike`; łuk: też `ranged`, `draw`) albo `false`.",
    "isPlayerGuarding": "Czy gracz trzyma teraz broń podniesioną do bloku, i po której stronie (`\"right\"`, `\"left\"`, "
                        "`\"overhead\"`, `\"thrust\"`).",
    "stopPlayerSwing": "Zamach albo puszczony cios, który jeszcze nie doszedł, kończy się bez trafienia (np. przerwany "
                       "przyjętym ciosem); wszyscy obok widzą, jak broń opada. `false`: gracz nie robił ani jednego, ani drugiego.",
    "showPlayerHurt": "Postać gracza pokazuje trafienie: drgnięcie z gry albo (zablokowany) cios przyjęty na broń. Tylko obraz.",
    "setPlayerAppearance": "Jak inni widzą postać (części mieszkańców gry albo twarz z kreatora).",
    "setPlayerCreator": "Pokazuje graczowi podgląd kreatora postaci z gry za oknami serwera; `false` chowa.",
    "getPlayerAppearance": "Ustawiony wygląd.",
    "setPlayerNametag": "Napis nad głową: tekst, kolor, zasięg widoczności.",
    "getPlayerNametag": "Napis, kolor i zasięg.",
    "setPlayerHeldItem": "Przedmiot z gry w ręce postaci: inni widzą model, własna postać wyciąga go jak w grze (tylko obraz).",
    "getPlayerHeldItem": "Przedmiot w ręce.",
    "setPlayerCarry": "Przedmiot z gry na barku postaci (jedna sztuka, np. kłoda): inni widzą model na ramieniu i pozę z ręką na ładunku (tylko obraz).",
    "getPlayerCarry": "Przedmiot na barku i ile.",
    "setPlayerActivity": "Co postać robi na oczach innych: animacja z gry po kluczu z [listy czynności]"
                         "(gamemode.md#czynności-widziane-przez-innych) (`\"craft\"`, `\"sit_ground\"`, `\"emote_hello\"`, ...). "
                         "Zapętlona trwa do zmiany albo `false`; jednorazowa gra raz przy ustawieniu (żeby powtórzyć, ustaw "
                         "`false` i znowu klucz). Tylko obraz.",
    "getPlayerActivity": "Bieżąca czynność.",
    "setPlayerClothing": "Własne modele serwera na ciele postaci (ubrania, zbroje): do 4 plików `.glb` tego zasobu (`<file>`), zrobionych w Blenderze na szablonie szkieletu ([clothes.md](clothes.md)); widzi je gracz i wszyscy, którzy go widzą. `false` albo `{}`: nic. Schodzą, gdy zasób się zatrzyma (tylko obraz).",
    "getPlayerClothing": "Pliki modeli na ciele postaci, jako ścieżki `zasób/plik`.",
    "setPlayerOutfit": "Ubranie z gry na postaci, tak jak gra ubiera swoją postać: do 6 nazw przedmiotów gry (`\"Shirt_A\"`), każdy na swoim miejscu ciała (stopy, nogi, tułów, dłonie, kaptur, głowa), gołe ciało tam, gdzie nic nie ma. Zastępuje ubranie z `setPlayerAppearance` (głowa zostaje). `{}`: nagie ciało, `false`: znów ubranie z wyglądu. Widzi to gracz i wszyscy, którzy go widzą (tylko obraz).",
    "getPlayerOutfit": "Ubranie z gry na postaci (pusta tabela: nagie ciało); `false`, gdy postać nie jest tak ubrana.",
    "createNpc": "Postać stojąca w świecie, którą gracze widzą jak gracza (imię nad głową, wygląd). Działają na niej `setPlayerAppearance`, `setPlayerNametag`, `setPlayerHeldItem`, `setPlayerCarry`, `setPlayerClothing`, `setPlayerOutfit`, `getPlayerPosition`; nie ma jej w `getPlayers()` i niczego nie słyszy. Znika z zasobem; najwyżej 200.",
    "destroyNpc": "Usuwa postać.",
    "isNpc": "Czy to postać serwera, a nie gracz.",
    "getNpcs": "Wszystkie postacie serwera (każdego zasobu).",
    "walkNpc": "Postać idzie prosto do punktu (140 – chód, 400 – bieg) i staje; `onNpcArrive` słyszy zasób, który ją zrobił. Z terenem mapy (`getGroundZ`) liczą się tylko x i y, a postać stoi na gruncie; bez niego wysokość jest podana, więc długą drogę tnij na krótkie.",
    "walkNpcTo": "Postać sama szuka drogi po terenie mapy (`findPath`) i idzie nią, stojąc cały czas na gruncie; `onNpcArrive` po dojściu. Wymaga terenu mapy.",
    "getGroundZ": "Wysokość gruntu w tym miejscu albo `false` (serwer nie ma terenu tej mapy lub miejsce jest poza mapą). Stojąca postać jest 110 wyżej.",
    "setMapTerrain": "Własny teren mapy zamiast doliny gry: zasób z plikami `.glb` z edytora map, lista kawałków `{file, solid}` i czy schować świat gry. Gracze go pobierają i stawiają przed wejściem; serwer bierze swój grunt z `data/terrain/<zasób>.bin`. `setMapTerrain(false)` wraca do doliny. Zwraca `true` albo `false` i powód.",
    "editTerrain": "Jedno pociągnięcie pędzla po własnym terenie mapy, u wszystkich graczy i w gruncie serwera: `raise` podnosi (ujemne `amount` obniża), `flatten` wyrównuje do wysokości `amount`, `paint` maluje koło gruntem gry `ground`, `cover` pokrywa nim cały teren (`BirchGrass`, `BirchForest`, `MapleGrass`, `MapleForest`, `PineGrass`, `PineForest`, `Mud`, `Soil`, `PlowedSand`, `Sand`, `Snow_A`, `Snow_B`); promień 1–50 m. Zwraca `true` albo `false` i powód.",
    "setTerrainEdits": "Zastępuje wszystkie pociągnięcia podaną listą (cofanie, wczytanie z pliku); `{}` zostawia teren jak z kawałków.",
    "isWalkable": "Czy da się tam stanąć: jest grunt, nie za stromo, nic nie stoi ani nie rośnie. `false` także bez terenu mapy.",
    "findPath": "Droga z miejsca do miejsca po terenie mapy: lista `{x, y, z}` (cel ostatni), drogi są preferowane; miejsce, na którym nie da się stanąć, zostaje przesunięte do najbliższego dobrego (do 15 m). `false` i powód, gdy drogi nie ma.",
    "setNpcPosition": "Postać od razu w tym miejscu, stoi.",
    "stopNpc": "Postać staje tam, gdzie jest.",
    "setNpcCreature": "Wszyscy widzą postać jako zwierzę z gry (`\"doe\"` – sarna, `\"buck\"` – jeleń, `\"boar\"` – dzik, `\"hare\"` – zając, `\"wolf\"` – wilk, `\"horse\"` – koń): idzie, kłusuje albo biegnie zależnie od prędkości, martwe leży na boku. Zamachy bronią (`onPlayerSwing`) trafiają je, póki żyje, w miarę jego wielkości. `false`: znów zwykła postać. Tylko obraz: co zwierzę robi, decyduje skrypt.",
    "getNpcCreature": "Jakim zwierzęciem jest postać i czy martwym; `false`, gdy nie jest zwierzęciem.",
    "mountPlayer": "Gracz siada na postaci, która jest zwierzęciem do jazdy (`\"horse\"`), żywym i bez jeźdźca; wszyscy widzą go "
                   "w siodle. Zwierzę idzie tam, gdzie jeździec, z jego prędkością; jeździec porusza się jak dotąd (o tym, "
                   "że koń jest szybszy od człowieka, decydują limity ruchu: `setPlayerMovementLimits`). Zsiada przez "
                   "`dismountPlayer`, przy śmierci, przy ponownym wejściu do świata, przy wyjściu i gdy zwierzę znika. "
                   "Tylko obraz: kto może jeździć na czym, decyduje skrypt.",
    "dismountPlayer": "Zdejmuje gracza z siodła; `false`, gdy na niczym nie siedział.",
    "getPlayerMount": "Postać, na której gracz siedzi, albo `false`.",
    "getNpcRider": "Gracz, który siedzi na postaci, albo `false`.",
    "createWorldObject": "Miejsce w świecie ze znacznikiem i podpowiedzią `[E]` (`onPlayerInteract`).",
    "destroyWorldObject": "Usuwa miejsce.",
    "createZone": "Strefa: `onPlayerEnterZone` i `onPlayerLeaveZone`.",
    "destroyZone": "Usuwa strefę.",
    "setWorldSeason": "Pora roku i pogoda dla wszystkich (kalendarz świata).",
    "getWorldSeason": "Pora roku, pogoda, dzień i rok.",
    "setResourceKinds": "Które warstwy drzew, roślin i kamieni świata gracze mogą zbierać (`onPlayerUseResource`).",
    "setResourceTaken": "Zabiera drzewo, roślinę lub kamień ze świata wszystkich graczy albo przywraca. Z `fell` drzewo "
                        "zabierane teraz przewraca się przed tymi, którzy są obok.",
    "createBuilding": "Budynek z gry (wiersz `DT_ListOfBuildings`) u wszystkich, z tym, co już zbudowane (maska).",
    "setBuildingBuilt": "Co z budynku jest zbudowane (bit 0 szkielet, bit 1 + s moduł w gnieździe s).",
    "destroyBuilding": "Usuwa budynek.",
    "createFurniture": "Mebel z gry (wiersz `DT_ListOfFurniture`) u wszystkich, taki jak zbudowany.",
    "destroyFurniture": "Usuwa mebel.",
    "createField": "Pole z gry u wszystkich: kwadraty 2 × 2 m wzdłuż osi świata, na początku niezaorane.",
    "setFieldSquare": "Co jest teraz w kwadracie pola: stan, nasiono, etap rośliny.",
    "destroyField": "Usuwa pole.",
    "setFieldPrompts": "Co mówi klawisz `E` na kwadracie w każdym stanie; bez napisu nie da się o niego poprosić.",
    "setPlayerPlacing": "Gracz stawia budynek, mebel albo wytycza pole duchem z gry: odpowiedź `onPlayerPlace` albo `onPlayerPlaceCancel`.",
    "isPlayerInZone": "Czy gracz jest w strefie.",
    "setPlayerDimension": "Wymiar gracza: widzi tylko swój.",
    "getPlayerDimension": "Wymiar gracza.",
    "setWorldTime": "Czas doby dla wszystkich; `minutesPerDay` 0 zatrzymuje czas.",
    "getWorldTime": "Godzina, minuta i długość doby.",
    "getResourceName": "Nazwa tego zasobu.",
    "call": "Wywołuje funkcję eksportowaną przez inny zasób (argumenty i wyniki są kopiowane).",
    "get": "Ustawienie zasobu (`meta.xml`, `server.cfg` albo konsola).",
    "set": "Zmienia ustawienie tego zasobu do zatrzymania serwera.",
    "async": "Uruchamia funkcję, która może czekać (`sleep`, `await`, `dbAwait`) bez zatrzymywania serwera.",
    "createPromise": "Obietnica i funkcje, które ją spełniają albo odrzucają.",
    "await": "Czeka na obietnicę (tylko w `async`).",
    "sleep": "Czeka podaną liczbę milisekund (tylko w `async`).",
    "toJSON": "Wartość jako JSON.",
    "fromJSON": "JSON jako wartość.",
    "fileExists": "Czy plik jest w `data/<zasób>/`.",
    "fileRead": "Czyta plik.",
    "fileWrite": "Zapisuje plik (podmiana w jednym kroku; do 4 MB, razem 64 MB na zasób).",
    "fileDelete": "Usuwa plik.",
    "dbQuery": "Jedno zapytanie SQL z parametrami; wynik w callbacku.",
    "dbBatch": "Kilka zapytań w jednej transakcji (wszystko albo nic).",
    "dbMigrate": "Tabele zasobu: krok n wykonuje się raz w życiu bazy. Nowe kroki dopisuj na końcu.",
    "dbAwait": "`dbQuery` w `async`: zwraca wiersze, błąd jako błąd Lua.",
    "dbBatchAwait": "`dbBatch` w `async`.",
    "dbMigrateAwait": "`dbMigrate` w `async`.",
    "defineItem": "Typ przedmiotu: stos, waga w gramach, zużycie (`uses`), czy dostaje datę (`stamped`).",
    "setItemStamp": "Data dla nowych przedmiotów z datą (np. dzień świata, do psucia się).",
    "getItemStamp": "Obecna data przedmiotów.",
    "createContainer": "Pojemnik (miejsca, udźwig) albo nowe limity istniejącego.",
    "getContainerItems": "Stosy w pojemniku i jego limity.",
    "countItems": "Ile sztuk przedmiotu jest we wszystkich pojemnikach.",
    "inventoryTransaction": "Operacje na przedmiotach (`add`, `remove`, `take`, `move`, `destroy`, `spend`) i zapytania SQL w jednej transakcji: wszystko albo nic.",
    "getPlayerAccount": "Konto gracza.",
    "getAccountPlayer": "Gracz zalogowany na konto.",
    "logoutPlayer": "Wylogowuje.",
    "hasPermission": "Uprawnienie z grup konta i `everyone` (gość nie ma żadnych).",
    "getPlayerGroups": "Grupy konta gracza.",
    "addAccountGroup": "Dodaje konto do grupy.",
    "removeAccountGroup": "Usuwa konto z grupy.",
    "setGroupPermission": "Ustawia uprawnienie grupy (`admin.kick`, `admin.*`, `*`).",
    "getGroupPermissions": "Uprawnienia grupy.",
    "banPlayer": "Ban konta (i opcjonalnie adresu IP); 0 minut = na zawsze.",
    "banAccount": "Ban konta, także nieobecnego.",
    "unban": "Zdejmuje ban.",
    "getBans": "Lista banów.",
}

EVENTS = {
    "onResourceStart": ("nazwa", "start zasobu (tylko własnego)"),
    "onResourceStop": ("nazwa", "zatrzymanie zasobu (tylko własnego)"),
    "onSettingChange": ("nazwa, stara, nowa", "zmiana ustawienia (tylko własnego zasobu)"),
    "onPlayerConnect": ("nick, adres, wersja klienta, skrót gry", "zanim gracz wejdzie; `cancelEvent(powód)` go nie wpuszcza"),
    "onPlayerJoin": ("", "gracz dołączył (pliki mogą się jeszcze pobierać)"),
    "onPlayerReady": ("", "w każdym zasobie, gdy gracz ma jego pliki (po restarcie zasobu także dla obecnych)"),
    "onPlayerSpawn": ("mapa", "postać jest w świecie tam, gdzie kazał `spawnPlayer`"),
    "onPlayerQuit": ("powód", "gracz wychodzi (jeszcze istnieje)"),
    "onPlayerUIEvent": ("plik, akcja, wartości", "kliknięcie lub formularz w oknie (tylko zasób, który je pokazał)"),
    "onPlayerWasted": ("powód", "postać umarła"),
    "onPlayerMoveViolation": ("rodzaj, ile, ile wolno, czy korekta", "ruch poza limitem; `cancelEvent()` go przepuszcza"),
    "onPlayerInteract": ("numer obiektu", "użył miejsca tego zasobu i wolno mu było"),
    "onPlayerUseResource": ("warstwa, x, y, z", "prosi o drzewo, roślinę lub kamień z Twojej listy, stojąc przy nim"),
    "onPlayerEnterZone": ("strefa", "wszedł do strefy"),
    "onPlayerLeaveZone": ("strefa", "wyszedł ze strefy"),
    "onPlayerPlace": ("nazwa, x, y, z, obrót [, wszerz, wzdłuż]", "postawił duchem to, o co prosiłeś (pole: róg i rozmiar w kwadratach)"),
    "onPlayerSwing": ("trafieni, kierunek, zamachMs, strzała, naciąg, prędkość", "cios bronią, którą dał mu ten zasób, doszedł; `{ { player, distance, "
                      "blocked } }`, najbliżsi najpierw (pusta, gdy nikogo nie sięgnął); kierunek: `\"right\"`, `\"left\"`, "
                      "`\"overhead\"` albo `\"thrust\"`; zamachMs: jak długo trwał zamach; trafienie strzałą: `strzała` = `true`, "
                      "`distance` to droga, którą przeleciała, naciąg 0..1, prędkość strzały w cm/s"),
    "onPlayerShoot": ("naciąg", "łuk tego zasobu puszczony: `cancelEvent()` zabiera strzałę (gracz nie ma żadnej); naciąg 0..1"),
    "onPlayerUseField": ("pole, kwadrat", "prosi o pracę na kwadracie (od 1) pola tego zasobu, blisko niego"),
    "onPlayerPlaceCancel": ("nazwa", "zrezygnował ze stawiania (także gdy zginął)"),
    "onNpcArrive": ("", "`source`: postać serwera doszła do punktu, do którego ją posłano; słyszy tylko zasób, który ją zrobił"),
    "onPlayerAuthRequest": ("`login`/`register`, konto", "próba logowania lub rejestracji; `cancelEvent(powód)` odmawia"),
    "onPlayerRegister": ("konto", "zarejestrował konto"),
    "onPlayerLogin": ("konto", "zalogował się"),
    "onPlayerAuthFailed": ("akcja, kod, konto, powód", "logowanie lub rejestracja się nie udały"),
    "onPlayerLogout": ("konto", "wylogował się"),
}

# what the Roleplay gamemode's resources give each other, for resources built on top of it
RP_EXPORTS = """## Gamemode `rp`: co wywołać z własnego zasobu

Własny zasób dopisz do `<include resource="..." />` w `resources/rp/meta.xml`, a w jego `meta.xml` dodaj `<include>`
na zasoby, z których korzysta. Wywołania: `exports.rp_chat:notice(gracz, "tekst")`.

| Zasób | Funkcje | Co dają |
|---|---|---|
| `rp_characters` | `getCharacterName(g)`, `getCharacterId(g)`, `findPlayer(numer)`, `keyOfName(nazwisko)` | postać w świecie albo `false`; gracz po numerze z `/gracze` |
| | `respawn(g)`, `setStart(mapa, miejsce)`, `setNametagColor(g, "#rrggbb"\\|nil)` | start postaci, kolor nicku |
| `rp_chat` | `notice(g, tekst [, "system"\\|"faction"\\|"admin"])`, `mayTalk(g, rodzaj, tekst)` | linia na czacie; czy wolno mówić (wyciszenia) |
| `rp_ui` | `setPlace(g, nazwa)`, `setTask(g, tekst)`, `setCalendar(tekst)` | napisy na HUD |
| `rp_inventory` | `describeItems()` | nazwy, wagi, narzędzia i odpowiedniki z gry wszystkich przedmiotów |
| | `stackWorth(stos)`, `stackState(stos)`, `heldItem(g)`, `showInHand(g, model\\|false)` | stan stosów i przedmiot w ręce |
| | `wornItems(g)`, `wearHeld(g, ile)` | co postać ma na sobie (miejsce → przedmiot); zużycie przedmiotu w ręce |
| | `wearTool(g, rodzaj, ile)`, `drawWater(g)`, `changed(g)`, `ledgerStatement(...)` | zużycie narzędzi, woda, odświeżenie ekwipunku, wpis do księgi |
| | `newPile(x, y, z, wymiar, przedmiot, ile)`, `pileDone(numer, ok)` | rzeczy na ziemi we własnej transakcji |
| `rp_needs` | `heal(g)`, `revive(g)`, `mealStatement(g, posiłek)`, `ate(g, id, posiłek)` | zdrowie i posiłki |
| | `setAirTemperature(°C)`, `setProtection(g, zimno, ciepło)` | pogoda i ubrania |
| `rp_skills` | `reward(id, co)`, `rewarded(g, id, części)` | doświadczenie i technologia w Twojej transakcji |
| | `technology(g, rodzaj)`, `technologyName(rodzaj)`, `hasScheme(g, receptura)`, `schemeStatement(id, receptura)`, `schemeBought(g, id, receptura)` | punkty i schematy |
| `rp_world` | `setTime(godzina, minuta)`, `getCalendar()`, `setSeason(pora)`, `getTemperature()` | czas, kalendarz, temperatura |
| `rp_factions` | `getFaction(g)`, `setFaction(g, klucz, ranga)`, `factionList()` | frakcje |
| `rp_economy` | `audit(g)`, `grant(g, ile, kto, opis)` | księga i nowe monety |
| `rp_gathering` | `cover(nazwa, x, y, połX, połY, obrót)`, `uncover(nazwa)` | chowanie rzeczy świata pod czymś |
| `rp_building` | `demolishNear(g)` | rozbiera najbliższy budynek (20 m) |

Ekwipunek postaci to pojemnik `rp:character:<getCharacterId>`: dawaj i zabieraj przez `inventoryTransaction`.
Zdarzenia gamemode'u: `rp:characterEntered` (`source` gracz; nazwisko), `rp:chatMessage` (`source`; rodzaj, tekst;
można zawetować) i `rp:help` (`source`; dopisz swoje komendy do `/pomoc` przez `exports.rp_chat:notice`).

### Przykład: własny zasób nagradzający

```lua
-- resources/rp_prezent/main.lua   (meta.xml: include rp_characters, rp_chat, rp_inventory)
addCommandHandler("prezent", function(gracz)
    local id = exports.rp_characters:getCharacterId(gracz)
    if not id then return end
    inventoryTransaction({ { "add", "rp:character:" .. id, "bread", 2 } }, {}, function(ok)
        exports.rp_inventory:changed(gracz)
        exports.rp_chat:notice(gracz, ok and "Dostajesz chleb." or "Nie masz miejsca.")
    end)
end)
```
"""


def anchor(title):
    return re.sub(r"[^\w\- ]", "", title.lower()).strip().replace(" ", "-")


def parse():
    """[(section title, [(name, params, optional set, returns [types], param types)])], and the event names"""
    text = SOURCE.read_text(encoding="utf-8").replace("\r\n", "\n")
    events = re.findall(r'^---\| "(\w+)"\s+#', text, flags=re.M)
    sections, current, docs = [], None, []
    for line in text.split("\n"):
        heading = re.match(r"-- ---- (.+?) ----$", line)
        if heading:
            current = (heading.group(1), [])
            sections.append(current)
            docs = []
        elif line.startswith("---"):
            docs.append(line)
        else:
            function = re.match(r"function (\w+)\((.*)\) end$", line)
            exports = re.match(r"(exports) = nil$", line)
            if function:
                name, params = function.group(1), [p.strip() for p in function.group(2).split(",") if p.strip()]
                optional, types, returns = set(), {}, []
                for doc in docs:
                    one = re.match(r"---@param (\w+|\.\.\.)(\?)? (.+)", doc)
                    if one:
                        types[one.group(1)] = one.group(3)
                        if one.group(2):
                            optional.add(one.group(1))
                    back = re.match(r"---@return (.+)", doc)
                    if back:
                        returns.append(back.group(1))
                current[1].append((name, params, optional, returns, types))
            if function or exports or line.strip():
                docs = []
    return sections, events


def type_of(text):
    """the type at the start of an annotation: braces and angle brackets kept whole"""
    depth = 0
    for i, c in enumerate(text):
        depth += c in "{<(["
        depth -= c in "}>)]"
        if c == " " and depth == 0 and not text[:i].endswith((":", "|")):
            return text[:i]
    return text


def cell(text):
    return text.replace("|", "\\|")


def build():
    sections, events = parse()
    names = [f[0] for _, functions in sections for f in functions]
    problems = [f"no description of {n}" for n in names if n not in FUNCTIONS]
    problems += [f"no function {n}" for n in FUNCTIONS if n not in names]
    problems += [f"no description of the event {n}" for n in events if n not in EVENTS]
    problems += [f"no event {n}" for n in EVENTS if n not in events]
    problems += [f"no title for the section '{s}'" for s, f in sections if f and s not in SECTIONS]
    if problems:
        sys.exit("\n".join(problems))
    out = [
        "# Funkcje serwera Lua: pełny spis",
        "",
        "Wszystko, co serwer MDMP daje skryptom. Plik tworzy `python tools/lua_reference.py` z",
        "[`sdk/library/mdmp.lua`](../sdk/library/mdmp.lua) (te definicje podpowiadają funkcje w edytorze,",
        "[sdk](../sdk/README.md)). Jak to działa i przykłady: [lua.md](lua.md); od czego zacząć:",
        "[creators.md](creators.md).",
        "",
        f"{len(names)} funkcji i {len(events)} zdarzeń. Skrypty działają **tylko na serwerze**; `[x]` to argument",
        "opcjonalny, `g` / `player` to gracz.",
        "",
        "## Spis",
        "",
    ]
    titles = ["Zdarzenia serwera"] + [SECTIONS[s] for s, f in sections if f] + ["Gamemode `rp`: co wywołać z własnego zasobu"]
    for title in titles:
        plain = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", title)
        out.append(f"- [{plain}](#{anchor(plain)})")
    out += ["", "## Zdarzenia serwera", "", "| Zdarzenie | Argumenty | Kiedy |", "|---|---|---|"]
    for name in events:
        arguments, when = EVENTS[name]
        out.append(f"| `{name}` | {cell(arguments)} | {cell(when)} |")
    for section, functions in sections:
        if not functions:
            continue
        out += ["", f"## {SECTIONS[section]}", "", "| Funkcja | Zwraca | Opis |", "|---|---|---|"]
        options = []
        for name, params, optional, returns, types in functions:
            shown = ", ".join(f"[{p}]" if p in optional else p for p in params)
            back = ", ".join(type_of(r) for r in returns) or "—"
            out.append(f"| `{name}({shown})` | {cell(back)} | {cell(FUNCTIONS[name])} |")
            for p in params:
                if p in types and type_of(types[p]).startswith("{"):
                    options.append(f"- `{name}`, `{p}`: `{type_of(types[p])}`")
        if options:
            out += ["", "Pola tabel:", "", *options]
    out += ["", RP_EXPORTS]
    return "\n".join(out).rstrip() + "\n"


def main():
    text = build()
    if "--check" in sys.argv:
        there = TARGET.read_text(encoding="utf-8").replace("\r\n", "\n") if TARGET.is_file() else ""
        if there != text:
            print("docs/lua-reference.md is not what tools/lua_reference.py writes: run it")
            return 1
        return 0
    TARGET.write_text(text, encoding="utf-8")
    print(f"{TARGET}: {len(FUNCTIONS)} functions, {len(EVENTS)} events")
    return 0


if __name__ == "__main__":
    sys.exit(main())
