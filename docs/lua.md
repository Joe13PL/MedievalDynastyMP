# Lua i interfejs

Cały kod Lua działa na serwerze.

## Zasób

```
resources/nazwa/            a-z 0-9 _ -
  meta.xml
  main.lua
  ui/okno.rml
```

```xml
<meta>
    <script src="main.lua" />      <!-- zostaje na serwerze -->
    <file src="ui/okno.rml" />     <!-- pobierany przez graczy -->
</meta>
```

- `<meta autostart="false">` wyłącza automatyczny start.
- Ścieżki: względne, małymi literami, bez `..`.
- Typy plików klienta: `rml rcss png jpg jpeg webp tga ttf otf`; do 16 MB na plik, 256 MB łącznie.
- Pliki są wczytywane przy starcie zasobu. Po zmianie: `restart nazwa`; gracze online pobiorą tylko zmienione pliki.
- Każdy zasób ma własne zmienne globalne.
- Kod, który nie kończy się przez ponad 3 s, jest przerywany błędem.

## Zdarzenia

`addEventHandler(nazwa, funkcja)`. W zdarzeniach graczy zmienna `source` to gracz.

| Zdarzenie | Argumenty | Uwagi |
|---|---|---|
| `onResourceStart` / `onResourceStop` | nazwa | tylko dla własnego zasobu |
| `onPlayerJoin` | | pliki UI jeszcze mogą się pobierać |
| `onPlayerReady` | | raz na połączenie, gdy gracz ma wszystkie pliki |
| `onPlayerQuit` | powód | gracz jeszcze istnieje |
| `onPlayerChat` | tekst | `cancelEvent()` blokuje wiadomość |
| `onPlayerUIEvent` | plik, akcja, wartości | tylko zasób, który pokazał dokument |

Po restarcie zasobu `onPlayerReady` nie powtarza się dla graczy online. Można im od razu pokazać UI
w `onResourceStart` (przez `getPlayers()`): klient poczeka z pokazaniem na pobranie plików.

## Funkcje

| Funkcja | Wynik |
|---|---|
| `addEventHandler(nazwa, fn)` | |
| `cancelEvent()` | |
| `addCommandHandler(nazwa, fn)` | `fn(gracz, komenda, arg1, ...)`; gracz pisze `/nazwa` na czacie |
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

## Interfejs

Zasób pokazuje tylko własne pliki. Dokument ma identyfikator `nazwa_zasobu:ścieżka`.

`data` i `setUIData` są wysyłane jako JSON (tabela z kluczami 1..n staje się tablicą, limit 256 KB).
Pusta tabela staje się `{}`.

Planowane działanie po stronie gry (**jeszcze niezaimplementowane**):

- JSON zasila model danych RmlUi (`data-model="server"`, `{{ pole }}`, `data-for`);
- kliknięcie elementu z `data-action="x"` wysyła `onPlayerUIEvent(plik, "x", wartości_pól)`.

Serwer przyjmuje zdarzenia tylko z dokumentów, które sam pokazał temu graczowi. Wartości od gracza
są zawsze niezaufane: skrypt musi je sprawdzać. Pól na hasła na razie nie należy używać:
połączenie nie jest szyfrowane.

Przykład: [`server/resources/welcome`](../server/resources/welcome/main.lua).
