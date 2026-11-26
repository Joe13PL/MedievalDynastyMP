# Okna serwera (RmlUi)

**Stan:** okna rysują się **w grze** i reagują na mysz i klawiaturę, działają też w programie podglądu
`mdmp_ui_preview` i w testach. W grze sprawdzone na jednym komputerze, z generowaniem klatek XeFG włączonym
i wyłączonym ([co sprawdzono, a czego nie](roadmap.md#s3b-okna-w-grze-2026-11-26)).

Okna to dokumenty [RmlUi 6.3](https://mikke89.github.io/RmlUiDoc/) (`.rml` z arkuszami `.rcss`, podobne do HTML i CSS).
Nie ma w nich skryptów: o tym, co i kiedy widać, decyduje Lua na serwerze.

## W grze

- Gdy serwer pokazuje okno **modalne**, mysz i klawiatura należą do okien: gra nie dostaje naciśnięć, ruchu myszy ani
  obrotu kamery. **Puszczenia** klawiszy i przycisków dostaje zawsze, żeby nic nie zostało w niej wciśnięte.
  Alt+Tab, Alt+F4 i inne skróty systemowe działają jak zwykle.
- **F10** to wyjście awaryjne gracza: chowa okna i oddaje sterowanie grze; drugie F10 przywraca. Działa niezależnie od
  skryptów serwera.
- Gra ukrywa kursor Windows, więc przy oknach modalnych klient **rysuje własny**.
- Po utracie serwera klient pokazuje **własne** okno (`client/game/own_windows.h`), którego serwer nie wysyła i nie
  może zastąpić; pojawia się także po wcześniejszym ukryciu okien `F10`.
- Rozmiar okien zależy od wysokości obrazu: `1dp` to 1 piksel przy 1080 liniach, 2 piksele przy 2160 (podgląd bez gry
  bierze skalowanie z ustawień Windows).
- Ctrl+C, Ctrl+X i Ctrl+V w polach używają schowka Windows.
- **Czego jeszcze nie ma:** pada (gra dostaje go także przy otwartym oknie), wysyłania formularza klawiszem Enter,
  klawiszy z Lua (`bindKey`) i okien błędów dla autora serwera (błędy okien są w `client.log`).

## Pliki

- Okno i wszystko, czego używa, trzeba wymienić w `meta.xml` jako `<file>`. Gracz pobiera tylko te pliki.
- Typy: `.rml .rcss .png .jpg .jpeg .webp .tga .ttf .otf`. Nazwy: małe litery, cyfry, `_ - .`.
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

Serwer przyjmuje zdarzenia tylko z okien, które sam pokazał. **Wartości są niezaufane**: zmodyfikowany klient może
przysłać dowolne, także z przycisku, którego w oknie nie ma. Sprawdzaj w Lua, czy graczowi wolno.

Klawisz Enter nie wysyła jeszcze formularza, a klawiszy z Lua (`bindKey`) jeszcze nie ma.

## Wygląd

RmlUi nie ma wbudowanego stylu, więc klient dokłada pod Twój arkusz mały podstawowy: `div`, `p`, nagłówki, listy
i tabele układają się jak w HTML, a pola, przyciski, listy wyboru i paski przewijania są widoczne. Twoje reguły
wygrywają, jeśli są co najmniej tak szczegółowe (dla pól tekstowych `input.text`, nie samo `input`).

- Rozmiary podawaj w `dp`, żeby okno skalowało się z ekranem.
- To nie przeglądarka: nie wszystkie właściwości CSS istnieją. Opis RCSS jest w dokumentacji RmlUi.

## Podgląd bez gry

`mdmp_ui_preview` (w `dist\tools\`) pokazuje okna w DirectX 12. Zmiana rozmiaru, mysz i klawiatura działają.

Sam zasób, z Twoimi danymi (nic nie idzie na serwer; akcje są wypisywane w konsoli):

```powershell
dist\tools\mdmp_ui_preview.exe --resource dist\server\resources\welcome --data-file dane.json
```

Gdy zasób ma kilka okien, wskaż jedno: `--window ui/sklep.rml`. `dane.json` to to, co dałbyś w `data`, np.
`{"name":"Jagna","online":3,"clicks":0}`.

Z działającym serwerem, jako gracz, który ma tylko interfejs (dane i akcje są prawdziwe, skrypty reagują):

```powershell
dist\tools\mdmp_ui_preview.exe --server 127.0.0.1:7777 --name Podglad
```

Podgląd pamięta klucze serwerów osobno (`%TEMP%\mdmp_ui_preview\known_servers.txt`). `--size`, `--scale` i `--script`
(klikanie, pisanie, zmiana rozmiaru, zrzuty PNG) opisuje początek [`ui_preview.cpp`](../tools/ui_preview.cpp).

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
