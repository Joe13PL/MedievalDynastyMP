# Mapy: edytor i zasób `rp_mapa`

Edytor map [`tools/map_editor.py`](../tools/map_editor.py) robi mapy dla serwera MDMP. Ma dwa tryby:

- **mapa własna**: nowy teren (siatka wysokości, malowane podłoże, woda) i obiekty na nim. Teren wychodzi z edytora
  jako modele `.glb` w kawałkach, które serwer ma wysyłać graczom, oraz jako siatka wysokości dla serwera (`getGroundZ`,
  wyszukiwanie drogi). Jedno i drugie zadziała razem z klientem map;
- **mapa gry**: obiekty na Valley, Oxbow albo Backwood, czyli na terenie samej gry, którego zmienić się nie da.

Obiekty to budynki i meble gry, własne modele `.glb`, wycinka rzeczy gry (drzew, kamieni, roślin), start nowych postaci,
nazwane miejsca, zakazy budowy i znaczniki z `[E]`. Serwer czyta je zasobem [`rp_mapa`](../server/resources/rp_mapa/main.lua).

Jak zrobić dużą mapę (granice rozmiaru, teren z PNG, powiększona dolina, polecenia bez okna, wgranie na serwer), opisuje
krok po kroku [mapy-duze.md](mapy-duze.md).

## Co działa z jakim klientem

| Część mapy | Z obecnym klientem | Uwagi |
|---|---|---|
| Budynki i meble gry, obrót wokół pionu | tak | budynek gotowy (`all`), sam szkielet (`frame`) albo fundament (`none`) |
| Wycinka (prostokąt) i usunięcie jednej rzeczy gry | tak | rzeczy znikają u wszystkich i nie da się ich zebrać |
| Start nowych postaci | tak | zapisuje się w bazie jak `setStart` |
| Nazwane miejsce („Okolica: …” na HUD) | tak | |
| Zakaz budowy (koło albo prostokąt) | tak | ziemia pod budynkami mapy też jest chroniona |
| Znacznik `[E]` z napisem i tekstem | tak | tekst pokazuje się na czacie po `E` |
| **Własny teren** (`.glb`) i ukrycie świata gry | tak, od wersji nowszej niż 0.20.0-alpha | klient i serwer z protokołem 24; 0.20.0-alpha go nie pokazuje |
| **Własne modele `.glb`**, pochylenie, przechylenie i skala | **nie** | wymaga nowego klienta; w edytorze można je już stawiać |

Gra jest zbudowana w Unreal Engine 4. Jej pliki `.pak` są podpisane, więc nowych poziomów do niej dodać się nie da.
Badanie (`client/game/research_model.cpp`, `docs/plan-v2.md`) pokazało, że klient umie w trakcie gry zrobić siatkę
z kolizją (`ProceduralMeshComponent`) i teksturę z pliku PNG. Na tym stoi własny teren:

1. `rp_mapa` czyta plik mapy, uruchamia zasób terenu z eksportu (`mapa_<nazwa>`, same pliki `.glb`) i woła
   `setMapTerrain`. Serwer bierze od tej chwili swój grunt z `data/terrain/mapa_<nazwa>.bin`, więc obiekty mapy,
   start i zwierzęta stoją na nowym terenie.
2. Gracz pobiera kawałki razem z innymi plikami serwera. Klient stawia je z kolizją, potem chowa całą dolinę gry
   (krajobraz, rośliny, skały, wodę, budynki, dźwięki) i dopiero wtedy wpuszcza postać.
3. Mapa bez startu daje start na środku terenu.

Sprawdzone 2026-12-19 w grze, jako nowy gracz, na mapie 512 × 512 m: kawałki w 2,2 s, schowanie doliny w 1 s,
z doliny nie zostaje nic widocznego, ławka mapy stoi. Klient i serwer 0.20.0-alpha (protokół 23) tego nie potrafią:
taką mapę wgrywaj tylko na serwer nowszy niż 0.20.0-alpha.

## Uruchomienie

Potrzebny jest Python 3.9 lub nowszy z `tkinter`, który instalator dla Windows ma w zestawie. Innych bibliotek nie
trzeba. W paczce narzędzi edytor uruchamia `edytor_map.bat`: sprawdza Pythona i mówi, czego brakuje.

```powershell
python tools\map_editor.py
```

