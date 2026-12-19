# Lua i interfejs

Krótki spis wszystkich funkcji i zdarzeń: [lua-reference.md](lua-reference.md). Tu: jak działają.

Cały kod Lua działa na serwerze (Lua 5.5), w piaskownicy. Nazwy funkcji są w stylu MTA:SA.
Od czego zacząć: [przewodnik twórcy](creators.md). Podpowiedzi w edytorze: [definicje LuaLS](../sdk/README.md).

## Zasób

```
resources/nazwa/            a-z 0-9 _ -
  meta.xml
  main.lua
  ui/okno.rml
```

```xml
<meta>
    <script src="main.lua" />              <!-- zostaje na serwerze -->
    <file src="ui/okno.rml" />             <!-- pobierany przez graczy -->
    <include resource="inny" />            <!-- potrzebny: startuje wcześniej -->
    <export function="dajPieniadze" />     <!-- inne zasoby mogą ją wywołać -->
    <setting name="startMoney" value="100" />
</meta>
```

- `<meta autostart="false">` wyłącza automatyczny start.
- `<meta type="gamemode">` oznacza gamemode. Działa **jeden naraz**. Który, mówi `gamemode <nazwa>` w `server.cfg`;
  bez tej linii serwer uruchomi jedyny gamemode z autostartem, a gdy jest ich kilka, żadnego.
- Gamemode startuje po pozostałych zasobach. Nie można go dołączyć przez `<include>`.
- Zmiana gamemode'u (`gamemode <nazwa>`) zatrzymuje też zasoby, które stary dołączał przez `<include>`, mają
  `autostart="false"` i nikt inny ich nie potrzebuje. Przykład całego trybu: [`rp`](gamemode.md).
