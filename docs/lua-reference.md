# Funkcje serwera Lua: pełny spis

Wszystko, co serwer MDMP daje skryptom. Plik tworzy `python tools/lua_reference.py` z
[`sdk/library/mdmp.lua`](../sdk/library/mdmp.lua) (te definicje podpowiadają funkcje w edytorze,
[sdk](../sdk/README.md)). Jak to działa i przykłady: [lua.md](lua.md); od czego zacząć:
[creators.md](creators.md).

144 funkcji i 26 zdarzeń. Skrypty działają **tylko na serwerze**; `[x]` to argument
opcjonalny, `g` / `player` to gracz.

## Spis

- [Zdarzenia serwera](#zdarzenia-serwera)
- [Zdarzenia i komendy](#zdarzenia-i-komendy)
- [Timery i log](#timery-i-log)
- [Wejście do świata i funkcje gry](#wejście-do-świata-i-funkcje-gry)
- [Gracze](#gracze)
- [Okna (RmlUi, ui.md) i klawisze](#okna-rmlui-uimd-i-klawisze)
- [Ruch](#ruch)
- [Statystyki i życie](#statystyki-i-życie)
- [Walka](#walka)
- [Wygląd, nick, przedmiot w ręce, kreator](#wygląd-nick-przedmiot-w-ręce-kreator)
- [Postacie prowadzone przez serwer (NPC)](#postacie-prowadzone-przez-serwer-npc)
- [Świat: obiekty, strefy, budynki, zasoby świata, wymiary, czas](#świat-obiekty-strefy-budynki-zasoby-świata-wymiary-czas)
- [Zasoby i ustawienia](#zasoby-i-ustawienia)
- [Czekanie (async)](#czekanie-async)
- [JSON i pliki (`data/<zasób>/`)](#json-i-pliki-datazasób)
- [Baza danych skryptów (SQLite albo MariaDB, database.md); wartości tylko przez `?`](#baza-danych-skryptów-sqlite-albo-mariadb-databasemd-wartości-tylko-przez)
- [Przedmioty i pojemniki](#przedmioty-i-pojemniki)
- [Konta, uprawnienia, bany (skrypt nie widzi haseł)](#konta-uprawnienia-bany-skrypt-nie-widzi-haseł)
- [Gamemode `rp`: co wywołać z własnego zasobu](#gamemode-rp-co-wywołać-z-własnego-zasobu)

## Zdarzenia serwera

| Zdarzenie | Argumenty | Kiedy |
|---|---|---|
| `onResourceStart` | nazwa | start zasobu (tylko własnego) |
| `onResourceStop` | nazwa | zatrzymanie zasobu (tylko własnego) |
| `onSettingChange` | nazwa, stara, nowa | zmiana ustawienia (tylko własnego zasobu) |
| `onPlayerConnect` | nick, adres, wersja klienta, skrót gry | zanim gracz wejdzie; `cancelEvent(powód)` go nie wpuszcza |
| `onPlayerJoin` |  | gracz dołączył (pliki mogą się jeszcze pobierać) |
| `onPlayerReady` |  | w każdym zasobie, gdy gracz ma jego pliki (po restarcie zasobu także dla obecnych) |
| `onPlayerSpawn` | mapa | postać jest w świecie tam, gdzie kazał `spawnPlayer` |
| `onPlayerQuit` | powód | gracz wychodzi (jeszcze istnieje) |
| `onPlayerUIEvent` | plik, akcja, wartości | kliknięcie lub formularz w oknie (tylko zasób, który je pokazał) |
| `onPlayerWasted` | powód | postać umarła |
| `onPlayerMoveViolation` | rodzaj, ile, ile wolno, czy korekta | ruch poza limitem; `cancelEvent()` go przepuszcza |
| `onPlayerInteract` | numer obiektu | użył miejsca tego zasobu i wolno mu było |
| `onPlayerUseResource` | warstwa, x, y, z | prosi o drzewo, roślinę lub kamień z Twojej listy, stojąc przy nim |
| `onPlayerEnterZone` | strefa | wszedł do strefy |
| `onPlayerLeaveZone` | strefa | wyszedł ze strefy |
| `onPlayerPlace` | nazwa, x, y, z, obrót [, wszerz, wzdłuż] | postawił duchem to, o co prosiłeś (pole: róg i rozmiar w kwadratach) |
| `onPlayerUseField` | pole, kwadrat | prosi o pracę na kwadracie (od 1) pola tego zasobu, blisko niego |
| `onPlayerPlaceCancel` | nazwa | zrezygnował ze stawiania (także gdy zginął) |
| `onNpcArrive` |  | `source`: postać serwera doszła do punktu, do którego ją posłano; słyszy tylko zasób, który ją zrobił |
| `onPlayerSwing` | trafieni, kierunek, zamachMs, strzała, naciąg, prędkość | cios bronią, którą dał mu ten zasób, doszedł; `{ { player, distance, blocked } }`, najbliżsi najpierw (pusta, gdy nikogo nie sięgnął); kierunek: `"right"`, `"left"`, `"overhead"` albo `"thrust"`; zamachMs: jak długo trwał zamach; trafienie strzałą: `strzała` = `true`, `distance` to droga, którą przeleciała, naciąg 0..1, prędkość strzały w cm/s |
| `onPlayerShoot` | naciąg | łuk tego zasobu puszczony: `cancelEvent()` zabiera strzałę (gracz nie ma żadnej); naciąg 0..1 |
| `onPlayerAuthRequest` | `login`/`register`, konto | próba logowania lub rejestracji; `cancelEvent(powód)` odmawia |
| `onPlayerRegister` | konto | zarejestrował konto |
| `onPlayerLogin` | konto | zalogował się |
| `onPlayerAuthFailed` | akcja, kod, konto, powód | logowanie lub rejestracja się nie udały |
| `onPlayerLogout` | konto | wylogował się |

## Zdarzenia i komendy

| Funkcja | Zwraca | Opis |
|---|---|---|
| `addEventHandler(name, handler)` | boolean | Dodaje słuchacza zdarzenia. Własne zdarzenia trzeba najpierw zgłosić (`addEvent`). W zdarzeniach graczy `source` to gracz. |
| `removeEventHandler(name, [handler])` | boolean | Usuwa słuchaczy tego zasobu (wszystkich danej nazwy albo jednego). |
| `addEvent(name)` | boolean | Zgłasza własne zdarzenie; potem każdy zasób może go słuchać i wywołać. |
| `triggerEvent(name, player, ...)` | boolean, string? | Wywołuje własne zdarzenie. `false, powód`, gdy któryś słuchacz je zawetował. |
| `cancelEvent([reason])` | boolean | Wetuje obsługiwane zdarzenie, tam gdzie to coś znaczy (wejście, logowanie, własne zdarzenia, naruszenie ruchu). |
| `wasEventCancelled()` | boolean | Czy któryś wcześniejszy słuchacz zawetował. |
| `getCancelReason()` | string | Powód weta. |
| `addCommandHandler(name, handler)` | boolean | Komenda (np. `/praca`): czat gamemode'u przekazuje tu wiersze zaczynające się od `/`. |
| `removeCommandHandler(name, [handler])` | boolean | Usuwa komendę. |
| `executeCommand(player, line)` | boolean | Wykonuje komendę tak, jakby wpisał ją gracz. `false`: nie ma takiej. |

## Timery i log

| Funkcja | Zwraca | Opis |
|---|---|---|
| `setTimer(handler, milliseconds, [times], ...)` | integer | Wywołuje funkcję po czasie (10 ms – 24 h), raz albo wiele razy (`times` 0 = bez końca). |
| `killTimer(id)` | boolean | Zatrzymuje timer. |
| `outputServerLog(text)` | — | Wpis w logu serwera. |
| `print(...)` | — | Wpis w logu serwera (wartości oddzielone tabulatorem). |

## Wejście do świata i funkcje gry

| Funkcja | Zwraca | Opis |
|---|---|---|
| `spawnPlayer(player, [place])` | boolean | Stawia postać w świecie (bez miejsca: start nowej gry). `onPlayerSpawn`, gdy gra potwierdzi. |
| `isPlayerSpawned(player)` | boolean | Czy postać jest w świecie. |
| `getServerMap()` | "valley"\|"oxbow"\|"backwood" | Mapa z `server.cfg`. |
| `setPlayerFeature(player, name, on)` | boolean | Włącza funkcję gry (HUD, bieg, ekwipunek ...) albo to cofa. Domyślnie wszystko wyłączone. Dzieje się w grze gracza, więc nie zatrzyma oszusta. |
| `getPlayerFeatures(player)` | mdmp.Feature[]\|false | Włączone funkcje gracza. |

Pola tabel:

- `spawnPlayer`, `place`: `{ x?: number, y?: number, z?: number, yaw?: number, map?: "valley"|"oxbow"|"backwood" }`

## Gracze

| Funkcja | Zwraca | Opis |
|---|---|---|
| `getPlayers()` | mdmp.Player[] | Wszyscy gracze na serwerze. |
| `isElement(value)` | boolean | Czy to gracz, który nadal jest na serwerze. |
| `getPlayerName(player)` | string\|false | Nick. |
| `getPlayerID(player)` | integer\|false | Krótki numer gracza (ten, który widzą inni). |
| `getPlayerPosition(player)` | number\|false, number, number | Ostatnie miejsce przyjęte przez serwer. |
| `getPlayerVelocity(player)` | number\|false, number, number | Prędkość (cm/s: vx, vy, vz), z jaką serwer ostatnio przyjął ruch; `false`, gdy gracza nigdzie nie ma. |
| `getPlayerRotation(player)` | number\|false | Obrót w stopniach. |
| `isPlayerReady(player)` | boolean | Czy ma już pliki zasobów. |
| `kickPlayer(player, [reason])` | boolean | Wyrzuca gracza. |

## Okna (RmlUi, [ui.md](ui.md)) i klawisze

| Funkcja | Zwraca | Opis |
|---|---|---|
| `showUI(player, file, [options])` | boolean | Pokazuje okno tego zasobu (`<file>` z meta.xml). `modal` domyślnie `true`; `auth = true`: akcje `login`/`register` idą do kont, a pola `password…` nigdy nie trafiają do skryptu. |
| `hideUI(player, file)` | boolean | Chowa okno. |
| `setUIData(player, file, data)` | boolean | Podmienia podane pola danych okna (do 256 KB jako JSON). |
| `bindKey(player, key, state, handler, ...)` | boolean | Klawisz gracza woła funkcję. Gdy okno przyjmuje pisanie, słychać tylko F1–F12. |
| `unbindKey(player, key, [state], [handler])` | boolean | Usuwa przypisanie. |

Pola tabel:

- `showUI`, `options`: `{ modal?: boolean, data?: table, auth?: boolean }`

## Ruch

| Funkcja | Zwraca | Opis |
|---|---|---|
| `setPlayerMovementLimits(player, limits)` | boolean | Limity ruchu (cm/s) i tryb kontroli (`enforce`, `log`, `off`). |
| `getPlayerMovementLimits(player)` | { speed: number, rise: number, fall: number, check: "enforce"\|"log"\|"off" }\|false | Obecne limity ruchu. |

Pola tabel:

- `setPlayerMovementLimits`, `limits`: `{ speed?: number, rise?: number, fall?: number, check?: "enforce"|"log"|"off" }`

## Statystyki i życie

| Funkcja | Zwraca | Opis |
|---|---|---|
| `setPlayerStat(player, name, value, [max])` | boolean | Statystyka gracza (np. zdrowie, głód), od 0 do `max`. Trzyma ją serwer. |
| `getPlayerStat(player, name)` | number\|false, number | Wartość i maksimum statystyki. |
| `killPlayer(player, [reason])` | boolean | Postać umiera (`onPlayerWasted`); wraca przez `spawnPlayer`. |
| `isPlayerDead(player)` | boolean | Czy postać nie żyje. |
| `setPlayerFrozen(player, frozen, [swing])` | boolean | Trzyma postać w miejscu (rozgląda się, ale nie chodzi i nie skacze), dopóki któryś zasób tak chce. Z `swing` macha przy tym narzędziem w ręce, jak w grze. To zachowanie gry gracza: co zależy od stania w miejscu, skrypt sprawdza sam. |
| `isPlayerFrozen(player)` | boolean | Czy któryś zasób trzyma postać w miejscu. |

## Walka

| Funkcja | Zwraca | Opis |
|---|---|---|
| `setPlayerWeapon(player, weapon)` | boolean | Uzbraja gracza (`false` rozbraja) do walki w czterech kierunkach: trzymany lewy przycisk myszy bierze zamach w stronę, w którą idzie mysz (prawo, lewo, góra: z góry, dół: pchnięcie), puszczony zadaje cios (nie wcześniej niż po `windup` ms zamachu i nie częściej niż `cooldown`; ląduje `strike` ms później); prawy podnosi broń do bloku po stronie, w którą poszła mysz. Łuk (`ranged` = prędkość strzały przy pełnym naciągu, cm/s; wtedy też `draw` i `cooldown`): trzymany przycisk naciąga, puszczony wypuszcza strzałę, jeśli naciąg trwał co najmniej `windup` ms (pełny po `draw` ms); strzałę leci i trafia serwer (opada jak prawdziwa, zachowuje ruch jeźdźca), zasób dostaje `onPlayerShoot` przed wystrzałem (`cancelEvent()` = brak strzały) i `onPlayerSwing` z trafieniem. Łuk nie blokuje. Kogo cios sięga, ustala serwer: przed atakującym, w łuku `angle` i zasięgu `reach`, tam gdzie atakujący go widział; ten zasób dostaje `onPlayerSwing`. Ile cios zabiera, decyduje skrypt. Znika z zasobem. |
| `getPlayerWeapon(player)` | mdmp.Weapon\|false | Broń gracza (`reach`, `angle`, `cooldown`, `targets`, `windup`, `strike`; łuk: też `ranged`, `draw`) albo `false`. |
| `isPlayerGuarding(player)` | boolean, mdmp.Blow? | Czy gracz trzyma teraz broń podniesioną do bloku, i po której stronie (`"right"`, `"left"`, `"overhead"`, `"thrust"`). |
| `stopPlayerSwing(player)` | boolean | Zamach albo puszczony cios, który jeszcze nie doszedł, kończy się bez trafienia (np. przerwany przyjętym ciosem); wszyscy obok widzą, jak broń opada. `false`: gracz nie robił ani jednego, ani drugiego. |
| `showPlayerHurt(player, [blocked], [amount])` | boolean | Postać gracza pokazuje trafienie: drgnięcie z gry albo (zablokowany) cios przyjęty na broń. Tylko obraz. |

## Wygląd, nick, przedmiot w ręce, kreator

| Funkcja | Zwraca | Opis |
|---|---|---|
| `setPlayerAppearance(player, look)` | boolean | Jak inni widzą postać (części mieszkańców gry albo twarz z kreatora). |
| `setPlayerCreator(player, creator, [camera])` | boolean | Pokazuje graczowi podgląd kreatora postaci z gry za oknami serwera; `false` chowa. |
| `getPlayerAppearance(player)` | mdmp.Appearance\|false | Ustawiony wygląd. |
| `setPlayerNametag(player, text, [options])` | boolean | Napis nad głową: tekst, kolor, zasięg widoczności. |
| `getPlayerNametag(player)` | string\|false, string, number | Napis, kolor i zasięg. |
| `setPlayerHeldItem(player, gameItem)` | boolean | Przedmiot z gry w ręce postaci: inni widzą model, własna postać wyciąga go jak w grze (tylko obraz). |
| `getPlayerHeldItem(player)` | string\|false | Przedmiot w ręce. |
| `setPlayerCarry(player, gameItem, [count])` | boolean | Przedmiot z gry na barku postaci (jedna sztuka, np. kłoda): inni widzą model na ramieniu i pozę z ręką na ładunku (tylko obraz). |
| `getPlayerCarry(player)` | string\|false, integer? | Przedmiot na barku i ile. |
| `setPlayerActivity(player, key)` | boolean | Co postać robi na oczach innych: animacja z gry po kluczu z [listy czynności](gamemode.md#czynności-widziane-przez-innych) (`"craft"`, `"sit_ground"`, `"emote_hello"`, ...). Zapętlona trwa do zmiany albo `false`; jednorazowa gra raz przy ustawieniu (żeby powtórzyć, ustaw `false` i znowu klucz). Tylko obraz. |
| `getPlayerActivity(player)` | mdmp.Activity\|false | Bieżąca czynność. |
| `setPlayerClothing(player, files)` | boolean | Własne modele serwera na ciele postaci (ubrania, zbroje): do 4 plików `.glb` tego zasobu (`<file>`), zrobionych w Blenderze na szablonie szkieletu ([clothes.md](clothes.md)); widzi je gracz i wszyscy, którzy go widzą. `false` albo `{}`: nic. Schodzą, gdy zasób się zatrzyma (tylko obraz). |
| `getPlayerClothing(player)` | string[]\|false | Pliki modeli na ciele postaci, jako ścieżki `zasób/plik`. |
| `setPlayerOutfit(player, items)` | boolean | Ubranie z gry na postaci, tak jak gra ubiera swoją postać: do 6 nazw przedmiotów gry (`"Shirt_A"`), każdy na swoim miejscu ciała (stopy, nogi, tułów, dłonie, kaptur, głowa), gołe ciało tam, gdzie nic nie ma. Zastępuje ubranie z `setPlayerAppearance` (głowa zostaje). `{}`: nagie ciało, `false`: znów ubranie z wyglądu. Widzi to gracz i wszyscy, którzy go widzą (tylko obraz). |
| `getPlayerOutfit(player)` | string[]\|false | Ubranie z gry na postaci (pusta tabela: nagie ciało); `false`, gdy postać nie jest tak ubrana. |

Pola tabel:

- `setPlayerNametag`, `options`: `{ color?: string, range?: number }`

## Postacie prowadzone przez serwer (NPC)

| Funkcja | Zwraca | Opis |
|---|---|---|
| `createNpc(name, x, y, z, [yaw], [dimension])` | mdmp.Player\|false, string? | Postać stojąca w świecie, którą gracze widzą jak gracza (imię nad głową, wygląd). Działają na niej `setPlayerAppearance`, `setPlayerNametag`, `setPlayerHeldItem`, `setPlayerCarry`, `setPlayerClothing`, `setPlayerOutfit`, `getPlayerPosition`; nie ma jej w `getPlayers()` i niczego nie słyszy. Znika z zasobem; najwyżej 200. |
| `destroyNpc(npc)` | boolean | Usuwa postać. |
| `isNpc(element)` | boolean | Czy to postać serwera, a nie gracz. |
| `getNpcs()` | mdmp.Player[] | Wszystkie postacie serwera (każdego zasobu). |
| `walkNpc(npc, x, y, z, [speed])` | boolean | Postać idzie prosto do punktu (140 – chód, 400 – bieg) i staje; `onNpcArrive` słyszy zasób, który ją zrobił. Z terenem mapy (`getGroundZ`) liczą się tylko x i y, a postać stoi na gruncie; bez niego wysokość jest podana, więc długą drogę tnij na krótkie. |
| `walkNpcTo(npc, x, y, [speed])` | boolean, string? | Postać sama szuka drogi po terenie mapy (`findPath`) i idzie nią, stojąc cały czas na gruncie; `onNpcArrive` po dojściu. Wymaga terenu mapy. |
| `getGroundZ(x, y)` | number\|false | Wysokość gruntu w tym miejscu albo `false` (serwer nie ma terenu tej mapy lub miejsce jest poza mapą). Stojąca postać jest 110 wyżej. |
| `setMapTerrain(resource, [pieces], [hideGame])` | boolean, string? | Własny teren mapy zamiast doliny gry: zasób z plikami `.glb` z edytora map, lista kawałków `{file, solid}` i czy schować świat gry. Gracze go pobierają i stawiają przed wejściem; serwer bierze swój grunt z `data/terrain/<zasób>.bin`. `setMapTerrain(false)` wraca do doliny. Zwraca `true` albo `false` i powód. |
| `editTerrain(stroke)` | boolean, string? | Jedno pociągnięcie pędzla po własnym terenie mapy, u wszystkich graczy i w gruncie serwera: `raise` podnosi (ujemne `amount` obniża), `flatten` wyrównuje do wysokości `amount`, `paint` maluje koło gruntem gry `ground`, `cover` pokrywa nim cały teren (`BirchGrass`, `BirchForest`, `MapleGrass`, `MapleForest`, `PineGrass`, `PineForest`, `Mud`, `Soil`, `PlowedSand`, `Sand`, `Snow_A`, `Snow_B`); promień 1–50 m. Zwraca `true` albo `false` i powód. |
| `setTerrainEdits(strokes)` | boolean, string? | Zastępuje wszystkie pociągnięcia podaną listą (cofanie, wczytanie z pliku); `{}` zostawia teren jak z kawałków. |
| `isWalkable(x, y)` | boolean | Czy da się tam stanąć: jest grunt, nie za stromo, nic nie stoi ani nie rośnie. `false` także bez terenu mapy. |
| `findPath(x1, y1, x2, y2)` | table[]\|false, string? | Droga z miejsca do miejsca po terenie mapy: lista `{x, y, z}` (cel ostatni), drogi są preferowane; miejsce, na którym nie da się stanąć, zostaje przesunięte do najbliższego dobrego (do 15 m). `false` i powód, gdy drogi nie ma. |
| `setNpcPosition(npc, x, y, z, [yaw])` | boolean | Postać od razu w tym miejscu, stoi. |
| `stopNpc(npc)` | boolean | Postać staje tam, gdzie jest. |
| `setNpcCreature(npc, key, [dead])` | boolean | Wszyscy widzą postać jako zwierzę z gry (`"doe"` – sarna, `"buck"` – jeleń, `"boar"` – dzik, `"hare"` – zając, `"wolf"` – wilk, `"horse"` – koń): idzie, kłusuje albo biegnie zależnie od prędkości, martwe leży na boku. Zamachy bronią (`onPlayerSwing`) trafiają je, póki żyje, w miarę jego wielkości. `false`: znów zwykła postać. Tylko obraz: co zwierzę robi, decyduje skrypt. |
| `getNpcCreature(npc)` | mdmp.Creature\|false, boolean | Jakim zwierzęciem jest postać i czy martwym; `false`, gdy nie jest zwierzęciem. |
| `mountPlayer(player, npc)` | boolean, string? | Gracz siada na postaci, która jest zwierzęciem do jazdy (`"horse"`), żywym i bez jeźdźca; wszyscy widzą go w siodle. Zwierzę idzie tam, gdzie jeździec, z jego prędkością; jeździec porusza się jak dotąd (o tym, że koń jest szybszy od człowieka, decydują limity ruchu: `setPlayerMovementLimits`). Zsiada przez `dismountPlayer`, przy śmierci, przy ponownym wejściu do świata, przy wyjściu i gdy zwierzę znika. Tylko obraz: kto może jeździć na czym, decyduje skrypt. |
| `dismountPlayer(player)` | boolean | Zdejmuje gracza z siodła; `false`, gdy na niczym nie siedział. |
| `getPlayerMount(player)` | mdmp.Player\|false | Postać, na której gracz siedzi, albo `false`. |
| `getNpcRider(npc)` | mdmp.Player\|false | Gracz, który siedzi na postaci, albo `false`. |

Pola tabel:

- `editTerrain`, `stroke`: `{ op: "raise"|"flatten"|"paint"|"cover", x: number?, y: number?, radius: number?, amount: number?, ground: string? }`
- `setTerrainEdits`, `strokes`: `{ op: "raise"|"flatten"|"paint"|"cover", x: number?, y: number?, radius: number?, amount: number?, ground: string? }[]`

## Świat: obiekty, strefy, budynki, zasoby świata, wymiary, czas

| Funkcja | Zwraca | Opis |
|---|---|---|
| `createWorldObject(x, y, z, [options])` | integer\|false | Miejsce w świecie ze znacznikiem i podpowiedzią `[E]` (`onPlayerInteract`). |
| `destroyWorldObject(id)` | boolean | Usuwa miejsce. |
| `createZone(x, y, z, radius, [options])` | integer\|false | Strefa: `onPlayerEnterZone` i `onPlayerLeaveZone`. |
| `destroyZone(id)` | boolean | Usuwa strefę. |
| `setWorldSeason(season, [weather], [day], [year])` | boolean | Pora roku i pogoda dla wszystkich (kalendarz świata). |
| `getWorldSeason()` | "spring"\|"summer"\|"autumn"\|"winter"\|false, integer?, integer?, integer? | Pora roku, pogoda, dzień i rok. |
| `setResourceKinds(kinds)` | boolean | Które warstwy drzew, roślin i kamieni świata gracze mogą zbierać (`onPlayerUseResource`). |
| `setResourceTaken(layer, x, y, [taken], [fell])` | boolean | Zabiera drzewo, roślinę lub kamień ze świata wszystkich graczy albo przywraca. Z `fell` drzewo zabierane teraz przewraca się przed tymi, którzy są obok. |
| `createBuilding(row, x, y, z, yaw, [built])` | integer\|false | Budynek z gry (wiersz `DT_ListOfBuildings`) u wszystkich, z tym, co już zbudowane (maska). |
| `setBuildingBuilt(id, built)` | boolean | Co z budynku jest zbudowane (bit 0 szkielet, bit 1 + s moduł w gnieździe s). |
| `destroyBuilding(id)` | boolean | Usuwa budynek. |
| `createFurniture(row, x, y, z, yaw)` | integer\|false | Mebel z gry (wiersz `DT_ListOfFurniture`) u wszystkich, taki jak zbudowany. |
| `destroyFurniture(id)` | boolean | Usuwa mebel. |
| `createField(x, y, z, across, along)` | integer\|false | Pole z gry u wszystkich: kwadraty 2 × 2 m wzdłuż osi świata, na początku niezaorane. |
| `setFieldSquare(id, square, state, [seed], [stage])` | boolean | Co jest teraz w kwadracie pola: stan, nasiono, etap rośliny. |
| `destroyField(id)` | boolean | Usuwa pole. |
| `setFieldPrompts(prompts)` | — | Co mówi klawisz `E` na kwadracie w każdym stanie; bez napisu nie da się o niego poprosić. |
| `setPlayerPlacing(player, row, [options])` | boolean | Gracz stawia budynek, mebel albo wytycza pole duchem z gry: odpowiedź `onPlayerPlace` albo `onPlayerPlaceCancel`. |
| `isPlayerInZone(player, zone)` | boolean | Czy gracz jest w strefie. |
| `setPlayerDimension(player, dimension)` | boolean | Wymiar gracza: widzi tylko swój. |
| `getPlayerDimension(player)` | integer\|false | Wymiar gracza. |
| `setWorldTime(hour, minute, [minutesPerDay])` | boolean | Czas doby dla wszystkich; `minutesPerDay` 0 zatrzymuje czas. |
| `getWorldTime()` | integer\|false, integer, number | Godzina, minuta i długość doby. |

Pola tabel:

- `createWorldObject`, `options`: `{ label?: string, prompt?: string, useRange?: number, showRange?: number, dimension?: integer, fallback?: boolean }`
- `createZone`, `options`: `{ dimension?: integer }`
- `setFieldPrompts`, `prompts`: `{ uncleared?: string, unploughed?: string, fertilized?: string, ploughed?: string, growing?: string, ready?: string }|false`
- `setPlayerPlacing`, `options`: `{ furniture?: boolean, terrainOnly?: boolean, field?: boolean }`

## Zasoby i ustawienia

| Funkcja | Zwraca | Opis |
|---|---|---|
| `getResourceName()` | string | Nazwa tego zasobu. |
| `call(resource, name, ...)` | any | Wywołuje funkcję eksportowaną przez inny zasób (argumenty i wyniki są kopiowane). |
| `get(name)` | number\|boolean\|string\|nil | Ustawienie zasobu (`meta.xml`, `server.cfg` albo konsola). |
| `set(name, value)` | boolean, string? | Zmienia ustawienie tego zasobu do zatrzymania serwera. |

## Czekanie (async)

| Funkcja | Zwraca | Opis |
|---|---|---|
| `async(body, ...)` | — | Uruchamia funkcję, która może czekać (`sleep`, `await`, `dbAwait`) bez zatrzymywania serwera. |
| `createPromise()` | mdmp.Promise, fun(...: any): boolean, fun(why: any): boolean | Obietnica i funkcje, które ją spełniają albo odrzucają. |
| `await(promise)` | any | Czeka na obietnicę (tylko w `async`). |
| `sleep(milliseconds)` | — | Czeka podaną liczbę milisekund (tylko w `async`). |

## JSON i pliki (`data/<zasób>/`)

| Funkcja | Zwraca | Opis |
|---|---|---|
| `toJSON(value)` | string | Wartość jako JSON. |
| `fromJSON(text)` | any, string? | JSON jako wartość. |
| `fileExists(path)` | boolean | Czy plik jest w `data/<zasób>/`. |
| `fileRead(path)` | string\|false, string? | Czyta plik. |
| `fileWrite(path, content)` | boolean, string? | Zapisuje plik (podmiana w jednym kroku; do 4 MB, razem 64 MB na zasób). |
| `fileDelete(path)` | boolean | Usuwa plik. |

## Baza danych skryptów (SQLite albo MariaDB, [database.md](database.md)); wartości tylko przez `?`

| Funkcja | Zwraca | Opis |
|---|---|---|
| `dbQuery(sql, [parameters], [callback])` | boolean | Jedno zapytanie SQL z parametrami; wynik w callbacku. |
| `dbBatch(statements, [callback])` | boolean | Kilka zapytań w jednej transakcji (wszystko albo nic). |
| `dbMigrate(steps, [callback])` | boolean | Tabele zasobu: krok n wykonuje się raz w życiu bazy. Nowe kroki dopisuj na końcu. |
| `dbAwait(sql, [parameters])` | mdmp.Row[], mdmp.QueryInfo | `dbQuery` w `async`: zwraca wiersze, błąd jako błąd Lua. |
| `dbBatchAwait(statements)` | mdmp.Row[], mdmp.QueryInfo | `dbBatch` w `async`. |
| `dbMigrateAwait(steps)` | mdmp.Row[], mdmp.QueryInfo | `dbMigrate` w `async`. |

Pola tabel:

- `dbBatch`, `statements`: `{ [1]: string, [2]?: any[] }[]`
- `dbBatchAwait`, `statements`: `{ [1]: string, [2]?: any[] }[]`

## Przedmioty i pojemniki

| Funkcja | Zwraca | Opis |
|---|---|---|
| `defineItem(name, [options])` | boolean | Typ przedmiotu: stos, waga w gramach, zużycie (`uses`), czy dostaje datę (`stamped`). |
| `setItemStamp(stamp)` | boolean | Data dla nowych przedmiotów z datą (np. dzień świata, do psucia się). |
| `getItemStamp()` | integer | Obecna data przedmiotów. |
| `createContainer(key, limits, [callback])` | boolean | Pojemnik (miejsca, udźwig) albo nowe limity istniejącego. |
| `getContainerItems(key, callback)` | boolean | Stosy w pojemniku i jego limity. |
| `countItems(item, callback)` | boolean | Ile sztuk przedmiotu jest we wszystkich pojemnikach. |
| `inventoryTransaction(operations, [statements], [callback])` | boolean | Operacje na przedmiotach (`add`, `remove`, `take`, `move`, `destroy`, `spend`) i zapytania SQL w jednej transakcji: wszystko albo nic. |

Pola tabel:

- `defineItem`, `options`: `{ stack?: integer, weight?: integer, uses?: integer, stamped?: boolean }`
- `createContainer`, `limits`: `{ slots: integer, capacity?: integer }`
- `inventoryTransaction`, `statements`: `{ [1]: string, [2]?: any[] }[]`

## Konta, uprawnienia, bany (skrypt nie widzi haseł)

| Funkcja | Zwraca | Opis |
|---|---|---|
| `getPlayerAccount(player)` | string\|false | Konto gracza. |
| `getAccountPlayer(account)` | mdmp.Player\|false | Gracz zalogowany na konto. |
| `logoutPlayer(player)` | boolean | Wylogowuje. |
| `hasPermission(player, permission)` | boolean | Uprawnienie z grup konta i `everyone` (gość nie ma żadnych). |
| `getPlayerGroups(player)` | string[] | Grupy konta gracza. |
| `addAccountGroup(account, group, [callback])` | boolean | Dodaje konto do grupy. |
| `removeAccountGroup(account, group, [callback])` | boolean | Usuwa konto z grupy. |
| `setGroupPermission(group, permission, allowed)` | boolean | Ustawia uprawnienie grupy (`admin.kick`, `admin.*`, `*`). |
| `getGroupPermissions(group)` | string[] | Uprawnienia grupy. |
| `banPlayer(player, minutes, reason, [options])` | boolean | Ban konta (i opcjonalnie adresu IP); 0 minut = na zawsze. |
| `banAccount(account, minutes, reason)` | boolean | Ban konta, także nieobecnego. |
| `unban(accountOrAddress)` | boolean | Zdejmuje ban. |
| `getBans()` | { account?: string, address?: string, reason?: string, author?: string, until_: integer }[] | Lista banów. |

Pola tabel:

- `banPlayer`, `options`: `{ address?: boolean }`

## Gamemode `rp`: co wywołać z własnego zasobu

Własny zasób dopisz do `<include resource="..." />` w `resources/rp/meta.xml`, a w jego `meta.xml` dodaj `<include>`
na zasoby, z których korzysta. Wywołania: `exports.rp_chat:notice(gracz, "tekst")`.

| Zasób | Funkcje | Co dają |
|---|---|---|
| `rp_characters` | `getCharacterName(g)`, `getCharacterId(g)`, `findPlayer(numer)`, `keyOfName(nazwisko)` | postać w świecie albo `false`; gracz po numerze z `/gracze` |
| | `respawn(g)`, `setStart(mapa, miejsce)`, `setNametagColor(g, "#rrggbb"\|nil)` | start postaci, kolor nicku |
| `rp_chat` | `notice(g, tekst [, "system"\|"faction"\|"admin"])`, `mayTalk(g, rodzaj, tekst)` | linia na czacie; czy wolno mówić (wyciszenia) |
| `rp_ui` | `setPlace(g, nazwa)`, `setTask(g, tekst)`, `setCalendar(tekst)` | napisy na HUD |
| `rp_inventory` | `describeItems()` | nazwy, wagi, narzędzia i odpowiedniki z gry wszystkich przedmiotów |
| | `stackWorth(stos)`, `stackState(stos)`, `heldItem(g)`, `showInHand(g, model\|false)` | stan stosów i przedmiot w ręce |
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
