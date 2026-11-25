# Lua i interfejs

Cały kod Lua działa na serwerze (Lua 5.5), w piaskownicy. Nazwy funkcji są w stylu MTA:SA.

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
- Ścieżki: względne, małymi literami, bez `..`.
- Typy plików klienta: `rml rcss png jpg jpeg webp tga ttf otf`; do 16 MB na plik, 256 MB łącznie.
- Pliki są wczytywane przy starcie zasobu. Po zmianie: `restart nazwa`; gracze online pobiorą tylko zmienione pliki.

**Zależności:** zatrzymanie zasobu zatrzymuje najpierw te, które go potrzebują. `restart` uruchamia je potem ponownie.
`<include>` zapewnia tylko kolejność i działanie; funkcje wywołuje się przez eksporty. Pętla zależności jest odrzucana.

### Konsola serwera

`resources`, `start`, `stop`, `restart <zasób>`, `refresh` (nowe, zmienione i usunięte foldery),
`gamemode <nazwa>` (zmiana gamemode'u), `set <zasób.nazwa> <wartość>`.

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
| `onPlayerJoin` | | pliki UI jeszcze mogą się pobierać |
| `onPlayerReady` | | raz na połączenie, gdy gracz ma wszystkie pliki |
| `onPlayerQuit` | powód | gracz jeszcze istnieje |
| `onPlayerChat` | tekst | `cancelEvent()` blokuje wiadomość |
| `onPlayerUIEvent` | plik, akcja, wartości | tylko zasób, który pokazał dokument |

Po restarcie zasobu `onPlayerReady` nie powtarza się dla graczy online. Można im od razu pokazać UI
w `onResourceStart` (przez `getPlayers()`): klient poczeka z pokazaniem na pobranie plików.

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
            outputChatBox(i .. "...", player)
            sleep(1000)                      -- serwer w tym czasie działa dalej
        end
        if isElement(player) then outputChatBox("start", player) end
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
- `fileWrite` podmienia plik w jednym kroku. To nie jest baza danych: konta i ekonomia dostaną SQLite/MySQL (etap M3).

## Pozostałe funkcje

| Funkcja | Wynik |
|---|---|
| `addCommandHandler(nazwa, fn)`, `removeCommandHandler(nazwa [, fn])` | `fn(gracz, komenda, arg1, ...)`; gracz pisze `/nazwa` na czacie |
| `setTimer(fn, ms, razy, ...)` | id; `razy` 0 = bez końca, domyślnie 1; minimum 10 ms |
| `killTimer(id)` | |
| `outputServerLog(tekst)`, `print(...)` | |
| `outputChatBox(tekst [, gracz])` | bez gracza: do wszystkich |
| `getPlayers()` | tablica graczy |
| `isElement(x)` | czy to gracz, który nadal jest na serwerze |
| `getPlayerName(g)`, `getPlayerID(g)` | `false`, gdy gracz wyszedł |
| `getPlayerPosition(g)` | `x, y, z` albo `false`, gdy klient nie przysłał pozycji |
| `isPlayerReady(g)` | czy ma aktualne pliki |
| `kickPlayer(g [, powód])` | |
| `showUI(g, plik [, {modal=, data=}])` | `modal` domyślnie `true` |
| `hideUI(g, plik)` | |
| `setUIData(g, plik, tabela)` | tylko dla pokazanego dokumentu |
| `getResourceName()` | |

**Jeszcze nie ma** (kolejne etapy planu): kont, uprawnień i bazy danych (M3), weta przy wejściu na serwer (M4),
zapytań HTTP, funkcji dotyczących świata gry, ekwipunku i statystyk (M5–M12).

## Interfejs

Zasób pokazuje tylko własne pliki. Dokument ma identyfikator `nazwa_zasobu:ścieżka`.

`data` i `setUIData` są wysyłane jako JSON (limit 256 KB).

Planowane działanie po stronie gry (**jeszcze niezaimplementowane**):

- JSON zasila model danych RmlUi (`data-model="server"`, `{{ pole }}`, `data-for`);
- kliknięcie elementu z `data-action="x"` wysyła `onPlayerUIEvent(plik, "x", wartości_pól)`.

Serwer przyjmuje zdarzenia tylko z dokumentów, które sam pokazał temu graczowi. Wartości od gracza
są zawsze niezaufane: skrypt musi je sprawdzać. Połączenie jest szyfrowane, ale pól na hasła na razie nie należy
używać: skrypt dostałby hasło jawnym tekstem. Logowaniem zajmie się rdzeń (etap M3).

Przykład: [`server/resources/welcome`](../server/resources/welcome/main.lua).