- Zasób bez `<script>` może mieć same pliki klienta: tak wygląda teren mapy z edytora ([własny teren mapy](#własny-teren-mapy)).
- Ścieżki: względne, małymi literami, bez `..`.
- Typy plików klienta: `rml rcss png jpg jpeg webp tga ttf otf` i `glb` (modele ubrań, [opis](clothes.md)); do 16 MB
  na plik, 1 GB i 4096 plików łącznie (klient 0.20.0-alpha przyjmuje najwyżej 256 MB).
- Pliki są wczytywane przy starcie zasobu. Po zmianie: `restart nazwa`; gracze online pobiorą tylko zmienione pliki.

**Zależności:** zatrzymanie zasobu zatrzymuje najpierw te, które go potrzebują. `restart` uruchamia je potem ponownie.
`<include>` zapewnia tylko kolejność i działanie; funkcje wywołuje się przez eksporty. Pętla zależności jest odrzucana.

### Konsola serwera

`resources`, `start`, `stop`, `restart <zasób>`, `refresh` (nowe, zmienione i usunięte foldery),
`gamemode <nazwa>` (zmiana gamemode'u), `set <zasób.nazwa> <wartość>`. `status` pokazuje, czy serwer nadąża
([ile udźwignie](capacity.md)).

## Piaskownica

| Jest | Nie ma |
|---|---|
| `assert error ipairs next pairs select tonumber tostring type pcall xpcall rawequal rawget rawlen rawset getmetatable setmetatable unpack` | `load loadstring dofile loadfile require collectgarbage` |
| `table string math utf8 coroutine`, z `os` tylko `time date clock difftime` | `io package debug`, reszta `os`, `string.dump` |

- Każdy zasób ma **własne** globalne zmienne i kopie bibliotek: podmiana `string.format` u jednego nie zmienia nic u innych.
- `setmetatable` odrzuca `__gc`. Metatabele tekstów i graczy są niedostępne.
- **Pamięć:** limit wspólny dla wszystkich skryptów (`lua_memory_mb`, domyślnie 256). Po przekroczeniu skrypt dostaje
  błąd „not enough memory”.
- **Czas:** kod działający bez przerwy dłużej niż `lua_watchdog_ms` (domyślnie 3000) jest przerywany. `pcall`,
  `xpcall`, korutyny ani `<close>` nie pozwalają go kontynuować.
- Z tego powodu: gdy strażnik przerywa skrypt, funkcja obsługi `xpcall` nie jest wywoływana, a `coroutine.close`
  odmawia zamknięcia korutyny zakończonej błędem. `coroutine.wrap` nie zamyka takiej korutyny sam.
- `table.insert` i `table.remove` nie działają na tabeli z własnym `__len`; `table.move` przenosi do 10 mln elementów.
- **Czego strażnik nie przerwie:** złośliwego wzorca w `string.find`, `match` i `gsub`. **Nigdy nie używaj tekstu od
  gracza jako wzorca** (szukaj z `string.find(s, x, 1, true)`).

Piaskownica chroni przed błędami i przed cudzymi zasobami. Zasób nadal może wyrzucać graczy i zmieniać grę, więc
instaluj tylko te, którym ufasz.

## Zdarzenia

`addEventHandler(nazwa, funkcja)`; słuchaczy może być wiele, wołani są w kolejności dodania.
W zdarzeniach graczy zmienna `source` to gracz. `removeEventHandler(nazwa [, funkcja])` usuwa tylko własne.

| Zdarzenie serwera | Argumenty | Uwagi |
|---|---|---|
| `onResourceStart` / `onResourceStop` | nazwa | tylko dla własnego zasobu |
| `onSettingChange` | nazwa, stara, nowa | tylko dla własnego zasobu |
| `onPlayerConnect` | nick, adres IP, wersja klienta, SHA-256 gry | zanim gracz wejdzie; `cancelEvent(powód)` go nie wpuszcza. `source` brak. Bot i program podglądu mają pusty skrót gry. [Wersje gry](game-versions.md) |
| `onPlayerJoin` | | pliki UI jeszcze mogą się pobierać |
| `onPlayerReady` | | w **każdym zasobie** raz dla każdego gracza, gdy ma on pliki tego zasobu; po restarcie zasobu także dla graczy, którzy już są |
| `onPlayerSpawn` | mapa | gracz jest w świecie tam, gdzie kazał ostatni `spawnPlayer` |
| `onPlayerQuit` | powód | gracz jeszcze istnieje |
| `onPlayerUIEvent` | plik, akcja, wartości | tylko zasób, który pokazał dokument |
| `onPlayerWasted` | powód | postać umarła ([statystyki i śmierć](#statystyki-i-śmierć)) |
| `onPlayerMoveViolation` | rodzaj, ile, ile wolno, czy będzie korekta | [sprawdzanie ruchu](#sprawdzanie-ruchu); `cancelEvent()` przepuszcza ruch |
| `onPlayerInteract` | numer obiektu | gracz użył Twojego obiektu świata i **wolno mu było** ([świat](#świat-obiekty-strefy-wymiary-i-czas)) |
| `onPlayerUseResource` | warstwa, x, y, z | gracz prosi o drzewo, roślinę lub kamień z Twojej listy, stojąc przy nim ([zasoby świata gry](#zasoby-świata-gry)) |
| `onPlayerPlace` | nazwa, x, y, z, obrót [, wszerz, wzdłuż] | gracz postawił duchem gry to, o co prosiłeś ([budynki](#budynki), [pola](#pola)) |
| `onPlayerPlaceCancel` | nazwa | ... albo z tego zrezygnował (także gdy zginął) |
| `onPlayerEnterZone`, `onPlayerLeaveZone` | numer strefy | wejście i wyjście z Twojej strefy |

Restart zasobu odtwarza jego świat: okna i włączone przez niego funkcje gry znikają razem ze starą kopią, a nowa
dostaje `onPlayerReady` dla każdego gracza i może je przywrócić. Gracze, którzy są w świecie, w nim zostają
(`isPlayerSpawned`).

### Własne zdarzenia i weta

```lua
-- zasób sklepu
addEvent("shop:buy")
if triggerEvent("shop:buy", player, "bread", 2) then
    -- nikt nie zawetował
end

-- dowolny inny zasób
addEventHandler("shop:buy", function(item, count)
    if item == "bread" and not hasPermit(source) then cancelEvent("potrzebne pozwolenie") end
end)
```

- `triggerEvent(nazwa, gracz|nil, ...)` zwraca `true`, a po `cancelEvent(powód)` `false, powód`.
- Zdarzenie musi być wcześniej zgłoszone przez `addEvent`. Zdarzeń serwera nie można udawać.
- Każdy słuchacz dostaje **własną kopię** argumentów. `wasEventCancelled()` i `getCancelReason()` mówią, czy ktoś
  przed nim zawetował.

## Wejście do świata i zasady klienta

Serwer wpuszcza graczy tylko, gdy działa gamemode. **Pusty gamemode nic nie daje:** żadnych funkcji gry, okien,
wejścia do świata ani czatu. Wszystko włącza skrypt ([przykład](../server/resources/welcome/main.lua)):

```lua
addEventHandler("onPlayerReady", function()
    setPlayerFeature(source, "sprint", true)
    if not isPlayerSpawned(source) then
        spawnPlayer(source, { x = 39419, y = 12047, z = 6840, yaw = 180 })  -- bez miejsca: start nowej gry
    end
end)
```

| Funkcja | Wynik |
|---|---|
| `spawnPlayer(g [, { x=, y=, z=, yaw=, map= }])` | każe klientowi być w tym miejscu (gdy coś tam stoi, np. teren leży wyżej, gra próbuje do 3 m wyżej); `x y z` razem albo wcale, `map` domyślnie z `server.cfg`. `onPlayerSpawn`, gdy tam jest |
| `isPlayerSpawned(g)` | czy jest w świecie |
| `getServerMap()` | mapa z `server.cfg` |
| `setPlayerFeature(g, nazwa, true\|false)` | włącza [funkcję gry](#funkcje-gry) dla gracza albo cofa to. Domyślnie **wszystko wyłączone**. Funkcja działa, dopóki trzyma ją którykolwiek zasób |
| `getPlayerFeatures(g)` | włączone nazwy |
| `executeCommand(g, tekst)` | uruchamia komendę tak, jakby gracz ją wpisał (`"/kick 2 bo tak"`, ukośnik niekonieczny, najwyżej 256 słów); `false`, gdy nie ma takiej komendy |

### Funkcje gry

| Nazwa | Włącza | Uwagi |
|---|---|---|
| `hud` | HUD gry i jego powiadomienia (np. o odkryciu miejsca) | |
| `sprint` | bieg | |
| `inventory` | ekwipunek i całą księgę (mapa, umiejętności, dziennik) oraz podnoszenie | wyłączony: ekwipunek gry jest opróżniany; otwartą księgę można jeszcze zamknąć |
| `interaction` | klawisz interakcji `E`: drzwi, pojemniki, warsztaty, zbieranie | przedmiotów z ziemi nie da się wziąć bez `inventory` |
| `building` | menu tworzenia i budowania (`Q`) | |
| `combat` | uderzanie i blok myszą | |
| `pause` | pauzę gry (menu pod `Esc`, księga) | bez niej pauza jest zdejmowana |
| `npcs` | mieszkańców, bandytów i kupców gry | działa **od następnego wczytania świata** (ustaw przed `spawnPlayer`, albo przy zmianie mapy) |
| `animals` | zwierzęta dzikie i gospodarskie | gospodarskie od następnego wczytania świata |
| `uierrors` | nie funkcję gry, tylko [listę błędów okien](ui.md#błędy-okien) na ekranie gracza | dla autorów okien |

To wszystko dzieje się w grze gracza, więc **nie zatrzyma oszusta**: o ekwipunku, NPC i świecie będzie decydował serwer
(M9–M11). Zawsze zablokowane, bez nazwy na liście: zapis i wczytywanie, filmy i intro, zadania i samouczki, cheaty,
tryb foto, ustawienia świata gry, „Odblokuj postać” i koło gestów (`B`).

**Czatu nie ma w rdzeniu.** Czat to okno gamemode'u: pokazuje wiadomości (`setUIData`), a to, co gracz wpisze
(`onPlayerUIEvent`), rozsyła albo oddaje komendom przez `executeCommand`. Taki czat powstanie w przykładowym gamemode
`rp` (M7).

## Klawisze

```lua
local function przelacz(gracz, klawisz, stan)  -- stan: "down" albo "up"
    ...
end
bindKey(gracz, "f2", "down", przelacz)          -- "down", "up" albo "both"; dalsze argumenty trafią do funkcji
unbindKey(gracz, "f2")                          -- albo z "down" i z funkcją: tylko takie
```

| Funkcja | Wynik |
|---|---|
| `bindKey(g, klawisz, "down"\|"up"\|"both", fn, ...)` | `fn(gracz, klawisz, "down"\|"up", ...)`; `true`, albo `false`, gdy gracz wyszedł |
| `unbindKey(g, klawisz [, stan [, fn]])` | czy ten zasób miał takie przypisanie |

- **Klawisze:** `a`–`z`, `0`–`9`, `f1`–`f9`, `f11`, `f12`, `enter`, `tab`, `space`, `backspace`, `insert`, `delete`,
  `home`, `end`, `pgup`, `pgdn`, `arrow_l`, `arrow_u`, `arrow_r`, `arrow_d`, `num_0`–`num_9`. `Esc` (menu gry) i `F10`
  (wyjście awaryjne z okien) należą do gracza. Myszy i pada tu nie ma.
- **Gra też dostaje klawisz**: `bindKey` tylko słucha. Czy gra coś nim zrobi, decydują [funkcje gry](#funkcje-gry).
- Gdy okno modalne przyjmuje pisanie, słychać tylko `f1`–`f12`: pozostałe klawisze są wpisywane w okno. Dlatego okno
  da się zamknąć tym samym klawiszem `F`, który je otworzył, a czat otwierany `t` nie otworzy się od litery w polu.
- Klient mówi tylko o klawiszach, które któryś zasób przypisał. Przytrzymanie to jedno naciśnięcie.
- Przypisania należą do zasobu: znikają, gdy zostaje zatrzymany albo gracz wychodzi. Po restarcie przypisz je znowu
  (`onPlayerReady`). Najwyżej 10 000 na zasób.
- Zmodyfikowany klient może przysłać dowolne naciśnięcia: sprawdzaj w funkcji, czy graczowi wolno.

## Statystyki i śmierć

```lua
setPlayerStat(gracz, "health", 80, 100)       -- wartość i (opcjonalnie) maksimum
local zdrowie, max = getPlayerStat(gracz, "health")   -- false, gdy takiej nie ma
if zdrowie <= 0 then killPlayer(gracz, "upadek") end  -- onPlayerWasted("upadek")
-- później: spawnPlayer(gracz, miejsce)        -- postać znów żyje
```

| Funkcja | Wynik |
|---|---|
| `setPlayerStat(g, nazwa, wartość [, max])` | wartość przycięta do 0..max (podanego, poprzedniego albo 100). Nazwa: 1–32 znaki `a-z 0-9 _`; najwyżej 64 na gracza |
| `getPlayerStat(g, nazwa)` | `wartość, max` albo `false` |
| `killPlayer(g [, powód])` | `false`, gdy gracz nie jest w świecie (ani w drodze do niego) albo już nie żyje |
| `isPlayerDead(g)` | |

Liczby trzyma **serwer**: zmiana w pamięci gry niczego tu nie zmienia. Znaczą tyle, ile nada im skrypt, i zostają,
dopóki gracz jest na serwerze, także przez restarty zasobów. Na stałe zapisuje je skrypt (np. w bazie, jak
[`rp_needs`](gamemode.md#potrzeby-i-śmierć)). Martwa postać leży, nie rusza się i inni jej nie widzą; wraca
`spawnPlayer`.

## Trzymanie w miejscu

```lua
setPlayerFrozen(gracz, true, true)   -- np. na czas ścinania drzewa: stoi i macha tym, co ma w ręce
setPlayerFrozen(gracz, false)
```

| Funkcja | Wynik |
|---|---|
| `setPlayerFrozen(g, trzymać [, macha])` | `false`, gdy gracz wyszedł; `macha`: postać uderza narzędziem z ręki (najpierw `setPlayerHeldItem`) |
| `isPlayerFrozen(g)` | czy któryś zasób trzyma postać |

Postać stoi, dopóki chce tego **którykolwiek** zasób: każdy puszcza tylko swoje, a zatrzymanie zasobu puszcza je samo.
Gracz dalej się rozgląda i obsługuje okna, ale nie chodzi i nie skacze. To zachowanie **jego gry**; serwer pozycji
przez to nie sprawdza, więc co zależy od stania w miejscu (praca przy drzewie), skrypt sprawdza sam. Machanie to
cios z samej gry (z dźwiękiem), powtarzany, dopóki któryś zasób go chce; nic nie niszczy i nie widzą go inni.
Przykład: [`rp_ui`](gamemode.md) i jego pasek pracy.

## Walka

```lua
-- miecz w ręce: trzymany lewy przycisk myszy bierze zamach w stronę, w którą idzie mysz, puszczony zadaje cios;
-- prawy podnosi miecz do bloku po stronie, w którą poszła mysz
setPlayerWeapon(gracz, { reach = 150, angle = 120, cooldown = 900, targets = 3, windup = 350, strike = 250 })
addEventHandler("onPlayerSwing", function(trafieni, kierunek, zamachMs)
    for _, t in ipairs(trafieni) do   -- najbliżsi najpierw
        local ile = t.blocked and 2 or (kierunek == "overhead" and 36 or 30)
        setPlayerStat(t.player, "health", getPlayerStat(t.player, "health") - ile)
        showPlayerHurt(t.player, t.blocked, ile)
        if not t.blocked then stopPlayerSwing(t.player) end   -- trafiony traci swój zamach
    end
end)
```

| Funkcja | Wynik |
|---|---|
| `setPlayerWeapon(g, { reach, angle, cooldown [, targets] [, windup] [, strike] } \| false)` | `false`, gdy gracz wyszedł; zły argument to błąd. `reach` w cm (do 500), `angle` w stopniach (1–360), `cooldown` w ms (200–10 000), `targets` 1–8 (domyślnie 1), `windup` – najkrótszy zamach w ms (0–3000, domyślnie 0), `strike` – od puszczenia do trafienia w ms (0–1000, domyślnie 0) |
| `getPlayerWeapon(g)` | `{ reach, angle, cooldown, targets, windup, strike }` albo `false` |
| `isPlayerGuarding(g)` | `true, strona` (`"right"`, `"left"`, `"overhead"`, `"thrust"`), gdy trzyma broń do bloku; inaczej `false` |
| `stopPlayerSwing(g)` | przerywa zamach albo puszczony cios, który jeszcze nie doszedł; `false`, gdy nie było czego |
| `showPlayerHurt(g [, zablokowany [, ile]])` | `false`, gdy gracz wyszedł; postać pokazuje trafienie (tylko obraz) |

`onPlayerSwing(trafieni, kierunek, zamachMs)`: cios `source` bronią, którą dał mu **ten** zasób, właśnie doszedł;
`trafieni` to `{ { player =, distance = cm, blocked = true|false }, ... }`, najbliżsi najpierw (pusta tabela, gdy nikogo
nie sięgnął); `kierunek` to `"right"`, `"left"`, `"overhead"` albo `"thrust"`, a `zamachMs` – jak długo trwał zamach.

Walka idzie w czterech kierunkach. Zamach widzą wszyscy obok, więc można się przygotować: blok trzymany **po lewej**
(tak, jak widzi to broniący się) zatrzymuje cios **z prawej** atakującego, po prawej – cios z lewej, podniesiony nad
głowę – cios z góry, opuszczony – pchnięcie. Blok po złej stronie albo plecami do atakującego nie liczy się
(`blocked = false`). Podniesienie bloku w trakcie zamachu to zwód: zamach przepada bez ciosu. Kogo cios sięga, ustala
serwer z położeń, które sam przyjął, także tam, gdzie atakujący widział innych chwilę wcześniej
([protokół](protocol.md#walka)); od klienta przychodzi tylko kierunek i chwila, w której puścił przycisk. Ile cios zabiera, pancerz, blok, zużycie
broni i śmierć to sprawa skryptu (np. [`rp_combat`](gamemode.md#walka)). Broń znika, gdy zasób się zatrzyma; martwy
gracz nie macha i nie jest trafiany.

## Konie i strzały

```lua
-- łuk: trzymany lewy przycisk naciąga, puszczony wypuszcza strzałę; tor liczy serwer
setPlayerWeapon(gracz, { ranged = 4500, draw = 1200, windup = 350, cooldown = 1200, reach = 200, angle = 25 })
addEventHandler("onPlayerShoot", function(naciag)          -- 0..1; cancelEvent() = nie ma strzały (zabrakło ich)
    if iloscStrzal[source] <= 0 then cancelEvent() end
end)
addEventHandler("onPlayerSwing", function(trafieni, kierunek, zamachMs, strzal, naciag, predkosc)
    -- strzal == true: to strzała; naciag 0..1, predkosc cm/s (strzały razem z ruchem jeźdźca)
end)

-- koń: postać serwera, którą wszyscy widzą jako konia z gry; jeździec siedzi w siodle
local kon = createNpc("Gniady", x, y, z, yaw)
setNpcCreature(kon, "horse")
mountPlayer(gracz, kon)       -- koń idzie tam, gdzie jeździec
dismountPlayer(gracz)
```

| Funkcja | Wynik |
|---|---|
| `setPlayerWeapon(g, { ranged = cm/s, draw = ms, windup = ms, cooldown = ms, ... })` | uzbraja do łuku: `ranged` to prędkość strzały przy pełnym naciągu (500–12000), `draw` – po ilu ms naciąg jest pełny, `windup` – najkrótszy naciąg, który wypuszcza strzałę. Zasięg i kąt (`reach`, `angle`) służą do trafienia strzałą we wroga; strzała opada (980 cm/s²) i ginie po wbiciu się w teren lub trafieniu. `arrows` – ile strzał ma gracz: przy 0 łuku nie da się naciągnąć (bez tego pola: bez ograniczeń po stronie klienta) |
| `mountPlayer(g, npc)` | `true` albo `false, powód`: gracz siada na żywym zwierzęciu do jazdy (`"horse"`) bez jeźdźca; wszyscy widzą go w siodle z animacjami jeźdźca z gry |
| `dismountPlayer(g)` | `false`, gdy nie siedział na niczym |
| `getPlayerMount(g)` | postać (NPC), na której siedzi, albo `false` |
| `getNpcRider(npc)` | gracz na nim albo `false` |
| `getPlayerVelocity(g)` | `vx, vy, vz` w cm/s, z jaką serwer ostatnio przyjął ruch (do ciosu z konia) |

`onPlayerShoot(naciag)`: łuk **tego** zasobu został puszczony; `cancelEvent()` zabiera strzałę. Potem lecąca strzała
przychodzi do `onPlayerSwing` z `trafieni`, a ten, kogo trafiła, jest `blocked`, jeśli broniąc się przodem do strzelca
trzymał blok. Zwierzę i koń to NPC, więc w `trafieni` jest ich `player`: o tym, czy zabierze życie, decyduje skrypt
(przykład: [`rp_combat`](gamemode.md#łuk) i [`rp_riding`](gamemode.md#koń)). Jeździec zsiada przy śmierci, przy
ponownym wejściu do świata, przy wyjściu i gdy koń znika. O tym, że koń jest szybszy od człowieka, decydują limity
ruchu (`setPlayerMovementLimits`).

## Wygląd, nick i przedmiot w ręce

Jak gracza widzą **inni** (przedmiot w ręce widzi też on sam):

```lua
setPlayerAppearance(gracz, { body = "female", head = 1, hair = 2, torso = 0, legs = 0, feet = 0 })
setPlayerNametag(gracz, "Jan Kowalski", { color = "#7ab4ff", range = 1500 })
setPlayerHeldItem(gracz, "StoneAxe")          -- false: nic w ręce
setPlayerCarry(gracz, "log")                  -- kłoda na barku; false: nic
setPlayerClothing(gracz, { "models/kirys.glb" })  -- własne modele na ciele; false: nic
setPlayerOutfit(gracz, { "Shirt_A", "Pants", "SimpleShoes" })  -- ubrania z gry na ciele; false: zwykły wygląd
```

| Funkcja | Wynik |
|---|---|
| `setPlayerAppearance(g, wygląd \| false)` | `body` to `"male"` (domyślnie) albo `"female"`; `head`, `torso`, `legs`, `feet`, `hat`, `neck`, `hair` to numery modułów 0–63 albo `false` (nic). `creator`: twarz z [kreatora gry](#kreator-postaci), zamiast `head` i `hair` (te zostają dla gry, która jej nie pokaże). `false` zamiast tabeli: klient pokazuje swój zwykły wygląd (kopię lokalnej postaci) |
| `getPlayerAppearance(g)` | taka tabela (bez pustych części) albo `false` |
| `setPlayerNametag(g, tekst \| false [, { color, range }])` | napis nad głową, do 64 bajtów; `color` `"#rrggbb"`, `range` 0–10000 cm (domyślnie 1500) |
| `getPlayerNametag(g)` | `tekst, "#rrggbb", zasięg` albo `false` |
| `setPlayerHeldItem(g, nazwa \| false)` | nazwa wiersza z tabeli przedmiotów gry (`DT_ListOfItems`, np. `StoneAxe`, `SimpleTorch`, `RyeBread`): litery, cyfry i `_`, do 64 |
| `getPlayerHeldItem(g)` | nazwa albo `false` |
| `setPlayerCarry(g, nazwa \| false [, ile])` | co postać niesie na barku: `ile` to 1 (domyślnie 1; więcej nie mieści się w ręce), nazwa jak wyżej (kłoda to `log`). Inni widzą model na ramieniu i postać z ręką przytrzymującą ładunek; własny ekran nie widzi własnego ciała, więc nosi go tylko dla oka innych. To tylko obraz: ciężar i zakaz biegu oraz pracy to zasady skryptu (`setPlayerMovementLimits`, `setPlayerFeature`) |
| `getPlayerCarry(g)` | `nazwa, ile` albo `false` |
| `setPlayerClothing(g, { plik, ... } \| false)` | własne modele serwera na ciele (ubrania, zbroje), rysowane w tej kolejności: do 4 plików `.glb` spośród `<file>` tego zasobu, zrobionych w Blenderze na szablonie szkieletu postaci ([ubrania i zbroje](clothes.md)). Widzi je gracz (w trzeciej osobie) i każdy, kto go widzi. Schodzą, gdy zasób się zatrzyma. To tylko obraz |
| `getPlayerClothing(g)` | tabela ścieżek `"zasób/plik.glb"` (pusta: nic) albo `false`, gdy gracza nie ma |
| `setPlayerOutfit(g, { wiersz, ... } \| false)` | ubrania z gry na ciele, jak w singlu: do 6 wierszy tabeli przedmiotów gry (`DT_ListOfItems`, np. `Shirt_A`, `Pants`, `SimpleShoes`, `IronArmour`), każdy raz. Miejsce na ciele bierze się z przedmiotu; czego nie ma, jest gołe (pusta tabela: same majtki). Własna postać nosi je w ekwipunku gry (widać je też w pierwszej osobie), inni widzą je zamiast modułów mieszkańców. `false`: zwykły wygląd. To tylko obraz: ochrona i waga to zasady skryptu |
| `getPlayerOutfit(g)` | tabela wierszy albo `false` (zwykły wygląd albo gracza nie ma) |

Numery modułów to pozycje w wierszach `Male` i `Female` tabeli mieszkańców gry (`DT_NPCMeshesGen`; eksport:
[`tools/export_data.py`](../tools/export_data.py)). Numer spoza tabeli albo pusty wpis nic nie pokazuje. Serwer nie
zna tych tabel: nazwy i numery sprawdza dopiero gra widza, a czego nie ma, tego nie pokazuje (wpis w jego
`client.log`). Przedmiot w ręce to **tylko obraz**: nie ma go w żadnym pojemniku i nic nim nie można zrobić.
**Własna postać** dostaje go tak, jak wyjmuje się go w grze: klient kładzie jedną sztukę do pustego ekwipunku gry,
przypina do pierwszego szybkiego slotu i wyciąga animacją gry, a przy zmianie chowa i zabiera. Lewy przycisk
(uderzenie) i klawisze slotów gry są zablokowane. Przy włączonej funkcji `inventory` klient własnej ręki nie rusza.
Wygląd zostaje, dopóki gracz jest na serwerze, także przez restarty zasobów; na stałe zapisuje go skrypt.
Przykład: [`rp_characters`](gamemode.md#wygląd-i-nick).

## Kreator postaci

```lua
setPlayerCreator(gracz, { body = "female", age = 30, hair = 4, hairColor = 9 }, "head")
setPlayerCreator(gracz, false)
```

| Funkcja | Wynik |
|---|---|
| `setPlayerCreator(g, wybory \| false [, kamera])` | na ekranie gracza podgląd z **kreatora samej gry**: postać na ciemnym tle po lewej, a okna serwera nad nim. `kamera`: `"body"` (domyślnie), `"head"`, `"hair"`, `"eyes"`, `"nose"`, `"mouth"`, `"ears"`. `false` zdejmuje podgląd; znika też, gdy zasób staje. `false` jako wynik: gracz wyszedł |

`wybory` to `body` i dowolne z liczb: `age` (18–100; gra pokazuje 18–60), `skinColor`, `skinType`, `face`, `eyes`,
`nose`, `mouth`, `ears`, `iris`, `secondIris`, `eyebrows`, `eyebrowsColor`, `hair`, `hairColor`, `beard`,
`beardColor`, `scars`, `moles`, `freckles`, `eyeMakeup`, `eyeMakeupColor`, `lipsMakeup`, `lipsMakeupColor` (0–63),
`scarsIntensity`, `molesIntensity`, `frecklesIntensity`, `eyeMakeupIntensity`, `lipsMakeupIntensity` (dziesiąte,
0–10), `scarsFlipped` (0–1) i `voice` (0–15; gra ma trzy głosy na ciało). Brak liczby to 0, a wieku 18.

Ile wyborów naprawdę ma każde ciało, serwer nie wie: to dane gry. Zakresy zmierzone w grze 2.7.0.5, bez fryzur
i brody z płatnych dodatków, są w [`looks.lua`](../server/resources/rp_characters/looks.lua). **Wygląd postaci
należy do serwera**: w kreatorze gry wybiera się nic, klient dostaje tylko to, co pokazać, a jego przycisk
„Akceptuj” jest zablokowany. Postać obraca się po przeciągnięciu myszą tam, gdzie nie ma okna.

**U innych graczy** (`setPlayerAppearance` z `creator`) klient na chwilę tworzy ukryty renderer kreatora daleko pod
światem, daje mu te wybory, kopiuje z niego głowę, fryzurę i zarost razem z materiałami na postać z modułów
mieszkańców, a renderer usuwa. Gdyby się nie udało, zostają `head` i `hair`. Nie przenoszą się **kształty oczu,
nosa, ust i uszu** (gra robi je animacją, której cudza postać nie ma). Ręce i ciało są z mieszkańców, więc ich odcień
może być inny niż twarzy, a włosy mogą wystawać spod czapki.

## Świat: obiekty, strefy, wymiary i czas

```lua
local studnia = createWorldObject(39700, 11560, 6760,
    { label = "Studnia", prompt = "Nabierz wody", useRange = 250, showRange = 5000 })
addEventHandler("onPlayerInteract", function(obiekt)
    if obiekt == studnia then outputServerLog(getPlayerName(source) .. " nabiera wody") end
end)

local rynek = createZone(39419, 12047, 6796, 2500)
addEventHandler("onPlayerEnterZone", function(strefa) --[[ ... ]] end)

setWorldTime(8, 0, 48)          -- 8:00, doba trwa 48 prawdziwych minut (0 = czas stoi)
setPlayerDimension(gracz, 3)    -- widzi i dosięga tylko tego, co w wymiarze 3
```

| Funkcja | Wynik |
|---|---|
| `createWorldObject(x, y, z [, { label, prompt, useRange, showRange, dimension, fallback }])` | numer (nigdy nie dany drugi raz) albo `false`, gdy obiektów jest za dużo (20 000). `showRange` 0–20000 (domyślnie 3000), `useRange` 0–1000 (domyślnie 250, 0 = nie do użycia), `label` i `prompt` do 64 bajtów, `dimension` domyślnie 0; `fallback = true`: `E` wybiera to miejsce tylko, gdy w zasięgu nie ma innego |
| `destroyWorldObject(numer)` | tylko obiekt tego zasobu |
| `createZone(x, y, z, promień [, { dimension }])` | numer; kula; bez `dimension` we wszystkich wymiarach |
| `destroyZone(numer)`, `isPlayerInZone(gracz, numer)` | |
| `setPlayerDimension(gracz, 0–65535)`, `getPlayerDimension(gracz)` | |
| `setWorldTime(godzina, minuta [, minuty_na_dobę])` | 0 = czas stoi, od 0,4; bez trzeciego: tempo zostaje (na początku stoi) |
| `getWorldTime()` | `godzina, minuta, minuty_na_dobę` albo `false`, gdy nikt nie ustawił czasu |
| `setWorldSeason(pora [, pogoda [, dzień [, rok]]])` | `"spring"`, `"summer"`, `"autumn"` albo `"winter"`; pogoda to numer rodzaju dnia tej pory w grze (0–15, domyślnie 0, bez deszczu); dzień pory 1–1000 i rok 1–10000 (domyślnie 1). `setWorldSeason(false)` oddaje grze jej własny kalendarz |
| `getWorldSeason()` | `pora, pogoda, dzień, rok` albo `false`, gdy nikt jej nie ustawił |

**Kalendarz.** Serwer sam go nie liczy: dni, pory i pogoda to zasady gamemode'u (w Roleplay robi to `rp_world`). Gra
każdego gracza pokazuje podaną porę i rodzaj dnia (śnieg, liście, chmury, deszcz). Kalendarz znika razem z zasobem,
który go ustawił.

**Obiekty.** Gracz dowiaduje się o obiektach swojego wymiaru w zasięgu `showRange` (do 64 najbliższych) i widzi nad
nimi znacznik z `label`. Przy obiekcie z `prompt`, w zasięgu `useRange`, widzi „[E] *prompt*”. Po `E` klient tylko
**prosi**. Skrypt dostaje `onPlayerInteract` dopiero, gdy serwer sprawdzi:

- postać jest w świecie, żyje i jej ruch nie jest właśnie korygowany;
- serwer sam wcześniej powiedział graczowi o tym obiekcie i jest on w jego wymiarze;
- odległość od **ostatniego przyjętego przez serwer** położenia to najwyżej `useRange` + 1 m (gra gracza może być
  o ułamek sekundy z przodu);
- najwyżej 5 próśb na sekundę (10 naraz), a ten sam obiekt najwyżej raz na pół sekundy.

Odrzucone prośby serwer zapisuje w logu (najwyżej raz na minutę dla gracza). Czy temu graczowi wolno, sprawdza skrypt.

**Strefy** liczą się pięć razy na sekundę z przyjętych położeń żywych postaci w świecie. Wyjście z gry i usunięcie
strefy nie wywołują `onPlayerLeaveZone`.

**Wymiar** dzieli graczy (nie widzą się), obiekty i strefy. Czat i przekazywanie rzeczy w `rp` też go sprawdzają.

**Czas** jest jeden dla wszystkich: klient trzyma zegar gry na czasie serwera (godzina i minuta; dzień i pora roku
zostają z gry każdego gracza). Dopóki żaden skrypt nie ustawi czasu, każda gra ma swój.

Obiekty, strefy i czas należą do zasobu i znikają razem z nim.

## Postacie serwera (NPC)

Serwer nie ma gry, więc nie liczy ich sztucznej inteligencji; za to może **prowadzić postać jak gracza**: stoi w świecie,
ma imię nad głową, wygląd, przedmiot w ręce i na barku, a inni widzą ją tak samo jak gracza (płynny ruch, ubranie
z kreatora). Co robi, mówi skrypt.

```lua
local kowal = createNpc("Kowal Jan", 39500, 12100, 6796, 90)   -- imię jak gracza; zajęte imię (też gracza) = false, powód
exports.rp_characters:dress(kowal, { body = "male", creator = { age = 45 } })
setPlayerNametag(kowal, "Kowal Jan", { color = "#c9b27c", range = 1500 })
walkNpc(kowal, 39560, 12100, 6796, 120)   -- prosto, 140 cm/s to chód, 400 bieg; potem stoi
addEventHandler("onNpcArrive", function() print(getPlayerName(source) .. " doszedł") end)
```

- `createNpc`, `destroyNpc`, `walkNpc`, `setNpcPosition`, `stopNpc`, `isNpc`, `getNpcs`; do wyglądu, nicku, ręki,
  barku i pozycji służą te same funkcje co dla graczy (`setPlayerAppearance`, `setPlayerNametag`, `setPlayerHeldItem`,
  `setPlayerCarry`, `getPlayerPosition`, `getPlayerName`).
- Nie ma ich w `getPlayers()`, nie dostają zdarzeń graczy i niczego nie słyszą; najwyżej 200. Znikają razem
  z zasobem, który je zrobił.
- `onNpcArrive` (źródło: postać) słyszy tylko zasób, który ją zrobił.
- **Teren:** bez [terenu mapy](#teren-mapy) postać idzie **po prostej przez podane wysokości** (długą drogę tnij na
  krótkie odcinki). Z terenem: `walkNpcTo` sama szuka drogi, a `walkNpc` zna tylko x i y; stoi zawsze na gruncie.
- Wzór: zasób `rp_npc` gamemode `rp` (trzech mieszkańców Rozstajów chodzących po trasach z przerwami).
- **Zwierzę:** `setNpcCreature(postać, "doe")` (`"buck"`, `"boar"`, `"hare"`, `"wolf"`) pokazuje postać wszystkim
  jako zwierzę z gry: idzie, kłusuje albo biegnie zależnie od tego, jak szybko ją prowadzisz; z trzecim argumentem
  `true` leży martwe na boku. Ciosy bronią ([walka](#walka)) trafiają żywe zwierzę w miarę jego wielkości: hity
  dostaje zasób, który uzbroił gracza, z postacią w `player` (`isNpc`). Klient bierze model i animacje z własnej kopii
  gry; samej istoty gry (jej sztucznej inteligencji) nie robi. Wzór: `rp_hunting`.

## Teren mapy

Serwer nie ma gry, więc nie zna terenu. Właściciel może mu go dać jako **siatkę** zrobioną ze swojej kopii gry: wysokość
gruntu co 2,5 m i flagi „zajęte” (budynek, drzewo, skała), „stromo” (ponad 40°), „droga lub rzeka” i „brzeg mapy”. Plik
`<data>/terrain/<mapa>.bin` (np. `data/terrain/valley.bin`) serwer wczytuje przy starcie zasobów; w logu: `the ground of
map valley: 1033 x 833 cells`. To dane gry, więc nigdy nie idą do repozytorium ani do paczek.

```
python -I tools/make_items.py GAMEDATA SERVER      # kopiuje GAMEDATA/grid_<mapa>.bin do SERVER/data/terrain/<mapa>.bin
```

Siatkę robi się z zrzutu wersji badawczej klienta (`tools/make_terrain_grid.py`, opis w `docs/plan-v2.md`). Dla `valley` i `oxbow` właściciel gry może ją zrobić sam; `backwood` wymaga gry z tym DLC.

| Funkcja | Wynik |
|---|---|
| `getGroundZ(x, y)` | wysokość gruntu, albo `false` (bez terenu mapy lub poza mapą); stojąca postać jest **110 wyżej** |
| `isWalkable(x, y)` | czy da się tam stanąć |
| `findPath(x1, y1, x2, y2)` | lista `{x, y, z}` punktów drogi (cel ostatni), drogi (spline) są łatwiejsze; `false` i powód, gdy jej nie ma |
| `walkNpcTo(npc, x, y [, prędkość])` | postać sama szuka drogi i idzie nią, `onNpcArrive` na końcu |

Miejsce, na którym nie da się stanąć, jest przesuwane do najbliższego dobrego (do 15 m). Szukanie drogi ma limit
(300 tys. sprawdzonych komórek): bardzo długa droga lub taka, której nie ma, kończy się `false`. Bez pliku te funkcje
zwracają `false`, a postacie chodzą po prostej, więc zasób powinien sobie z tym radzić (jak `rp_npc`).

### Własny teren mapy

`setMapTerrain(zasób, kawałki [, chowajGrę])` pokazuje u każdego gracza teren zrobiony w [edytorze map](mapy.md).
`kawałki` to lista `{ file = "terrain/c_0_0.glb", solid = true }`: pliki `.glb` zasobu `zasób` (najwyżej 2048),
z kolizją, gdy `solid` (woda jej nie ma). Przy `chowajGrę` dolina gry znika razem z kolizją, dźwiękami i rzeczami,
a postacie i zwierzęta gry się nie pojawiają (nowa mapa). Bez tego teren stoi obok doliny.

- Zasób z samymi plikami (bez skryptów) jest uruchamiany, jeśli nie działa. Taki robi edytor (`resources/mapa_<nazwa>/`).
- Grunt serwera to od tej chwili `data/terrain/<zasób>.bin` (`getGroundZ`, `isWalkable`, `findPath`); bez tego pliku
  serwer nie zna gruntu, dopóki teren jest włączony.
- Gracz dostaje teren przed wejściem do świata. Jego klient najpierw stawia cały teren, potem chowa dolinę, a dopiero
  potem stawia postać.
- `setMapTerrain(false)` wraca do doliny gry od następnego wczytania świata u gracza (w świecie, który ją schował,
  jej grunt nie wraca), a grunt serwera to znów siatka mapy gry.
- Teren znika, gdy zatrzyma się zasób, który go włączył, albo zasób z jego plikami.
- Gracz, który już jest w świecie, dostaje go od razu: jego klient stawia teren i chowa dolinę razem z gruntem pod
  postacią, więc przenieś ją wtedy na nowy teren (`spawnPlayer`; klient stawia ją tam dopiero, gdy teren stoi).
  `rp_mapa` tak robi.
- Wymaga klienta z protokołem 24. `rp_mapa` robi to sam dla pliku mapy z własnym terenem.

## Zasoby świata gry

Drzewa, krzaki, kamienie i grzyby, które gra ma w świecie, to **warstwy** (klasy gry, np.
`BP_ResourceFoliage_Pine_c_C`); obiekt to warstwa i X, Y w centymetrach. Serwer nie zna ich położeń: to wiedza
skryptu (gamemode `rp` ma [katalog ze świata gry](gamemode.md#zbieranie)).

```lua
setResourceKinds({ BP_ResourceFoliage_Pine_c_C = { prompt = "Zetnij: Świerk", reach = 300 } })

addEventHandler("onPlayerUseResource", function(warstwa, x, y, z)
    -- czy coś tam naprawdę stoi, i czy mu wolno: sprawdza skrypt
    setResourceTaken(warstwa, math.floor(x + 0.5), math.floor(y + 0.5))
end)
```

| Funkcja | Wynik |
|---|---|
| `setResourceKinds({ warstwa = { prompt, reach } })` | warstwy, o które gracze mogą prosić, z tym, co mówi podpowiedź (`[E] …`), i zasięgiem w cm (domyślnie 300, do 1000); zastępuje poprzednią listę tego zasobu. Do 128 warstw razem. `false`: za dużo |
| `setResourceTaken(warstwa, x, y [, zabrany [, ścięte]])` | `true` (domyślnie): znika u wszystkich graczy, także tych, którzy wejdą później; `false`: wraca. `ścięte`: drzewo, które właśnie znika, najpierw przewraca się przed tymi, którzy są obok. Cofnąć może tylko zasób, który zabrał. Do 100 000 naraz |

Gra klienta pokazuje podpowiedź przy obiekcie, na który patrzy kamera, a po `E` tylko **prosi**. Zdarzenie przychodzi
dopiero, gdy serwer sprawdzi: postać jest w świecie, żyje, jej ruch nie jest korygowany, jest w wymiarze 0, warstwa
jest na liście, obiekt nie jest już zabrany, **w poziomie** nie dalej niż `reach` + 1 m od przyjętego położenia i nie
więcej niż 7 m wyżej lub niżej, nie za często. Lista i zabrane obiekty należą do zasobu i znikają razem z nim.

## Budynki

Budynki to **budynki samej gry**: nazwa to wiersz jej tabeli budynków (`House1`, `Smithy1`, `Well` ...). Serwer
pokazuje je wszystkim graczom z tym, co z nich zbudowano; co który kosztuje i kto może go stawiać, to sprawa skryptu
(gamemode `rp` ma [budowanie](gamemode.md#budowanie)).

```lua
local numer = createBuilding("House1", x, y, z, obrot)     -- sam fundament; szósty argument: co już stoi
setBuildingBuilt(numer, 1 | (2 << 0))                      -- szkielet i moduł w gnieździe 0
setPlayerPlacing(gracz, "House1")                          -- gracz wybiera miejsce duchem gry

addEventHandler("onPlayerPlace", function(nazwa, x, y, z, obrot)
    -- duch gry pozwolił (teren, woda, przeszkody); resztę sprawdza skrypt: miejsce, inne budynki, materiały
    createBuilding(nazwa, x, y, z, obrot)
end)
```

| Funkcja | Wynik |
|---|---|
| `createBuilding(nazwa, x, y, z, obrót [, zbudowane])` | numer budynku w świecie albo `false` (do 2000 na serwerze). Numer żyje, dopóki działa zasób |
| `setBuildingBuilt(numer, zbudowane)` | maska: bit 0 szkielet, bit `1 + s` moduł w gnieździe `s` (0–61). `false`: nie Twój |
| `destroyBuilding(numer)` | usuwa Twój budynek |
| `createFurniture(nazwa, x, y, z, obrót)` | **mebel z gry** (wiersz tabeli mebli, np. `SimpleChest`) u wszystkich albo `false`; budynki i meble razem do 4000 |
| `destroyFurniture(numer)` | usuwa Twój mebel |
| `setPlayerPlacing(gracz, nazwa\|false [, opcje])` | duch budynku u gracza (z `{ furniture = true }` duch mebla, z `{ field = true }` i nazwą `"Field"` wytyczanie [pola](#pola)): **R** obraca, **Enter** stawia (gdy duch jest zielony), **Backspace** anuluje; `false` kończy. `terrainOnly`: mebel tylko na ziemi. Odpowiedź przychodzi raz, tylko do zasobu, który poprosił |

`onPlayerPlace` przychodzi tylko na Twoją prośbę i tylko z miejsca blisko postaci
([co sprawdza serwer](protocol.md#budynki)). Teren i przeszkody ocenił klient, więc nie traktuj tego jak dowodu:
chronione miejsca i inne budynki sprawdź sam.

## Pola

Pola to **pola samej gry**: kwadraty 2 × 2 m wzdłuż osi świata. Serwer trzyma, co jest w każdym z nich, i pokazuje to
wszystkim; kto może na nich pracować, czym i co z nich wychodzi, to sprawa skryptu (gamemode `rp` ma
[rolnictwo](gamemode.md#rolnictwo)).

```lua
setPlayerPlacing(gracz, "Field", { field = true })           -- gracz wytycza pole duchem gry: Enter, Enter
addEventHandler("onPlayerPlace", function(nazwa, x, y, z, obrot, wszerz, wzdluz)
    if nazwa ~= "Field" then return end
    local pole = createField(x, y, z, wszerz, wzdluz)         -- wszystkie kwadraty niezaorane
    setFieldSquare(pole, 1, "growing", 1, 1)                  -- kwadrat 1: pszenica, pierwszy etap
end)
setFieldPrompts({ unploughed = "Zaorz", ready = "Zbierz plon" })  -- tylko o te stany da się prosić klawiszem E
addEventHandler("onPlayerUseField", function(pole, kwadrat) end)
```

| Funkcja | Wynik |
|---|---|
| `createField(x, y, z, wszerz, wzdłuż)` | numer pola albo `false` (do 500 pól i 20 000 kwadratów na serwerze). `x`, `y`: róg o najmniejszych współrzędnych (do najbliższych 50 cm), `z`: grunt; boki po 2–16 kwadratów |
| `setFieldSquare(numer, kwadrat, stan [, nasiono, etap])` | kwadrat od 1: `i * wzdłuż + j + 1` (`i` wzdłuż x, `j` wzdłuż y). Stany: `"uncleared"`, `"unploughed"`, `"fertilized"`, `"ploughed"`, `"growing"`, `"ready"`; nasiono: `ESeeds` gry (0–14), etap: `EPlantStage` (0–127) |
| `destroyField(numer)` | usuwa Twoje pole |
| `setFieldPrompts({ stan = napis } \| false)` | napis klawisza `E` na kwadracie w danym stanie (do 64 bajtów); jeden zestaw dla wszystkich pól (ostatni ustawiający) |

`onPlayerUseField(pole, kwadrat)` przychodzi tylko do właściciela pola, gdy serwer sprawdził, że postać żyje, jest
w świecie przy tym kwadracie i stan ma napis ([co sprawdza serwer](protocol.md#pola)). Wytyczone miejsce ocenił klient
(teren, przeszkody), jak przy budynkach: chronione miejsca, inne pola i budynki sprawdź sam.

## Sprawdzanie ruchu

Serwer cofa postać, która porusza się szybciej, niż pozwalają limity gracza ([jak](protocol.md#sprawdzanie-ruchu)).
Limity i to, co dalej, należą do skryptów:

```lua
setPlayerMovementLimits(gracz, { speed = 800, rise = 1000, fall = 6000, check = "enforce" })  -- tylko podane pola
local l = getPlayerMovementLimits(gracz)   -- { speed, rise, fall, check }

addEventHandler("onPlayerMoveViolation", function(rodzaj, ile, wolno, korekta)
    -- rodzaj: "speed", "rise", "fall", "place" (nie tam, gdzie postawił go spawnPlayer), "ignored" (nie wykonał korekty)
    if getPlayerName(source) == "Kurier" then cancelEvent() end   -- ten ruch zostaje
end)
```

- Prędkości w cm/s, od 0 do 1 000 000. Chód w grze to ok. 150–380, sprint ok. 650. `check`: `"enforce"`, `"log"` albo
  `"off"`, ale nie ostrzej niż `movement_check` w `server.cfg`.
- Limity należą do zasobu, który ustawił je ostatni; gdy zostanie zatrzymany, wracają domyślne.
- Zdarzenie przy korekcie przychodzi za każdym razem (korekty są co najmniej co pół sekundy), a przy samym
  zapisywaniu najwyżej raz na sekundę. Przy `"ignored"` anulowanie nic nie zmienia.
- Własne teleporty rób przez `spawnPlayer`: serwer wie wtedy, gdzie gracz ma być.

## Eksporty

```lua
-- zasób "bank" ma <export function="saldo" />
local ile = exports.bank:saldo(accountId)   -- to samo: exports.bank.saldo(id), call("bank", "saldo", id)
```

Argumenty i wyniki są **kopiowane**. Przechodzą: `nil`, wartości logiczne, liczby, teksty, gracze i zwykłe tabele
z takich wartości. Funkcje, tabele z metatabelą i tabele zawierające siebie są odrzucane. Błąd w eksporcie jest błędem
u wywołującego. Zdarzenia i eksporty mogą się zagnieżdżać do 16 poziomów.

## Ustawienia

`get("startMoney")` (albo `get("zasób.nazwa")`) zwraca liczbę, `true`/`false` albo tekst. Wartość z `meta.xml`
nadpisują: `setting zasób.nazwa wartość` w `server.cfg`, komenda `set` w konsoli i `set(nazwa, wartość)` w skrypcie
(tylko własne). Zmiany z konsoli i skryptów trwają do wyłączenia serwera.

## Czekanie: async i await

```lua
addCommandHandler("odlicz", function(player)
    async(function()
        for i = 3, 1, -1 do
            print(i .. "...")
            sleep(1000)                      -- serwer w tym czasie działa dalej
        end
        if isElement(player) then print("start dla " .. getPlayerName(player)) end
    end)
end)
```

- `createPromise()` zwraca `obietnica, spełnij(...), odrzuć(powód)`; `await(obietnica)` czeka na wynik.
- `sleep` i `await` działają tylko wewnątrz `async`. Po czekaniu sprawdź, czy gracz nadal jest (`isElement`).
- Zatrzymany zasób nie jest już budzony. Nie można czekać wewnątrz funkcji wywołanej przez eksport.

## JSON i pliki

- `toJSON(wartość)` → tekst. Tabela z kluczami 1..n staje się tablicą, pusta tabela `{}`.
- `fromJSON(tekst)` → wartość albo `nil, błąd`. Czytnik jest ścisły. Limit 4 MB.
- `fileExists(ścieżka)`, `fileRead(ścieżka)` (treść albo `false, powód`), `fileWrite(ścieżka, treść)`,
  `fileDelete(ścieżka)`.
- Pliki leżą w `data/<zasób>/` (`data` w `server.cfg`). Nowa wersja zasobu ich nie rusza; inne zasoby ich nie widzą.
- Ścieżki: małe litery, cyfry, `_ - . /`, bez `..` i nazw zastrzeżonych w Windows. Do 4 MB na plik i 64 MB na zasób.
- `fileWrite` podmienia plik w jednym kroku. To nie jest baza danych: do postaci i pieniędzy służy baza poniżej.

## Baza danych

Jedna baza dla skryptów (SQLite w `data/game.db`, `database` w `server.cfg`, albo [MariaDB](database.md)), wspólna dla
wszystkich zasobów, żeby jedna transakcja mogła objąć np. bank i gotówkę. Żeby skrypt działał w obu, trzymaj się
[wspólnego SQL](database.md#wspólny-sql). Zapytania idą na osobnym wątku **po kolei**; serwer na nie nie czeka.

```lua
dbMigrate({ "CREATE TABLE bank(owner VARCHAR(64) PRIMARY KEY, money INTEGER NOT NULL CHECK(money >= 0))" })

dbQuery("SELECT money FROM bank WHERE owner = ?", { account }, function(ok, rows, info)
    if ok and rows[1] then setUIData(player, "ui/bank.rml", { money = rows[1].money }) end
end)

async(function()
    -- wszystko albo nic: gdy któraś instrukcja zawiedzie, żadna nie zostaje
    dbBatchAwait({
        { "UPDATE bank SET money = money - ? WHERE owner = ?", { 10, from } },
        { "UPDATE bank SET money = money + ? WHERE owner = ?", { 10, to } },
    })
end)
```

| Funkcja | Opis |
|---|---|
| `dbQuery(sql [, parametry] [, fn(ok, wiersze\|błąd, info)])` | jedna instrukcja; `info` = `{ changes, lastId }` |
| `dbBatch({ {sql, parametry}, ... } [, fn])` | jedna transakcja |
| `dbMigrate({ krok1, krok2, ... } [, fn])` | tabele zasobu; krok *n* wykonuje się raz w życiu bazy. Nowe zmiany **dopisuj na końcu** |
| `dbAwait`, `dbBatchAwait`, `dbMigrateAwait` | wewnątrz `async`: zwracają `wiersze, info`; błąd staje się błędem Lua |

- **Wartości od graczy zawsze przez parametry `?`**, nigdy przez sklejanie tekstu SQL.
- Parametry to lista. Gdy ostatnie są `nil`, podaj ich liczbę: `table.pack(a, nil)` albo `{ n = 2, a }`.
- Wiersz to tabela `{ kolumna = wartość }`; pustej wartości (`NULL`) w niej nie ma.
- Zapytanie bez funkcji zwrotnej, które się nie powiodło, trafia do logu jako błąd skryptu.
- Zatrzymany zasób nie dostaje już odpowiedzi, ale zlecone zapisy (także z `onResourceStop`) są wykonywane.
- **Piaskownica SQL:** nie działają `ATTACH`, `VACUUM INTO`, `PRAGMA`, `BEGIN`/`COMMIT`, tabele `mdmp_*` ani tabele
  wirtualne (na MariaDB [tak](database.md#piaskownica-sql-na-serwerze)). Zapytanie dłuższe niż 5 s jest przerywane; wynik może mieć do 100 000 wierszy i 16 MB.
- Zasoby widzą nawzajem swoje tabele. Kont w tej bazie nie ma.

## Przedmioty i pojemniki

Przedmioty trzyma **serwer**, w tabelach `mdmp_*` tej samej bazy (SQL skryptów ich nie dosięga). Przedmiot to **stos**:
numer (nigdy nie dany drugi raz), typ, liczba i pojemnik. Wszystko zmienia się tylko **transakcjami**: dzieją się
wszystkie operacje razem z Twoimi instrukcjami SQL albo nic, także gdy dwie prośby chcą tego samego stosu naraz albo
serwer zostanie zabity w trakcie. Transakcje idą jedna po drugiej, a każda sprawdza w sobie, co jest w pojemniku.

```lua
defineItem("bread", { stack = 10, weight = 400, stamped = true })  -- w stosie najwyżej 10, jeden waży 400 g
defineItem("waterskinwithwater", { weight = 500, uses = 4 })       -- cztery porcje
createContainer("rp:character:12", { slots = 20, capacity = 30000 })  -- 20 stosów, 30 kg

inventoryTransaction({ { "add", "rp:character:12", "bread", 3 } })

getContainerItems("rp:character:12", function(ok, stacks, info)
    -- stacks = { { id = 7, item = "bread", amount = 3 } }, info = { slots, capacity, weight }
end)

-- zakup: towar i pieniądze w jednej transakcji bazy
inventoryTransaction(
    { { "move", "shop:1", 41, "rp:character:12", 2 } },
    { { "UPDATE bank SET money = money - ? WHERE owner = ?", { 10, account } } },
    function(ok, done) --[[ done[1] = { item = "bread", amount = 2 } albo ok == false i done == "not-enough" ]] end)
```

| Funkcja | Opis |
|---|---|
| `defineItem(nazwa [, { stack, weight, uses, stamped }])` | typ przedmiotu: ile w stosie (domyślnie 1, do 10⁹), waga sztuki w gramach (domyślnie 0, do 10⁶), ile **zostało w nowej** (`uses`, domyślnie 0: nie zużywa się) i czy nowe dostają znacznik chwili (`stamped`). Nazwa: 1–48 znaków `a-z 0-9 _ . -`. Należy do zasobu, który go zdefiniował |
| `setItemStamp(liczba)` / `getItemStamp()` | znacznik, który od teraz dostają nowe sztuki typów `stamped` (np. dzień świata); zostaje do następnej zmiany |
| `createContainer(klucz, { slots, capacity } [, fn(ok, błąd)])` | nowy pojemnik albo nowe limity dla istniejącego: `slots` 1–1000 stosów, `capacity` w gramach (0 = bez limitu). Klucz: 1–96 znaków ASCII bez spacji; zawartość zostaje |
| `getContainerItems(klucz, fn(ok, stosy\|błąd, info))` | stosy w kolejności numerów |
| `countItems(przedmiot, fn(ok, ile\|błąd))` | ile sztuk jest we **wszystkich** pojemnikach razem. Pytania do bazy idą po kolei, więc `countItems` i zaraz po nim `dbQuery` widzą ten sam stan (tak [`rp`](gamemode.md#pieniądze) sprawdza pieniądze) |
| `inventoryTransaction(operacje [, instrukcje] [, fn(ok, wykonane\|błąd)])` | 1–64 operacje i do 32 instrukcji SQL (jak w `dbBatch`) |

| Operacja | Znaczenie |
|---|---|
| `{ "add", pojemnik, przedmiot, ile [, { uses, stamp }] }` | nowe sztuki (domyślnie z `uses` typu i bieżącym znacznikiem); dopełniają stosy z miejscem, reszta to nowe stosy |
| `{ "remove", pojemnik, przedmiot, ile }` | znika tyle sztuk, z dowolnych stosów (od najnowszych) |
| `{ "take", pojemnik, numer, ile }` | znika tyle ze stosu, który **musi być w tym pojemniku** |
| `{ "move", z, numer, do [, ile] }` | cały stos albo jego część do innego pojemnika; cały przenoszony zachowuje numer (chyba że w całości dopełnił inne) |
| `{ "spend", pojemnik, numer, o_ile [, { { przedmiot, ile }, ... }] }` | **jedna** sztuka ze stosu traci `o_ile` z `uses`; gdy nic nie zostaje, znika, a w jej miejsce wchodzi to z listy (do 4). Wynik ma `uses` (0 = zużyta). Bez `uses`: `no-uses` |
| `{ "destroy", pojemnik }` | usuwa pusty pojemnik (np. stertę po podniesieniu rzeczy); niepusty: `not-empty`. Wynik tej operacji to pusta tabela |

- **`uses` i `stamp`** to liczby stosu, takie same dla wszystkich jego sztuk (`getContainerItems` podaje je, gdy nie
  są zerem). Co znaczą, mówi skrypt: trwałość narzędzia, porcje w bukłaku, dzień zerwania jabłka. Łączą się tylko
  stosy równe w obu. Zużywana jedna sztuka z większego stosu staje się osobnym stosem. Stos sprzed zdefiniowania
  `uses` liczy się jak nowy.
- **Numer od gracza sprawdza operacja:** `take` i `move` działają tylko na stos z podanego pojemnika. Który pojemnik
  należy do kogo, wie Twój skrypt: nigdy nie bierz klucza z okna gracza.
- Błędy: `no-container`, `no-item` (nie ma takiego stosu w tym pojemniku), `not-enough`, `full`, `too-heavy`,
  `unknown-item`, `same-container`, `not-empty`, `no-uses`, `bad-operation`, a od Twoich instrukcji `statement: ...` (np.
  `statement: UNIQUE constraint failed: ...`). Błąd bez funkcji zwrotnej trafia do logu.
- Limity liczą się **po wszystkich operacjach** (dwie rzeczy mogą zamienić się miejscami). Pojemnik ponad limitem
  (np. po jego zmniejszeniu) zachowuje, co ma, ale nic nie może do niego dojść; wyjmować wolno.
- **Rzecz tylko raz** (zestaw startowy, nagroda): dodaj do transakcji `INSERT` do tabeli z `PRIMARY KEY`. Druga
  próba się nie uda, a z nią przedmioty.
- Typy żyją tyle co zasób. Dopóki typu nie ma, jego stosów nie można dodawać (`add`), przy przenoszeniu nie łączą
  się i nic nie ważą.
- Instrukcje w transakcji nie widzą tabel przedmiotów i nie mogą kończyć transakcji. Instrukcja, która zmieniła 0
  wierszy, **nie** jest błędem: pilnuj tego warunkami w tabeli (`CHECK`, `UNIQUE`). **Uwaga przy pieniądzach:**
  `UPDATE` wiersza, którego nie ma, nic nie zmienia i się udaje; przed `UPDATE salda - ?` dopisz w tej samej
  transakcji `INSERT OR IGNORE` tego wiersza, inaczej wypłata stworzy monety z niczego.
- Przedmiotów nie ma w pamięci gry: gra ma pusty ekwipunek, a okno pokazuje to, co przyśle serwer.

## Konta, uprawnienia, bany

Konta prowadzi rdzeń serwera w osobnym pliku (`accounts` w `server.cfg`), do którego skrypty nie mają dostępu.
Hasła są tam tylko jako skróty Argon2id. Przykład: zasób [`login`](../server/resources/login/main.lua), działa obok
dowolnego gamemode'u (`start login` w konsoli; z `set welcome.requireLogin true` przykładowy gamemode wpuszcza do
świata po zalogowaniu).

**Okno logowania** to zwykłe okno pokazane z `auth = true`:

```lua
showUI(player, "ui/login.rml", { auth = true })
```

Akcje `login` i `register` z takiego okna, z polami `name` i `password`, **nie trafiają do `onPlayerUIEvent`**:
obsługuje je rdzeń. Z żadnego okna i pod żadną akcją skrypt nie dostanie pola, którego nazwa zaczyna się od
`password`. Pole o innej nazwie dostanie, więc haseł nie zbieraj pod innymi nazwami. Wartość pola `name` skrypt widzi.

| Zdarzenie | Argumenty | Uwagi |
|---|---|---|
| `onPlayerAuthRequest` | `"login"`/`"register"`, nazwa | `cancelEvent(powód)` odmawia (np. zamknięta rejestracja) |
| `onPlayerRegister`, `onPlayerLogin` | nazwa | po rejestracji gracz jest od razu zalogowany |
| `onPlayerAuthFailed` | akcja, kod, nazwa, powód | kody: `wrong-credentials name-taken bad-name bad-password banned already-logged-in already-signed-in too-many-attempts busy refused unavailable failed` |
| `onPlayerLogout` | nazwa | po `logoutPlayer` (nie przy wyjściu z serwera) |

| Funkcja | Wynik |
|---|---|
| `getPlayerAccount(g)`, `getAccountPlayer(nazwa)` | nazwa konta / gracz albo `false` |
| `logoutPlayer(g)` | |
| `hasPermission(g, "admin.kick")` | czy któraś grupa konta (albo `everyone`) ma uprawnienie; gość: zawsze `false` |
| `getPlayerGroups(g)` | grupy zalogowanego |
| `addAccountGroup(konto, grupa [, fn])`, `removeAccountGroup(...)` | `fn(ok, grupy\|błąd)`; gracz online dostaje je od razu |
| `setGroupPermission(grupa, uprawnienie, true\|false)`, `getGroupPermissions(grupa)` | `admin.*` obejmuje `admin.kick`; `*` wszystko |
| `banPlayer(g, minuty, powód [, { address = true }])` | konto, a z `address` także adres IP; 0 minut = na zawsze |
| `banAccount(konto, minuty, powód)`, `unban(konto\|adres)` | |
| `getBans()` | `{ account, address, reason, author, until_ }`; zawiera adresy IP |

Każdy uruchomiony zasób może banować i zmieniać grupy. Instaluj tylko zasoby, którym ufasz.

## Pozostałe funkcje

| Funkcja | Wynik |
|---|---|
| `addCommandHandler(nazwa, fn)`, `removeCommandHandler(nazwa [, fn])` | `fn(gracz, komenda, arg1, ...)`; uruchamia ją `executeCommand` |
| `setTimer(fn, ms, razy, ...)` | id; `razy` 0 = bez końca, domyślnie 1; minimum 10 ms |
| `killTimer(id)` | |
| `outputServerLog(tekst)`, `print(...)` | |
| `getPlayers()` | tablica graczy |
| `isElement(x)` | czy to gracz, który nadal jest na serwerze |
| `getPlayerName(g)`, `getPlayerID(g)` | `false`, gdy gracz wyszedł |
| `getPlayerPosition(g)` | `x, y, z` albo `false`, gdy klient nie przysłał pozycji; to ostatnie przyjęte miejsce |
| `getPlayerRotation(g)` | kierunek postaci w stopniach (jak `yaw` w `spawnPlayer`) albo `false` |
| `isPlayerReady(g)` | czy ma aktualne pliki |
| `kickPlayer(g [, powód])` | |
| `showUI(g, plik [, {modal=, data=}])` | `modal` domyślnie `true` |
| `bindKey`, `unbindKey` | [klawisze](#klawisze) |
| `setPlayerMovementLimits`, `getPlayerMovementLimits` | [sprawdzanie ruchu](#sprawdzanie-ruchu) |
| `setPlayerStat`, `getPlayerStat`, `killPlayer`, `isPlayerDead` | [statystyki i śmierć](#statystyki-i-śmierć) |
| `defineItem`, `setItemStamp`, `getItemStamp`, `createContainer`, `getContainerItems`, `countItems`, `inventoryTransaction` | [przedmioty](#przedmioty-i-pojemniki) |
| `createWorldObject`, `destroyWorldObject`, `createZone`, `destroyZone`, `isPlayerInZone`, `setPlayerDimension`, `getPlayerDimension`, `setWorldTime`, `getWorldTime`, `setWorldSeason`, `getWorldSeason` | [świat](#świat-obiekty-strefy-wymiary-i-czas) |
| `hideUI(g, plik)` | |
| `setUIData(g, plik, tabela)` | tylko dla pokazanego dokumentu |
| `getResourceName()` | |

**Jeszcze nie ma** (kolejne etapy planu): zapytań HTTP, danych przedmiotu (np. zużycie narzędzia), pogody i pory
roku, wyglądu obiektów w świecie (są znaczniki).

## Interfejs

Zasób pokazuje tylko własne pliki. Dokument ma identyfikator `nazwa_zasobu:ścieżka`.

`data` i `setUIData` są wysyłane jako JSON (limit 256 KB). `setUIData` zastępuje tylko podane nazwy.

JSON zasila model danych okna (`data-model="server"`, `{{ pole }}`, `data-for`), a kliknięcie elementu
z `data-action="x"` (albo Enter w polu pod `data-submit="x"`, albo Esc pod `data-cancel="x"`) wywołuje `onPlayerUIEvent(plik, "x", wartości_pól)`.
Jak pisać okna i oglądać je bez gry:
[okna serwera](ui.md).

Serwer przyjmuje zdarzenia tylko z dokumentów, które sam pokazał temu graczowi. Wartości od gracza
są zawsze niezaufane: skrypt musi je sprawdzać. Hasła zbiera tylko okno logowania (`auth = true`, patrz wyżej).

Przykład: [`server/resources/welcome`](../server/resources/welcome/main.lua).
