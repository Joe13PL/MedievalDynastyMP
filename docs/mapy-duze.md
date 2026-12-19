# Duża mapa: jak ją zrobić krok po kroku

Ta instrukcja prowadzi od pustego folderu do dużej mapy wgranej na serwer. Edytor, jego okno, skróty i formaty plików
opisuje [mapy.md](mapy.md). Tu jest to, co dotyczy dużych map: ile można, czym to zrobić i w jakiej kolejności.

## Najpierw: co dziś widać w grze

| Co | Widać w grze dziś? |
|---|---|
| Obiekty na mapie gry (Valley, Oxbow, Backwood): budynki, meble, wycinka, start, miejsca, zakazy budowy, znaczniki | **tak**, zasobem `rp_mapa` |
| **Własny teren**, czyli nowa, większa mapa z wysokościami, podłożem i wodą | **tak, od wersji nowszej niż 0.20.0-alpha** (protokół 24) |

Klient pobiera teren z serwera, stawia go z kolizją, chowa całą dolinę gry i dopiero wtedy wpuszcza postać. Serwer
bierze swój grunt z eksportu, więc obiekty mapy, start i zwierzęta stoją na nowym terenie. Klient i serwer
0.20.0-alpha tego nie potrafią: mapę z własnym terenem wgrywaj tylko na serwer nowszy, a gracze muszą mieć nowy
klient.

Jeśli „większa mapa” ma działać od razu, trzeba ją zbudować na mapie gry. Dolina (Valley) ma około 2,6 × 2,1 km. Można
na niej stawiać wioski i zakazy budowy, wycinać lasy i nazywać miejsca (zob. [mapy.md](mapy.md)).

## Co jest potrzebne

| Co | Skąd | Po co |
|---|---|---|
| Narzędzia MDMP: `edytor_map.bat`, `map_editor.py`, folder `mapedit/` | paczka `MDMP-mapy` (sama do map) albo `MDMP-tools` (od wersji nowszej niż 0.20.0-alpha) | edytor map (okno i polecenia bez okna) |
| Python 3.9 lub nowszy z `tkinter` | <https://www.python.org/downloads/>; w instalatorze zostaw zaznaczone „tcl/tk and IDLE” | edytor jest w Pythonie i innych bibliotek nie potrzebuje |
| Paczka serwera `MDMP-server` rozpakowana obok narzędzi | paczka serwera | edytor bierze z niej katalogi budynków i mebli oraz teren map gry, a eksport zapisuje do niej |
| Program graficzny, który zapisuje szary PNG 16-bitowy (na przykład GIMP albo Krita) | dowolny | gdy teren ma powstać poza edytorem albo z powiększonego terenu doliny |
| Blender (niekonieczny) | <https://www.blender.org/> | własne modele `.glb` (domy, skały, mosty) |

Układ folderów po rozpakowaniu:

```
MDMP\
  MDMP-server\      mdmp_server.exe, resources\, data\ ...
  MDMP-mapy\        edytor_map.bat, map_editor.py, mapedit\, docs\ (albo MDMP-tools\ z tymi samymi plikami)
```