```powershell
python tools\map_editor.py moja.mdmap
```

Bez okna:

| Polecenie | Robi |
|---|---|
| `python tools\map_editor.py --render mapa.mdmap obraz.png` | obraz mapy z góry, z obiektami |
| `python tools\map_editor.py --export mapa.mdmap FOLDER_SERWERA` | to samo co „Eksportuj na serwer” w oknie |
| `python tools\map_editor.py --new mapa.mdmap --size 2048x2048 --hills 60` | nowa mapa z terenem własnym (opcje w [mapy-duze.md](mapy-duze.md#wszystkie-polecenia-bez-okna)) |
| `python tools\map_editor.py --info mapa.mdmap` | rozmiar, wysokości, wielkość eksportu i uwagi |
| `python tools\map_editor.py --selftest` | sprawdza pliki edytora bez okna (uruchamia go też `ctest`) |

Katalogi budynków i mebli edytor czyta z `gamedata/` w repozytorium (jeśli są), z folderu serwera
(`data/rp_building/buildings.json`, `data/rp_furniture/furniture.json`) i z polskich nazw w
`server/resources/rp_building/names.lua`. Edytor sam znajduje serwer w folderze obok `tools\` (`server\`,
`MDMP-server\` albo innym z `mdmp_server.exe` i `resources\`), a inny wybiera się w menu
**Plik → Folder serwera…**. Wybór zapamiętuje plik `%USERPROFILE%\.mdmp\map_editor.json`. Rzeczy gry (drzewa, kamienie, rośliny) na mapie gry pochodzą z
`data/rp_gathering/<mapa>/`, a teren mapy gry z siatki `data/terrain/<mapa>.bin` albo `gamedata/grid_<mapa>.bin`.
Tak zapisuje je [`tools/make_terrain_grid.py`](../tools/make_terrain_grid.py).

## Nowa mapa

**Plik → Nowa mapa…** (Ctrl+N) pyta o nazwę, o mapę gry, na której stoi serwer, i o teren:

- **mapa gry**: teren gry tylko do odczytu, na nim obiekty;
- **kopia terenu mapy gry**: teren gry jako punkt wyjścia do własnego;
- **płaski** albo **wzgórza**: wymiary w metrach, odstęp siatki (2 m), wysokość i wielkość wzgórz, ziarno losowania;
- **z PNG**: szara mapa wysokości (8 albo 16 bitów) z najniższą i najwyższą wysokością w metrach.

Okno pokazuje od razu, ile punktów będzie miała siatka i ile pobiorą gracze. Mapa 1 km z siatką co 2 m to około 14 MB,
2 km około 56 MB, 4 km około 222 MB, a 8 km (największa przy odstępie 2 m) około 822 MB. Teren gry można później zamienić na własny:
**Mapa → Zrób z terenu mapy gry teren własny**.

## Okno

Po lewej są trzy karty:

- **Narzędzia**: narzędzie, pędzel (promień, siła, twardość), wysokość spłaszczania, podłoże do malowania,
  przyciąganie położenia i kąta, odstęp siatki;
- **Paleta**: budynki, meble i rodzaje obiektów z wyszukiwaniem, a także przycisk dodający własny model `.glb`;
- **Warstwy**: każda warstwa może być widoczna, zablokowana i „dla serwera”. Warstwa, która nie jest dla serwera,
  to szkic: zapisuje się w projekcie, ale serwer jej nie stawia. Pod spodem jest filtr rodzajów obiektów.

Na środku jest widok mapy z góry: cieniowanie terenu, podłoże, woda, poziomice, siatka, rzeczy gry i obiekty. Po prawej
są właściwości zaznaczonego obiektu: liczby w centymetrach i stopniach, zatwierdzane Enterem. Pod nimi lista
problemów (F7); kliknięcie w problem pokazuje obiekt.

### Skróty

| Klawisz | Robi |
|---|---|
| kółko myszy | przybliża i oddala |
| prawy albo środkowy przycisk, spacja + lewy | przesuwa widok |
| Home / F / F3 | cała mapa / do zaznaczenia / widok 3D |
| V, P | zaznacz i przesuń / wstaw z palety |
| 1–5 | teren: podnieś, obniż, wygładź, spłaszcz, nierówności |
| 6, L | maluj podłoże (trawa, ziemia, skała, piasek) / pomiar odległości i spadku |
| Esc | wraca do zaznaczania |
| Shift+klik, przeciągnięcie po pustym | dodaje do zaznaczenia / zaznacza prostokątem |
| strzałki (Shift: ×10) | przesuwa zaznaczone o krok siatki |
| Q/E albo Ctrl+kółko (Shift: o 1°) | obraca |
| +/- albo Shift+kółko | rozmiar stref, skala modeli; przy pędzlu: promień |
| Ctrl+klik przy „spłaszcz” | bierze wysokość spod kursora |
| Del, Ctrl+D, Ctrl+C / Ctrl+V | usuwa / powiela / kopiuje i wkleja w miejscu kursora |
| Ctrl+Z / Ctrl+Y | cofa / ponawia (obiekty i teren, 30 kroków; teren dużej mapy mniej, na 4 km 15) |
| Ctrl+N, Ctrl+O, Ctrl+S | nowa / otwórz / zapisz |
| F7 / F5 | sprawdza mapę / eksportuje na serwer |

**Edycja → Postaw na terenie** ustawia `z` zaznaczonych obiektów na grunt. **Edycja → Spłaszcz teren pod
zaznaczonymi budynkami** wyrównuje ziemię pod ich prostokątami.

### Widok 3D (F3)

Drugie okno na tę samą mapę: teren z cieniowaniem i podłożem, woda, obiekty jako bryły w kolorach rodzaju i obrys
pędzla. Narzędzie, pędzel, warstwy i cofanie są wspólne z oknem głównym, a zmiany widać od razu w obu.

| Mysz i klawisze w widoku 3D | Robi |
|---|---|
| lewy przycisk | pędzel terenu lub podłoża, wstawianie z palety, zaznaczanie i przesuwanie obiektów |
| prawy przycisk (przeciągnij) | obraca kamerę |
| środkowy przycisk albo W A S D | przesuwa kamerę |
| kółko / Home | bliżej, dalej / cała mapa |
| 1–6, V, P; Q/E; Del; Ctrl+Z, Ctrl+Y | jak w oknie głównym |

Strefę czyszczenia rysuje się i mierzy odległość w widoku z góry. Drzewa i kamienie mapy gry pokazują się dopiero po
przybliżeniu (poniżej 600 m). Bardzo duża mapa jest rysowana z co kilku punktów siatki (8 km: z co piątego), więc
drobne nierówności lepiej oglądać w widoku z góry. Widok korzysta z OpenGL Windows i niczego nie trzeba doinstalować;
gdy OpenGL nie działa, F3 pokazuje prosty nieruchomy podgląd. `python tools\map_editor.py --render3d mapa.mdmap obraz.png`
zapisuje taki widok bez otwierania okna.

### Kształtowanie terenu w grze

Na mapie z własnym terenem administrator (uprawnienie `rp.map`) pisze w grze `/teren`. Pędzel działa na ziemi kilka
metrów przed postacią, a każde pociągnięcie widzą od razu wszyscy.

| Klawisz | Robi |
|---|---|
| ↑ / ↓ | podnosi / obniża (dół poniżej poziomu wody staje się jeziorem) |
| → | wyrównuje do wysokości, na której stoi postać |
| ← | cofa ostatnie pociągnięcie |
| PgUp / PgDn | promień 2, 4, 8, 16, 32 m |
| Home / End | siła 25–400 cm |
| Insert | maluje koło pod pędzlem wybranym gruntem gry |
| Delete | następny grunt: trawy i lasy (brzozowy, klonowy, sosnowy), błoto, ziemia, zaorany piach, piach, śnieg |
| `/teren wszystko` | wybrany grunt na całym terenie (← cofa) |
| `/teren` | kończy |

Grunty to tekstury samej gry, wczytywane na komputerze gracza; nic z nich nie trafia do plików serwera ani paczek.
Granica malowania idzie po trójkątach siatki (przy oczku 2 m z dokładnością do około 2 m), bez płynnego przejścia.
Miejsca niemalowane mają obraz z eksportu.

Pociągnięcia zapisują się na serwerze w `data/rp_mapa/<mapa>.teren.json`. Plik dotyczy tego jednego terenu; program na
komputerze go nie wczytuje, więc po nowym eksporcie terenu o tej samej nazwie pociągnięcia nakładają się na nowy.

### Sprawdzanie (F7)

Edytor znajduje między innymi:

- obiekty poza mapą, bez gruntu, pod wodą albo budynek i start na stoku ponad 30°;
- budynki i meble spoza katalogu gry, model bez pliku;
- drugi start (liczy się pierwszy);
- mapę własną bez startu;
- teren wyższy albo niższy niż 327 m (siatka serwera tyle nie mieści) i eksport większy niż 1 GB.

## Plik projektu `.mdmap`

Projekt to archiwum zip, które edytor zapisuje i otwiera. Zawiera:

- `map.json` (format 2): nazwę, mapę gry, tryb (`custom` albo `game`), wymiary terenu, wodę, warstwy i obiekty;
- `heights.bin`: wysokości w centymetrach (float32, wiersz po wierszu, od `x0, y0`);
- `paint.bin`: cztery wagi podłoża na każdy wierzchołek;
- `models/`: własne modele `.glb`.

Do repozytorium nie wkładaj map zrobionych z danych gry (eksportów z `gamedata/`).

## Eksport na serwer (F5)

Eksport zapisuje do folderu serwera:

| Plik | Co to jest |
|---|---|
| `data/rp_mapa/<mapa gry>.json` | obiekty mapy dla `rp_mapa` (format 1, opisany niżej) |
| `resources/mapa_<nazwa>/` | tylko mapa własna: zasób z terenem dla klientów (`terrain/c_X_Y.glb`, `terrain/border.glb`: brzeg z kolizją (dno morza albo wzgórza z urwiskiem), `terrain/water.glb`: woda po horyzont, `terrain.json`, `models/`, `meta.xml`) |
| `data/terrain/mapa_<nazwa>.bin` | tylko mapa własna: siatka wysokości dla serwera, w formacie `make_terrain_grid.py`; obecny serwer czyta tylko siatkę mapy gry (`data/terrain/<mapa>.bin`), tę przeczyta razem z klientem map |

Nazwa zasobu powstaje z nazwy mapy: małe litery, bez polskich znaków, z przedrostkiem `mapa_`. Teren jest pocięty na
kawałki po 64 × 64 oczka siatki, a mapa większa niż 1024 takie kawałki (ponad 4 km co 2 m) po 128 × 128. Każdy kawałek
ma własny obraz podłoża (256 × 256, przy 128 oczkach 512 × 512) i kolizję. Pojedynczy plik może mieć najwyżej 16 MB,
a pliki graczy wszystkich zasobów serwera razem 1 GB (najwyżej 4096 plików).

Osie: punkt `(x, y, z)` w `.glb` to `(x, z, y) / 100` w grze. glTF ma oś Y w górę i metry, a gra ma oś Z w górę i
centymetry (tak samo jak w [`client/game/glb.h`](../client/game/glb.h)).

Po eksporcie wpisz `/mapa wczytaj` w grze albo uruchom serwer ponownie.

## Zasób `rp_mapa`

Gamemode `rp` włącza go sam. Czyta `data/rp_mapa/<mapa serwera>.json` przy starcie i po `/mapa wczytaj`. Gdy zasób
się zatrzymuje, wszystko, co postawił, znika, a rzeczy gry wracają.

| Ustawienie | Domyślnie | Robi |
|---|---|---|
| `file` | pusty, czyli `<mapa>.json` | inna nazwa pliku w `data/rp_mapa/` |
| `setStart` | `true` | start z mapy zmienia start nowych postaci (`exports.rp_characters:setStart`) |

| Komenda | Uprawnienie | Robi |
|---|---|---|
| `/mapa` | `rp.map` | mówi, ile obiektów stoi, ile rzeczy gry usunięto, ile pominięto i czy w tym miejscu wolno budować |
| `/mapa wczytaj` | `rp.map` | czyta plik jeszcze raz, na przykład po eksporcie z edytora |

Grupa `admin` ma `rp.*`, więc ma też `rp.map`. Innej grupie nadaje je admin komendą `/uprawnienie <grupa> rp.map dodaj`
([administracja](gamemode.md#administracja)).

Plik innej mapy (pole `map` inne niż mapa serwera), zepsuty JSON albo obiekt z błędem nie stawiają niczego złego.
W logu serwera pojawia się wtedy linia `map valley: object 7 (building) left out: ...` albo `the map file ... cannot be
read`, a `/mapa` mówi „Mapa niewczytana: …”. Po wczytaniu log mówi, co stoi:

```
the map valley: building 2, furniture 1, clear 1, remove 1, spawn 1, place 1, protect 1, marker 1; 4 of the game's things cleared, 2 left out
```

`exports.rp_mapa:getStart()` daje start mapy `{ x, y, z, yaw }` albo `nil`.
`exports.rp_building:reserve(właściciel, obszary)` (z tego korzysta `rp_mapa`) zastępuje obszary tego właściciela, na
których gracze nie mogą budować. Obszar to `{ x, y, radius }` albo `{ x, y, hx, hy, yaw }`; najwyżej 4000. Pusta lista
zwalnia obszary.

### Format `data/rp_mapa/<mapa>.json`

```json
{
  "format": 1,
  "map": "valley",
  "name": "Osada nad rzeką",
  "layers": [{ "id": "base", "name": "Mapa", "server": true }, { "id": "l1", "name": "Szkic", "server": false }],
  "objects": [
    { "id": 1, "type": "building", "row": "House1", "x": 8000, "y": 0, "z": 1250, "yaw": 0, "built": "all", "hx": 300, "hy": 300 },
    { "id": 2, "type": "spawn", "x": 500, "y": 500, "yaw": 90 }
  ]
}
```

Jednostki: `x`, `y`, `z` i rozmiary w centymetrach, `yaw` w stopniach od osi +X w stronę +Y. Bez `z` wysokość
bierze się z terenu mapy (`getGroundZ`). Obiekty warstw z `"server": false` serwer pomija. Plik może mieć najwyżej
4000 obiektów.

| `type` | Pola | Robi |
|---|---|---|
| `building` | `row` (wiersz `DT_ListOfBuildings`), `yaw`, `built` (`all`, `frame`, `none` albo maska części), `hx`, `hy` (połowy wymiarów, 300), `clear` (`true`) | budynek gry; ziemię pod nim (z metrem zapasu) czyści z rzeczy gry i chroni przed budową |
| `furniture` | `row` (wiersz `DT_ListOfFurniture`), `yaw` | mebel gry; chroni koło o promieniu 1 m |
| `clear` | `hx`, `hy` (1–5000), `yaw` | usuwa rzeczy gry z prostokąta |
| `remove` | `radius` (60, najwyżej 500) | usuwa rzeczy gry z małego koła, na przykład jedno drzewo |
| `spawn` | `yaw` | start nowych postaci, 110 cm nad gruntem; liczy się pierwszy |
| `place` | `name` (do 64 bajtów), `radius` | nazwane miejsce: „Okolica: …” na HUD, gdy postać jest w kole |
| `protect` | `radius` albo `hx`, `hy`, `yaw` | zakaz budowy dla graczy |
| `marker` | `label`, `prompt` (do 64 bajtów), `text` (do 300), `range` (250), `show` (3000) | znacznik 1 m nad ziemią; z `prompt` można go użyć `E` i wtedy `text` pokazuje się na czacie |
| `model` | `file`, `yaw`, `pitch`, `roll`, `scale`, `collision` | własny model; **jeszcze pomijany** (wymaga nowego klienta) |

Mapa własna ma też pole `terrain`: `{ "resource": "mapa_<nazwa>", "hideGameWorld": true, "manifest": {...} }`.
`manifest` to treść `terrain.json` z zasobu terenu: kawałki, granice, woda. Pliku z tym polem obecny `rp_mapa` nie
stawia, bo jego obiekty stoją na terenie, którego klient jeszcze nie pokazuje. W logu jest wtedy `the map file ... is of a
map with a terrain of its own`.

### Test

[`tests/test_map.cpp`](../tests/test_map.cpp) sprawdza, czy działa:

- wczytanie pliku i to, co widzi gracz (budynki, mebel, wycięte rzeczy, start, miejsce, znacznik z `E`);
- `/mapa` z uprawnieniem i bez, a także obszary chronione;
- `/mapa wczytaj` po zmianie pliku;
- odrzucenie pliku innej mapy, zepsutego JSON-a i mapy z własnym terenem, którego zasobu nie ma;
- sprzątanie po zatrzymaniu zasobu.

`ctest -R map` uruchamia go razem z testem edytora (`--selftest`).
