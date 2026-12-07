# Okna serwera (RmlUi)

**Stan:** okna rysują się **w grze** i reagują na mysz i klawiaturę, działają też w programie podglądu
`mdmp_ui_preview` i w testach. W grze sprawdzone na jednym komputerze
([okna](roadmap.md#s3b-okna-w-grze-2026-11-26), [klawisze, Enter, blokada i błędy](roadmap.md#m6-okna-w-grze-klawisze-i-błędy-2026-11-26)).

Okna to dokumenty [RmlUi 6.3](https://mikke89.github.io/RmlUiDoc/) (`.rml` z arkuszami `.rcss`, podobne do HTML i CSS).
Nie ma w nich skryptów: o tym, co i kiedy widać, decyduje Lua na serwerze.

## W grze

- Gdy serwer pokazuje okno **modalne**, mysz i klawiatura należą do okien: gra nie dostaje naciśnięć, ruchu myszy ani
  obrotu kamery. **Puszczenia** klawiszy i przycisków dostaje zawsze, żeby nic nie zostało w niej wciśnięte.
  Alt+Tab, Alt+F4 i inne skróty systemowe działają jak zwykle.
- Na czas okna modalnego postać w świecie **nie chodzi, a kamera się nie obraca** także wtedy, gdy ruch przyszedłby
  inną drogą niż okno (np. z pada): klient włącza w grze `SetIgnoreMoveInput` i `SetIgnoreLookInput`, a po zniknięciu
  okna (także po `F10`) je oddaje.
- **F10** to wyjście awaryjne gracza: chowa okna i oddaje sterowanie grze; drugie F10 przywraca. Działa niezależnie od
  skryptów serwera.
- Gra ukrywa kursor Windows, więc przy oknach modalnych klient **rysuje własny**.
- Po utracie serwera klient pokazuje **własne** okno (`client/game/own_windows.h`), którego serwer nie wysyła i nie
  może zastąpić; pojawia się także po wcześniejszym ukryciu okien `F10`.
- Rozmiar okien zależy od wysokości obrazu: `1dp` to 1 piksel przy 1080 liniach, 2 piksele przy 2160 (podgląd bez gry
  bierze skalowanie z ustawień Windows).
- Ctrl+C, Ctrl+X i Ctrl+V w polach używają schowka Windows.
- **Pad:** okien nim nie obsłużysz. Przy oknie modalnym zablokowane są ruch i kamera, ale **przyciski pada** (np.
  skok czy menu gry) gra może nadal dostawać. Z padem **niesprawdzone**.
- Skrypty mogą [słuchać klawiszy](lua.md#klawisze) (`bindKey`), np. żeby otworzyć okno.

## Pliki

- Okno i wszystko, czego używa, trzeba wymienić w `meta.xml` jako `<file>`. Gracz pobiera tylko te pliki.
- Typy: `.rml .rcss .png .jpg .jpeg .webp .tga .ttf .otf`, a dla modeli ubrań `.glb` ([ubrania](clothes.md)). Nazwy: małe litery, cyfry, `_ - .`.
- Ścieżki w oknie są względne (`style.rcss`, `../img/ikona.png`). Okno nie dosięgnie dysku gracza ani internetu: poza
  plikami z listy serwera nic nie istnieje.
- Obrazki: PNG i JPEG; WebP tylko, gdy Windows ma jego dekoder; TGA tylko nieskompresowane 24 lub 32 bity. Najwyżej
  4096 × 4096.
- Czcionka domyślna to `Segoe UI` z Windows. Własne `.ttf`/`.otf` z `<file>` są dostępne w stylu pod nazwą swojej
  rodziny.

## Pokazywanie

```lua
showUI(gracz, "ui/sklep.rml", { modal = true, data = { tytul = "Sklep", towary = {} } })
setUIData(gracz, "ui/sklep.rml", { towary = lista })
hideUI(gracz, "ui/sklep.rml")
```

- **`modal = true`** (domyślnie): okno dostaje mysz i klawiaturę. Gdy okien modalnych jest kilka, tylko najnowsze.
- **`modal = false`** (np. pasek stanu): leży pod oknami modalnymi i **nie dostaje myszy ani klawiatury**.
- Ponowne `showUI` tego samego pliku zastępuje okno i kładzie je na wierzch. Najwyżej 32 okna naraz.

## Dane

`<body data-model="server">` podłącza okno do danych serwera:

```html
<h1>{{ tytul }}</h1>
<div data-for="towar : towary">{{ towar.nazwa }}: {{ towar.cena }}</div>
<p data-if="towary.size == 0">Pusto.</p>
```

- Dane to tabela Lua z nazwami (JSON, limit 256 KB). Nazwy na najwyższym poziomie powinny być zwykłymi
  identyfikatorami.
- **`setUIData` zastępuje tylko podane nazwy**, reszta zostaje. `nil` nie da się przesłać: żeby coś wyczyścić, wyślij
  `""`, `false` albo pustą tabelę.
- **Podaj w `showUI` wszystkie nazwy, których używa okno.** Nazwa, która pojawi się dopiero później, powoduje
  ponowne załadowanie okna (wpisany tekst zostaje, przewinięcie i zaznaczenie nie).
- Dane są zawsze tekstem: nick `<button ...>` zostanie tylko wyświetlony.

> **Nie używaj `data-rml` z tekstem pochodzącym od graczy** (nicki, czat, opisy). Ten atrybut RmlUi traktuje wartość jak
> kod okna. Inny gracz mógłby wstawić Ci przycisk, który po kliknięciu wyśle akcję **jako Ty**.

## Kliknięcia i formularze

Kliknięcie elementu z `data-action="x"` (albo czegokolwiek w jego środku) wywołuje na serwerze
`onPlayerUIEvent(plik, "x", wartości)`. `wartości` to pola `input`, `select` i `textarea` **tego okna**, które mają
`name`:

- pola wyboru i opcje tylko zaznaczone (`value` albo `on`), pola `disabled` wcale;
- element z `disabled` nie działa;
- limity: 64 pola, nazwa 64 bajty, wartość 2048 bajtów (dłuższa jest obcinana), nazwa akcji 64 bajty;
- pól o nazwie zaczynającej się od `password` skrypt nigdy nie dostaje ([okno logowania](lua.md#konta-uprawnienia-bany)).

**Enter** w jednoliniowym polu (`text`, `password`) wysyła akcję z najbliższego `data-submit`: z samego pola albo
z elementu, w którym leży (np. `<div data-submit="login">`). W `textarea` Enter to nowa linia. Bez `data-submit`
Enter nic nie wysyła, a przytrzymany wysyła raz.

**Esc** w oknie modalnym wysyła akcję z `data-cancel` (z elementu z fokusem albo z któregoś nad nim). Żeby działał
także po kliknięciu poza polem, daj go na `<body>`. Menu gry wtedy się nie otwiera: okno ma klawiaturę.
**`autofocus`** na polu daje mu fokus od razu po pokazaniu okna.

```html
<div data-submit="zaloguj">
  <input type="text" name="name" /> <input type="password" name="password" />
  <button data-action="zaloguj">Wejdź</button>
</div>
```

**Przycisk w wierszu listy** niesie numer w nazwie akcji: `data-attr-data-action="'wybierz_' + rzecz.id"` (numery
wysyłaj z Lua jako tekst), a skrypt czyta go przez `action:match("^wybierz_(%d+)$")`. Przykład:
[ekwipunek `rp`](../server/resources/rp_inventory/ui/inventory.rml).

`data-attr-...` i `data-class-...` zależne od wiersza dawaj na element **w środku** tego z `data-for`: inaczej przy
skracaniu listy RmlUi potrafi zapytać o usuniętą pozycję i zapisać ostrzeżenie w błędach okien.

Od jednego gracza serwer przyjmuje najwyżej **20 zdarzeń z okien na sekundę** (40 naraz); nadmiar pomija.

Serwer przyjmuje zdarzenia tylko z okien, które sam pokazał. **Wartości są niezaufane**: zmodyfikowany klient może
przysłać dowolne, także z przycisku, którego w oknie nie ma. Sprawdzaj w Lua, czy graczowi wolno.

## Wygląd

RmlUi nie ma wbudowanego stylu, więc klient dokłada pod Twój arkusz mały podstawowy: `div`, `p`, nagłówki, listy
i tabele układają się jak w HTML, a pola, przyciski, listy wyboru i paski przewijania są widoczne. Twoje reguły
wygrywają, jeśli są co najmniej tak szczegółowe (dla pól tekstowych `input.text`, nie samo `input`).

- Rozmiary podawaj w `dp`, żeby okno skalowało się z ekranem.
- To nie przeglądarka: nie wszystkie właściwości CSS istnieją. Opis RCSS jest w dokumentacji RmlUi.

## Błędy okien

Błędy okien (czego RmlUi nie umie przeczytać w `.rml` i `.rcss`, brakujące zmienne w danych, odmowa pokazania okna
albo przyjęcia danych, zła lista plików) klient zawsze zapisuje w `client.log`. Autor serwera może je też zobaczyć na
ekranie: `setPlayerFeature(gracz, "uierrors", true)` (w przykładzie `welcome` ustawienie `uiErrors`, np.
`setting welcome.uiErrors true` w `server.cfg`).

- Lista leży w lewym górnym rogu, nad wszystkimi oknami, i **nie dostaje myszy ani klawiatury**.
- Pokazuje ostatnie 8 różnych błędów (powtórzone z liczbą) i ich liczbę. Linie z miejscem w wyrażeniu (`^`) są tylko
  w `client.log`.
- Nowa lista plików (np. po restarcie zasobu ze zmienionym oknem) czyści błędy.
- Błędów Lua z serwera tu nie ma: są w konsoli serwera.

## Podgląd bez gry

`mdmp_ui_preview` (w paczce `tools`; po zbudowaniu ze źródeł w `dist\tools\`) pokazuje okna w DirectX 12. Zmiana
rozmiaru, mysz i klawiatura działają.

Sam zasób, z Twoimi danymi (nic nie idzie na serwer; akcje są wypisywane w konsoli):

W folderze z paczką `tools` obok paczki serwera (ze źródeł: `dist\tools\` i `dist\server\`):

```powershell
.\mdmp_ui_preview.exe --resource ..\MDMP-server\resources\welcome --data-file dane.json
```

Gdy zasób ma kilka okien, wskaż jedno: `--window ui/sklep.rml`. `dane.json` to to, co dałbyś w `data`, np.
`{"name":"Jagna","online":3,"clicks":0}`.

Z działającym serwerem, jako gracz, który ma tylko interfejs (dane i akcje są prawdziwe, skrypty reagują):

```powershell
.\mdmp_ui_preview.exe --server 127.0.0.1:7777 --name Podglad
```

Podgląd pamięta klucze serwerów osobno (`%TEMP%\mdmp_ui_preview\known_servers.txt`).

| Opcja | Znaczenie |
|---|---|
| `--size 1280x720` | rozmiar wnętrza okna w pikselach |
| `--scale 1.5` | ile pikseli ma `1dp` (domyślnie to, co Windows mówi o ekranie) |
| `--script "..."` | wykonuje po kolei polecenia i kończy, do sprawdzania bez rąk. Rozdzielone `;`: `wait:MS`, `size:SZERxWYS`, `minimize`, `maximize`, `restore`, `click:SELEKTOR`, `type:TEKST`, `key:enter\|tab\|backspace\|delete\|end`, `text:SELEKTOR`, `window:ZASÓB:PLIK` (czeka, aż okno się pokaże), `shot:PLIK.png`, `quit` |

Wartość pola o nazwie zaczynającej się od `password` jest wypisywana jako `***`. Kod wyjścia: 0, 1 (złe argumenty
albo brak startu), 2 (serwer zakończył połączenie), 3 (polecenie skryptu się nie udało).

Czego podgląd nie pokaże: gry pod spodem ani tego, jak mysz i klawiatura będą dzielone z grą.

## Dla autorów klienta

[`client/ui/ui_runtime.h`](../client/ui/ui_runtime.h) nie zależy od grafiki (dostaje renderer RmlUi z zewnątrz),
[`ui_dx12.h`](../client/ui/ui_dx12.h) to renderer DirectX 12 z RmlUi plus obrazki przez Windows (WIC). Testy:
[`test_ui.cpp`](../tests/test_ui.cpp).

**Jak okna trafiają na obraz gry:**

1. [`present_hook`](../client/game/present_hook.h) podmienia wpisy w tablicach metod DXGI i Direct3D (`Present`,
   `ResizeBuffers`, `ExecuteCommandLists`). Kodu nie zmienia. Kolejkę poleceń swapchaina odczytuje z jego pamięci, w tym
   miejscu, w którym trzyma ją własny swapchain próbny, i wierzy jej tylko wtedy, gdy widział ją przy pracy. DXGI nie
   daje innego sposobu, a pisać po buforze swapchaina wolno tylko z tej kolejki.
2. [`overlay`](../client/game/overlay.h) dla każdej klatki okna gry nagrywa własną listę poleceń i nie trzyma
   między klatkami niczego z gry.
3. [`game_ui`](../client/game/game_ui.h): RmlUi działa wyłącznie na wątku, który wyświetla klatki. Renderer RmlUi
   w „trybie gospodarza” (nasza zmiana, [`third_party/rmlui`](../third_party/rmlui/MDMP.md)) rysuje okna do własnej
   tekstury, a mały kompozytor nakłada ją na klatkę w jej formacie i dorysowuje kursor.

Testy bez gry: [`test_present_hook.cpp`](../tests/test_present_hook.cpp) i
[`test_game_ui.cpp`](../tests/test_game_ui.cpp) (udawana gra z własnym swapchainem, odczyt pikseli klatki).