Edytor sam znajduje serwer w folderze obok (`MDMP-server`, `server` albo innym, w którym jest `mdmp_server.exe` i
`resources\`). Inny serwer wybierzesz w menu **Plik → Folder serwera…**.

## Jak duża może być mapa

Teren to siatka punktów co tyle metrów, ile ustawisz w polu „Co ile wierzchołek”. Większy odstęp pozwala zrobić większą
mapę z tej samej liczby punktów, ale teren jest wtedy mniej dokładny: na przykład drogi i brzegi wychodzą grubsze.

| Granica | Ile | Co z niej wynika |
|---|---|---|
| Punkty siatki | około 16,8 mln (4097 × 4097) | 8 × 8 km co 2 m albo 16 × 16 km co 4 m |
| Pliki graczy wszystkich zasobów serwera razem | 1 GB | mapa 8 × 8 km co 2 m to około 822 MB; reszta zostaje na interfejs, ubrania i modele |
| Jeden plik zasobu | 16 MB | kawałek terenu ma 0,2–0,85 MB, więc ta granica nie przeszkadza |
| Liczba plików graczy | 4096 | mapa ponad 4 km co 2 m dzieli się na kawałki po 128 oczek zamiast 64, więc ma najwyżej 1024 kawałki |
| Wysokości w siatce serwera | od -327 do 327 m | wyższe góry gracz zobaczy, ale serwer (NPC, zwierzęta) będzie je widział ucięte |

Wymiary i czasy zmierzone na zwykłym komputerze:

| Mapa | Siatka | Kawałki | Pobierają gracze | Wzgórza | Eksport |
|---|---|---|---|---|---|
| 512 × 512 m co 2 m | 257 × 257 | 16 | około 3,5 MB | 0,5 s | 2,5 s |
| 1 × 1 km co 2 m | 513 × 513 | 64 | około 14 MB | 2 s | 7 s |
| 2 × 2 km co 2 m | 1025 × 1025 | 256 | około 56 MB | 7 s | 24 s |
| 4 × 4 km co 2 m | 2049 × 2049 | 1024 | około 222 MB | 31 s | 98 s |
| 8 × 8 km co 4 m | 2049 × 2049 | 1024 | około 222 MB | 31 s | 98 s |
| **8 × 8 km co 2 m** (największa) | 4097 × 4097 | 1024 (po 128 oczek) | około 822 MB | 2 min | 6,5 min |
| 16 × 16 km co 4 m (największa) | 4097 × 4097 | 1024 (po 128 oczek) | około 822 MB | 2 min | 6,5 min |
| dla porównania: dolina gry | 1033 × 833 co 2,5 m | | | | |

Zmierzone w grze na mapie 8 × 8 km co 2 m (klient i serwer na jednym komputerze, 2026-12-19):

| Co | Ile |
|---|---|
| Pierwsze pobranie 865 MB przy domyślnym limicie 4 MB/s na gracza (`download_kbps` w `server.cfg`) | 3 min 26 s |
| Postawienie 1026 kawałków z kolizją (ekran logowania widać w tym czasie) | 76–77 s |
| Ukrycie doliny gry | około 3 s |
| Wejście z plikami już pobranymi (drugi i następny raz) | około 1 min 30 s |

Na mapie tej wielkości pojedyncze klatki zatrzymują się w czasie wejścia na najwyżej 140 ms (kawałek terenu) i 190 ms
(ukrywanie doliny). W świecie gra ma potem około 55 klatek na sekundę.

Rada: mapa do 2 × 2 km co 2 m wygodnie się edytuje i szybko pobiera. Największa mapa, 8 × 8 km co 2 m, ma około
822 MB. Tyle pobierze każdy gracz przed pierwszym wejściem na serwer, a serwer trzyma te pliki w pamięci, więc
potrzebuje na nie około 1 GB RAM więcej. Na VPS-ie z 2 GB pamięci lepiej zostać przy mapie do 4 × 4 km.

Klient 0.20.0-alpha przyjmuje najwyżej 256 MB plików z serwera i nie pokazuje własnego terenu. Każda mapa z własnym
terenem wymaga więc nowego klienta.

Okno **Nowa mapa** pokazuje te liczby, zanim mapa powstanie, a **Mapa → Informacje o mapie** pokazuje je dla mapy
już otwartej. Z wiersza poleceń zrobi to `.\edytor_map.bat --info mapa.mdmap`. Za dużej siatki edytor nie zrobi, a od
razu podpowie, jaki odstęp ustawić.

Na dużej mapie wzgórza i eksport trwają długo: na mapie 8 × 8 km co 2 m wzgórza 2 minuty, eksport 6,5 minuty, a samo
otwarcie mapy 20 sekund. Okno w tym czasie nie odpowiada, więc trzeba zaczekać. Potem pędzle i przesuwanie widoku
działają bez opóźnień. Edytor zajmuje wtedy do 0,8 GB pamięci. Cofanie zmian terenu (Ctrl+Z) pamięta na mapie
4 × 4 km 15 kroków, a na 8 × 8 km 3 kroki zamiast 30, żeby kopie terenu nie zajęły więcej niż około 0,5 GB.

## Krok 1: teren

Wybierz jedną z trzech dróg.

### a) Wzgórza z edytora

Uruchom `edytor_map.bat` (dwa razy kliknij go w folderze narzędzi), potem **Plik → Nowa mapa…**. Wybierz „wzgórza losowe” i ustaw:

- rozmiar, na przykład 2048 × 2048 m;
- odstęp siatki: 2 m;
- wysokość wzgórz w metrach;
- wielkość wzgórz: większa daje łagodniejsze, szersze wzgórza;
- ziarno losowania: inna liczba daje inny teren.

To samo bez okna (okno nie zawiesza się wtedy na czas losowania):

```powershell
.\edytor_map.bat --new wielka.mdmap --size 2048x2048 --cell 2 --hills 60 --feature 400 --seed 7 --water 0 --name "Wielka dolina"
```

Polecenie zapisuje projekt `wielka.mdmap`. Stawia start nowych postaci na suchym lądzie najbliżej środka i wypisuje,
co powstało. Projekt otworzysz potem w oknie: `.\edytor_map.bat wielka.mdmap`.

### b) Mapa wysokości z innego programu (PNG)

Programy do terenu i programy graficzne zapisują teren jako szary obrazek: im jaśniej, tym wyżej.

1. Zrób szary PNG, najlepiej 16-bitowy (8 bitów daje tylko 256 stopni wysokości, a na dużej mapie widać schodki).
2. Jeden piksel to jeden punkt siatki. Obrazek 4097 × 4097 przy odstępie 2 m daje mapę 8 × 8 km, 2049 × 2049 daje
   4 × 4 km, a 1025 × 1025 daje 2 × 2 km. Większego niż 4097 × 4097 pikseli edytor nie przyjmie.
3. Zapamiętaj, jakiej wysokości w metrach ma odpowiadać czerń, a jakiej biel.
4. W edytorze wybierz **Plik → Nowa mapa… → z obrazka PNG**, podaj plik, odstęp siatki oraz wysokość czerni i bieli.
   Bez okna:

```powershell
.\edytor_map.bat --new wyspy.mdmap --png wyspy.png --cell 2 --low -20 --high 140 --water 0
```

Góra obrazka to północ mapy (największe `y`).

### c) Powiększona dolina gry

1. **Plik → Nowa mapa… → kopia terenu mapy gry**, mapa `valley`. Potrzebny jest teren doliny z paczki serwera z danymi
   gry (`data/terrain/valley.bin`).
2. **Plik → Zapisz mapę wysokości (PNG 16 bit)…**. Edytor powie, jakim wysokościom odpowiadają czerń i biel. Zapisz
   te liczby.
3. W programie graficznym powiększ płótno obrazka (na przykład z 1033 × 833 do 1633 × 1433 pikseli, czyli z około
   2,6 × 2,1 km do 4,1 × 3,6 km) i dorysuj nowe ziemie dookoła. Obrazek musi zostać szary i 16-bitowy (w GIMP-ie: **Obraz → Precyzja → 16 bitów**).
4. **Plik → Nowa mapa… → z obrazka PNG**. Odstęp siatki ustaw na 2,5 m (tyle ma dolina), a czerń i biel na liczby
   z punktu 2.

Środek nowej mapy leży w punkcie 0, 0, a nie tam, gdzie środek doliny w grze. Dlatego obiekty stawia się dopiero po
powiększeniu terenu. Podłoże też maluje się po powiększeniu, bo PNG niesie tylko wysokości.

## Krok 2: dopracowanie terenu

W oknie edytora:

- pędzle 1–5 podnoszą, obniżają, wygładzają i spłaszczają teren albo dodają nierówności; promień zmienisz klawiszami
  +/- albo Shift+kółkiem;
- pędzel 6 maluje podłoże: trawę, ziemię, skałę i piasek. Ziemia (drogi) jest dla NPC drogą w siatce serwera;
- **Mapa → Poziom wody…** ustawia jedną wodę na całą mapę. Dno ponad 60 cm pod wodą jest w siatce serwera zablokowane;
- **F3** pokazuje podgląd 3D.

Na dużej mapie pracuj w przybliżeniu: kółkiem przybliżysz widok, Home pokaże całą mapę.

## Krok 3: obiekty

Paleta po lewej ma budynki i meble gry, a także start, miejsca, zakazy budowy, znaczniki i własne modele `.glb`.
Szkice trzymaj na osobnej warstwie z wyłączonym „dla serwera”: zapisują się w projekcie, ale serwer ich nie stawia.
Plik serwera może mieć najwyżej 4000 obiektów.

## Krok 4: sprawdzenie i zapis

1. **F7** (Mapa → Sprawdź mapę) wypisuje obiekty poza mapą, pod wodą albo na stromym stoku, brak startu, teren poza
   zakresem siatki serwera i eksport większy niż 1 GB. Kliknięcie w uwagę pokazuje obiekt.
2. **Mapa → Informacje o mapie** pokazuje rozmiar, wysokości i to, ile pobiorą gracze.
3. **Ctrl+S** zapisuje projekt `.mdmap`. Mapa 4 × 4 km zajmuje około 15 MB, a 8 × 8 km około 60 MB. Projekt jest jedynym plikiem, z którego
   da się dalej edytować, więc trzymaj jego kopię.

## Krok 5: eksport na serwer

**F5** (Mapa → Eksportuj na serwer) zapisuje do folderu serwera:

| Plik | Co to jest |
|---|---|
| `resources/mapa_<nazwa>/` | zasób z terenem dla graczy: kawałki `.glb`, brzeg wokół mapy, woda, `terrain.json`, własne modele |
| `data/rp_mapa/<mapa gry>.json` | obiekty mapy dla `rp_mapa` |
| `data/terrain/mapa_<nazwa>.bin` | wysokości terenu dla serwera |

To samo bez okna:

```powershell
.\edytor_map.bat --export wielka.mdmap ..\MDMP-server-kopia
```

Na końcu eksport pisze, ile MB pobiorą gracze. Najpierw eksportuj do kopii folderu serwera (tu `MDMP-server-kopia`)
i obejrzyj mapę w grze: dlaczego, mówi krok 6.

## Krok 6: wgranie na prawdziwy serwer

**Mapa na terenie gry** (tryb „mapa gry”) działa od razu. Jeśli serwer stoi gdzie indziej, na przykład na VPS-ie
z Linuksem, skopiuj na niego plik `data/rp_mapa/<mapa gry>.json` w to samo miejsce względem folderu serwera. Potem w grze
wpisz `/mapa wczytaj` (potrzebne jest uprawnienie `rp.map`) albo uruchom serwer ponownie.

**Mapa z własnym terenem** potrzebuje serwera i klienta nowszych niż 0.20.0-alpha (protokół 24). Skopiuj na serwer
trzy rzeczy z eksportu: folder `resources/mapa_<nazwa>`, plik `data/terrain/mapa_<nazwa>.bin` i plik
`data/rp_mapa/<mapa gry>.json`. Potem uruchom serwer ponownie albo wpisz w grze `/mapa wczytaj` (uprawnienie
`rp.map`). Serwer pisze wtedy `[terrain] N piece(s) of mapa_<nazwa>, the game's world hidden`. Gracze, którzy wchodzą,
pobierają teren przed wejściem; ci, którzy już są w świecie, dostają go od razu i trafiają na start mapy
(`the map's own terrain is on: N player(s) to the map's start`). Uważaj na te rzeczy:

- wyłączenie własnego terenu (plik mapy bez niego i `/mapa wczytaj`) zostawia graczy w świecie na starym terenie:
  ich klient ma dolinę schowaną aż do ponownego uruchomienia gry, więc dolinę zobaczą dopiero po nim;
- w wodzie mapy z własnym terenem nie da się pływać: postać, która wejdzie po pierś, wraca na ostatnie suche
  miejsce;
- eksport zastępuje plik `data/rp_mapa/<mapa gry>.json`, czyli obiekty, które już stoją na mapie gry;
- start nowych postaci z mapy własnej `rp_mapa` zapomina, gdy wrócisz do mapy bez własnego terenu (wtedy znów
  obowiązuje start gry albo ten z pliku mapy);
- serwer 0.20.0-alpha takiej mapy nie pokaże: `/mapa` mówi wtedy „Mapa niewczytana: …”, a obiekty mapy nie stają.

## Gdy coś nie działa

| Objaw | Co zrobić |
|---|---|
| `.\edytor_map.bat` pisze, że nie ma Pythona albo tkinter | zainstaluj Pythona z python.org; jeśli już jest, uruchom jego instalator, wybierz **Modify** i zaznacz „tcl/tk and IDLE” |
| „Za duża siatka” | zwiększ odstęp siatki (edytor podaje, do ilu) albo zmniejsz mapę |
| „Eksport będzie miał około …” ponad 1 GB | to samo: większy odstęp albo mniejsza mapa |
| „Teren sięga od … do … m” | obniż góry albo przesuń cały teren w dół: wczytaj PNG jeszcze raz z mniejszymi wysokościami czerni i bieli |
| Okno nie odpowiada | na dużej mapie wzgórza trwają do 2 minut, a eksport do 7 minut; teren wylosujesz też bez okna (`--new`) |
| Paleta nie ma budynków gry | edytor nie znalazł serwera: **Plik → Folder serwera…** i wskaż folder z `mdmp_server.exe` |
| Nie ma „kopii terenu mapy gry” | potrzebna jest paczka serwera z danymi gry (`data/terrain/valley.bin`) |

## Wszystkie polecenia bez okna

Polecenia wpisuje się w PowerShellu albo w wierszu poleceń, w folderze narzędzi.

| Polecenie | Robi |
|---|---|
| `.\edytor_map.bat` | okno edytora |
| `.\edytor_map.bat mapa.mdmap` | okno z tym projektem |
| `.\edytor_map.bat --new mapa.mdmap --size 2048x2048 --cell 2 --hills 60` | nowy projekt z wzgórzami |
| `.\edytor_map.bat --new mapa.mdmap --png teren.png --cell 2 --low -20 --high 140` | nowy projekt z mapy wysokości |
| `.\edytor_map.bat --info mapa.mdmap` | rozmiar, wysokości, wielkość eksportu, uwagi |
| `.\edytor_map.bat --render mapa.mdmap obraz.png` | obraz mapy z góry, z obiektami |
| `.\edytor_map.bat --export mapa.mdmap FOLDER_SERWERA` | eksport na serwer |
| `.\edytor_map.bat --selftest` | sprawdza, czy edytor działa |

Opcje `--new`: `--size SZERxWYS` (w metrach, domyślnie 1024x1024), `--cell` (odstęp siatki w m, domyślnie 2),
`--hills` (wysokość wzgórz w m), `--feature` (wielkość wzgórz w m, 300), `--seed` (1), `--png`, `--low` i `--high`
(wysokość czerni i bieli w m), `--water` (poziom wody w m), `--name`, `--map` (`valley`, `oxbow` albo `backwood`:
mapa gry, na której stoi serwer).

Na Linuksie i bez pliku `.bat` każde z tych poleceń działa także jako `python3 map_editor.py …`.
