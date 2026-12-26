# Plan v2: jak w singlu, a o wszystkim decyduje serwer

> This planning document is kept in Polish.

**Zatwierdzony** (2026-11-28), w N3 wariant **B**: nasz kreator w stylu `kit`. Plan [M0–M15](roadmap.md) jest zrobiony. Cel nowego etapu: wejście jak
w grze, kreator postaci z podglądem na żywo, okna w Twoim stylu (`kit`) i mechaniki z singla przeniesione do
skryptów serwera, tak samo albo lepiej.

## Zasada, która zostaje

O wszystkim decyduje serwer. Gra klienta pokazuje i prosi, serwer sprawdza i zapisuje. Wszystkie zasady są w Lua.

## N1. Szybkie wejście, logowanie już w świecie

Dziś okno logowania pojawia się w menu głównym, a świat wczytuje się dopiero po wyborze postaci. Nowa kolejność:

1. launcher uruchamia grę, a klient od razu wczytuje świat, bez czekania na logowanie;
2. gracz trafia do „poczekalni”: własny wymiar (nikt go nie widzi), postać stoi, widoki z gry w tle;
3. tam logowanie i wybór postaci, a dopiero po nich przejście na zapisane miejsce.

W większości to zmiana w Lua (`rp`): `spawnPlayer` od razu po `onPlayerReady`, z osobnym wymiarem. Do sprawdzenia
w grze: ile trwa wejście, co widać podczas ładowania i czy w poczekalni na pewno nic nie można zrobić.

**Gotowe, gdy:** od uruchomienia launchera do okna logowania w świecie nic nie trzeba klikać, a przed zalogowaniem
gracz nie dosięga niczego.

**Zrobione** (w `rp_characters` i `rp_auth`, bez zmian w C++). Testy: świat przed logowaniem, osobny wymiar, brak
innych graczy i obiektów, przejście po wyborze postaci; wszystkie 16 zestawów bez błędów. W grze (jeden komputer):
od startu launchera do okna logowania **24 s** bez żadnego kliknięcia (połączenie po 10 s, świat od 14 s, postać po
23 s). Okno pojawia się przy ok. 95% paska wczytywania, chwilę później widać świat. W grze sprawdzone też założenie
konta w poczekalni, a przy próbie N2 logowanie, nowa postać i przejście do świata. Że w poczekalni nie widać innych
graczy ani obiektów, sprawdzają tylko testy (w grze był jeden gracz).

## N2. Okna z zestawu `kit`

- Zestaw trafia do osobnego zasobu motywu, a pozostałe zasoby go dołączają (`<include>`). Okna `rp` przechodzą na jego
  klasy: ramki, przyciski, sloty, paski, banery, ikony.
- Sprawdzanie w `mdmp_ui_preview` ze zrzutami ekranu, potem w grze.
- Fonty Cinzel i Alegreya (SIL OFL 1.1) pobrane za zgodą z github.com/google/fonts (commity `3dd7884` i `1b1793b`,
  sumy git zgodne).
- Zestaw jest Twój: trafi do repozytorium i do paczek, jeśli masz do niego takie prawa.

**Zrobione:** zasób `rp_theme` (kit i fonty), podgląd okien czyta też sąsiednie zasoby, wszystkie okna `rp` w nowym
stylu. Testy: wszystkie 16 zestawów bez błędów; każde okno ma zrzut z podglądu (1280×720, przykładowe dane) bez
ostrzeżeń RmlUi. W grze (jeden komputer) sprawdzone: logowanie, postacie, wygląd, HUD, potrzeby, czat z polem
wpisywania (polskie znaki) i ekwipunek z wybranym przedmiotem. **Tylko w podglądzie i testach:** śmierć, bank,
sklep, handel i panel administracji. Znaczniki nad obiektami świata rysuje klient i nie mają jeszcze tego stylu.
Okno wyglądu zastąpi kreator z N3.

## N3. Kreator postaci jak w singlu

Gra ma własny kreator (`UI_CharacterCreator_C`) z podglądem postaci (osobny „renderer”), otwierany przez
`PC_Player.ToggleCharacterCreator`. Wynik to numery wyborów (`FST_PlayerModulesIDs`: twarz, skóra, oczy, włosy,
broda, blizny, piegi, makijaż, głos) oraz płeć i wiek. Postać przyjmuje je przez `ApplyCharacterCreatorParams_BPI`.
Dane pochodzą z nagłówków z UE4SS i tabeli `DT_CharacterCreator_Presets`. **W działaniu niesprawdzone.**

Dwie drogi:

| | A: kreator gry | B: nasz kreator w stylu `kit` |
|---|---|---|
| wygląd i obsługa | dokładnie jak w singlu | Twój zestaw; podgląd z renderera gry |
| kto steruje | gra; klient przechwytuje „Akceptuj” i wysyła wybory serwerowi | serwer (RmlUi + Lua), jak reszta okien |
| zasady serwera (np. co wolno wybrać) | tylko po zatwierdzeniu: odrzuca i otwiera od nowa | w trakcie wybierania |
| ryzyko | kreator gry może chcieć rzeczy z singla (imię, zapis, DLC) | trzeba samemu sterować podglądem i kamerą |
| praca | mniejsza | większa |

W obu serwer sprawdza zakresy wyborów i sam je przechowuje. **Osobne ryzyko:** inni gracze muszą wyglądać tak samo.
Dziś ich postacie są złożone z części mieszkańców (M13). Trzeba zbadać, jak zbudować cudzą postać z numerów kreatora
(np. renderer gry albo `SetCustomizedCharacterModules_Single` na pomocniczej postaci).

**Gotowe, gdy:** nowa postać powstaje w kreatorze ze zmianami widocznymi na żywo, wygląda tak samo po ponownym
wejściu, a inny gracz (bot i druga gra) widzi to samo.

**Zrobione (wariant B).** Klient otwiera kreator gry (`ToggleCharacterCreator` w trybie `CharacterCreator`), zostawia
z niego tylko obraz postaci i wkłada w jego renderer wybory od serwera (protokół 10, `setPlayerCreator`). Okno
w stylu `kit` ma zakładki jak gra, a o wszystkim decyduje `rp_characters`: twarz i ciało wybiera się raz, w świecie
`/wyglad` to balwierz. Testy: wszystkie 16 zestawów bez błędów. W grze (jeden komputer i bot): postać sprzed
kreatora przechodzi przez niego przed wejściem; płeć, fryzura, zarost i kolor włosów zmieniają się na żywo; kamera
twarzy, obrót myszą, „Gotowe”, wejście do świata i balwierz działają; bot-kobieta ma w grze twarz i fryzurę
z kreatora. **Niesprawdzone:** druga gra (2PC), zakładki „Kształt”, „Oczy” i „Skóra” na obrazie, czapki z fryzurą
z kreatora, dokładne kolory twarzy innych w pełnym słońcu. Kształtów oczu, nosa, ust i uszu inni nie widzą. Gotowych
postaci z gry (16 presetów) nie ma.

## N4. Przedmioty z gry

**Zrobione.** Platforma: każdy stos ma `uses` (trwałość albo porcje) i `stamp` (dzień powstania), a operacja
`spend` zużywa jedną sztukę i w tej samej transakcji zamienia ją w to, co zostaje (`setItemStamp` daje dni). Katalog
619 przedmiotów robi właściciel serwera ze swojej gry (`tools/export_data.py` czyta teraz polskie nazwy,
`tools/make_items.py` robi plik w folderze danych serwera); w repozytorium go nie ma. Gamemode: waga, nazwy, opisy,
jedzenie, picie i zdrowie z gry, porcje bukłaka i wiader, studnia je napełnia, psucie się według gry (sezon to
domyślnie 3 dni; długość sezonu w singlu nie jest potwierdzona),
trwałość narzędzi zużywana pracą, kategorie i stan w oknie, kupiec płaci mniej za zużyte, `/przedmiot`.

Testy: wszystkie 16 zestawów na SQLite (w tym katalog zmyślony na potrzeby testu) i przedmioty, Roleplay,
gospodarka i baza na MariaDB. W grze z prawdziwym katalogiem (stara baza przeszła migrację): nazwy, `/przedmiot`,
`/daj`, porcje bukłaka i zaspokojone pragnienie, świeżość 100% i zgnicie jabłek po przyspieszeniu dni.
**Tylko w testach:** zużycie narzędzi pracą, napełnianie przy studni, mikstury i słone jedzenie.
**Brakuje:** ubierania ubrań, efektów mikstur i alkoholu, trucizny, trwałości samego bukłaka z wodą; ile trwałości
zabiera uderzenie w singlu, nie jest ustalone (prace zużywają po 5). Rzeczy sprzed tej zmiany nie mają daty i się
nie psują.

## N5. Rzemiosło

**Zrobione.** `tools/make_items.py` robi też `rp_crafting/recipes.json`: 350 receptur w 67 kategoriach z tabel gry.
Nowy zasób `rp_crafting`: `C` pod ręką, `E` w warsztacie; czas liczy serwer, każda sztuka to jedna transakcja
(składniki, porcje, zużycie narzędzia, wynik). Które kategorie ma który z 25 rodzajów warsztatów, odczytane z klas
warsztatów w działającej grze (klient badawczy dostał w tym celu w `hooks.cfg` polecenie `load`). Naprawiony błąd
z N4: przedmiot gry o nazwie zajętej przez gamemode (`torch`) mógł wyprzeć jego własny i gubić recepturę.

Testy: wszystkie 16 zestawów na SQLite (rzemiosło na zmyślonym katalogu i recepturach), Roleplay także na MariaDB.
W grze z prawdziwymi recepturami: `C`, kategorie i polskie nazwy, dwie kamienne siekiery (składniki zeszły,
siekiery są w ekwipunku), `/tp` do stołu warsztatowego i `E`. Dwie poprawki po tej próbie (czas sztuki nie rusza,
gdy brakuje na nią rzeczy; podpowiedź mówi, który to warsztat) i naprawę nazw sprawdzają testy, w grze nie.
**Niesprawdzone w grze:** zużycie narzędzia, porcje wody, pozostałe warsztaty i ich miejsca.
**Brakuje:** blokad technologii i doświadczenia (N7), mebli-warsztatów budowanych przez graczy (N8), animacji pracy.

## Launcher z oknem i paczki dla Windows i Linuksa

**Zrobione** (poza kolejnością, na prośbę). `mdmp_launcher_gui.exe` wygląda jak okna w grze (arkusze `kit`, to samo
RmlUi na DirectX 12) i ma ikonę właściciela projektu. Jak launcher G3MP: lista serwerów (z `servers.txt`, ulubione,
ostatnie), połączenie po adresie, szczegóły z liczbą graczy i kluczem (ostrzega, gdy jest inny niż zapamiętany), nick,
„Graj” i log; grę uruchamia przez konsolowy `mdmp_launcher.exe`. `tools\package.bat` robi `server-windows`,
`client-windows`, `tools-windows` i `server-linux.tar.gz` ([Linux](linux.md): cross-build Zigiem, glibc 2.29+,
tylko SQLite).

Sprawdzone: 16 zestawów testów; z rozpakowanych paczek bot dołączył do serwera Windows, a „Graj” w launcherze
uruchomiło grę aż do okna logowania; ostrzeżenie o innym kluczu. **Niesprawdzone:** serwer na Linuksie (tylko budowa
i budowa pliku), ekran o innej skali, drugi komputer. **Brakuje** (G3MP to ma): samoaktualizacji klienta z adresu
(wymaga hostingu i podpisywania plików).

## N6. Zbieranie: próba techniczna

**Wynik: da się.** (Valley, gra 2.7.0.5, jeden komputer; kod badawczy `client/game/research_foliage.cpp`, tylko
w kliencie badawczym.)

Drzewa, kamienie i rośliny to warstwy masowo rysowanych obiektów (`BP_MasterFoliage` i pochodne): w Valley 215
warstw i 824 473 obiekty (w tym ukryte etapy po zebraniu). Każda warstwa ma nazwę (`ID`, np. `pine_c`,
`mushroom_e`), a obiekty współrzędne świata.

| Pytanie | Odpowiedź |
|---|---|
| Czy klient rozpozna obiekt, w który patrzy gracz? | Tak. Przeszukanie obiektów przed kamerą trwa 15 ms i działa także dla roślin bez kolizji. Drzewa trafia też strzał promieniem silnika: oba wskazały tę samą sosnę |
| Czy każdy wskaże ten sam obiekt, także po restarcie? | Tak. Po restarcie gry 184 ze 185 grup warstw są identyczne, razem z kolejnością; jedyną różnicą był krzak, który gra sama schowała. Nazwa obiektu: rodzaj warstwy + X i Y w cm (przy 0,1% obiektów dwa stoją w tym samym punkcie: chować razem) |
| Czy da się go schować i przywrócić? | Tak (`UpdateInstanceTransform`, 10 km pod ziemię, tak robi też gra). Sprawdzone na sadzonce i sośnie: znika obraz i kolizja (postać przeszła przez miejsce pnia), a przywrócone wraca na miejsce |

**Projekt dalszej części** (serwer decyduje o wszystkim):

1. **Katalog obiektów** robiony przez właściciela serwera z jego gry, jak katalog przedmiotów (treść gry, nie do
   repozytorium): wszystkie obiekty (warstwa, X, Y, Z) i dane warstw (co dają, jakim narzędziem, po ilu sezonach
   odrastają). Dzięki niemu serwer wie, że obiekt istnieje, i nie wierzy klientowi na słowo.
2. **Serwer:** obiekt jest w katalogu, postać stoi przy nim (położenie przyjęte przez serwer), nie został zebrany,
   ma potrzebne narzędzie; potem jedna transakcja: przedmioty i zapis „zebrane, odrośnie w dniu N”.
3. **Klient:** wskazuje cel i tylko prosi; chowa i przywraca to, co każe serwer (przy wejściu cała lista zebranych,
   potem zmiany). Zebrane znika u wszystkich.

**Zrobione (2026-11-29).** Protokół 11: `ResourceKinds`, `Resources`, `UseResource`; w Lua `setResourceKinds`,
`setResourceTaken`, `onPlayerUseResource`. Klient: `client/game/resources.cpp` (siatka miejsc w `resource_index.h`,
chowanie i przywracanie, podpowiedź `[E]`). `tools/export_world.py` czyta z gry świat (Valley: 61 warstw, 595 310
obiektów) i dane warstw, `make_items.py` dzieli go na 235 kwadratów dla serwera. Gamemode: `rp_gathering` (ręką,
drzewa siekierą z kłodami na ziemi, złoża kilofem, odrastanie według gry).

Testy: 16 zestawów na SQLite (zbieranie na zmyślonym świecie: odmowy, narzędzia, kłody, spóźniony gracz, odrastanie,
restart), Roleplay także na MariaDB, fuzzer klienta bez znalezisk. W grze: podpowiedź „Zbierz: Patyki”, sadzonka
znikła, 3 patyki; „Zetnij: Świerk” siekierą, świerk znikł, gałęzie, pióra, kora i 3 kłody obok pnia, jedną
podniosłem; po ponownym uruchomieniu gry świerk i sadzonka nadal znikły. W 54 warstwach klient odczytał 542 903
miejsca w 31 ms. **Niesprawdzone w grze:** skała kilofem, odrastanie, druga gra naraz, Oxbow i Backwood.
**Brakuje:** animacji i ciosów, padającego drzewa i pniaka, pór roku (N7).

**Wcześniej nie wiadomo było:** jakie dane dają warstwy (nieodczytane), jak zrobić ciosy siekierą i klawisz zbierania
(klawisze gry są zablokowane), padające drzewo i pniak (warstwy „Empty”, nieprzetestowane), Oxbow i Backwood,
doczytywanie fragmentów mapy w trakcie gry (w Valley wszystko było wczytane od razu), druga gra.

## N7. Pory roku i pogoda (część N7a)

**Zrobione (2026-11-29).** Protokół 12: `Clock` niesie kalendarz. W Lua `setWorldSeason`, `getWorldSeason`. Klient
ustawia go w grze jedną jej funkcją (`SetTimeAndWeather`); w próbie sama dała śnieg, jesienne liście i grzyby.
`rp_world` liczy pory (`daysPerSeason` dni każda) i lata, co dzień losuje rodzaj dnia jak gra i zapisuje go;
`export_data.py` czyta też krzywe temperatury, a `make_items.py` robi `seasons.json`. `/pora` dla administracji,
linia kalendarza na HUD, zbieranie idzie za porą świata.

Testy: 16 zestawów (kalendarz na zmyślonych porach: losowanie, zmiana pory, `/pora`, restart), Roleplay także na
MariaDB (z dodaniem kolumny do istniejącej tabeli). W grze: lato z serwera i linia na HUD, `/pora zima` dała śnieg;
eksport krzywych z działającej gry. **Niesprawdzone w grze:** deszcz i zmiana dnia sama z siebie, wiosna, druga gra
naraz, Oxbow i Backwood. **Dalej w N7:** umiejętności i technologie (N7b), temperatura i ubrania (N7c).

## N7b. Umiejętności i technologie

**Zrobione (2026-11-29).** Nowy zasób `rp_skills` (okno `K`): 6 umiejętności i 4 rodzaje punktów technologii. Nagroda
za sztukę z rzemiosła i za zbieranie jest z gry i zapisuje się w tej samej transakcji co przedmioty. Receptury, które
gra blokuje (85 z 350), wymagają punktów i kupienia schematu (monety, z wpisem do księgi). `export_world.py` czyta
pola doświadczenia warstw świata, `make_items.py` składa nagrody i robi `skills.json`. Protokół bez zmian: wszystko
jest w skryptach.

Testy: 16 zestawów (nagrody, poziom, odmowy, zakup raz mimo dwóch próśb, za mało monet, darmowy schemat, `/salda`,
restart, `rate`, `locks`, stary katalog, doświadczenie za zbieranie), Roleplay także na MariaDB. W grze: okno `K`,
siekiera dała Produkcję 2,3 i 0,5 punktu, patyk Przetrwanie 2 i 0,3 punktu, stół krawiecki pokazał blokadę
(Produkcja 100, schemat 50 monet). **Niesprawdzone w grze:** zakup schematu, nowy poziom, ścinanie i wydobycie
z doświadczeniem. **Założenie:** progi poziomów liczone od zera na każdy poziom. **Brakuje:** drzewek umiejętności
(poziomy nic nie dają).

## N7c. Temperatura i ubrania

**Zrobione (2026-11-29).** Temperatura powietrza z krzywych gry (pora, rodzaj dnia, godzina), ubrania zakładane
w ekwipunku (sześć miejsc, ochrona z gry), skutki w potrzebach i śmierć z zimna lub upału. Protokół bez zmian.
Wzoru gry nie znamy: granice i skutki to reguła gamemode'u z ustawieniami. Mnożniki (32 i 5) dobrane na kompletach
z gry tak, żeby ubrania zimowe wystarczały na zimę.

Testy: 16 zestawów (temperatura z godziny, mróz i upał, zakładanie, zastępowanie, wyrzucenie, podniesienie, restart,
wyłączenie, śmierć z zimna), Roleplay także na MariaDB. W grze (przy mnożnikach 25 i 10, przed ostatnią zmianą):
zimą −3°C i „Marzniesz”, płaszcz i gambeson z prawdziwego katalogu („Zimno”), latem 32°C i „Gorąco”; przy okazji
ścięty świerk dał 8 doświadczenia i 1 punkt budownictwa. **Niesprawdzone w grze:** nowe mnożniki, śmierć z zimna,
dłuższa gra. **Brakuje:** ubrań na postaci, rozgrzewających potraw, deszczu, ogniska i schronienia.

## N8. Budowanie: próba techniczna

**Wynik: da się, i to budynkami samej gry.** (Valley, gra 2.7.0.5, jeden komputer, 2026-11-29; kod badawczy
`client/game/research_building.cpp`, tylko w kliencie badawczym.)

| Pytanie | Odpowiedź |
|---|---|
| Czy klient postawi budynek w działającej grze? | Tak, tak jak gra stawia domy swoich wiosek (118 w Valley): tworzy aktora klasy budynku i przed jego wejściem do świata ustawia `BuildAtTheBeginning`, `Ghost` = nie, właściciela 0 (w grze to gracz), `IgnoreFoliageRemoval`, `Destroyable` = nie. Gra sama składa podstawę, szkielet i moduły. Utworzenie trwa do ok. 15 ms (przy wczytanej klasie; w Valley 27 klas budynków było wczytanych od razu). Sprawdzone: dom 1 z wikliny i z kamienia, kuźnia, studnia |
| Warianty? | `OverrideInitialModulesLevel`: 0 wiklina i strzecha, 2 kamień i gont (widziane); wiersz tabeli budynku wynika z klasy |
| Kolizje i drzwi? | Ściany zatrzymują postać. **Drzwi dodaje sama gra** (osobny aktor `BP_FurnitureActivity_Door_*` na module ramy); są fizyczne: otwierają się od wejścia w nie, w obie strony, i zamykają za postacią |
| Czy gra zaczyna nim zarządzać? | Nie. Listy budynków gry (`BP_DataManager.ListOfBuildings`) mają dalej tylko 118 budynków wiosek; nasz nie ma ID ani mieszkańców, więc nie ma podatków ani wsi |
| Podgląd przed postawieniem? | Tak: aktor bez tych ustawień pokazuje turkusowego „ducha” fundamentu z gry |
| Budowa etapami? | Tak, ale własnym sposobem: ukrycie modułu z wyłączeniem kolizji daje sam szkielet (plac budowy) albo część ścian, a przez ukrytą ścianę się przechodzi. Funkcja gry `UnconstructedModule` w działającej grze nie ukrywa modułu |
| Usunięcie? | Najpierw to, co wisi na modułach (drzwi), potem `K2_DestroyActor`; po sprzątaniu pamięci nie zostaje nic. Sama funkcja gry `DestroyBuilding` zostawia drzwi stojące w powietrzu |
| Czy każdy zobaczy to samo? | Ten sam wiersz i poziom dały te same moduły i te same drzwi (3 domy, 2 uruchomienia gry). **Na dwóch komputerach niesprawdzone** |

### „Duch”: stawianie jak w singlu

**Wynik: działa tryb stawiania samej gry** (ten sam komputer, 2026-11-29).

- Jedno wywołanie `BP_PlayerBuildingComponent.SpawnBuildingGhost` (wiersz z `DT_ListOfBuildings`) i dalej gra
  **sama** prowadzi „ducha” za kamerą (8,5 m przed postacią), dopasowuje go do terenu, koloruje i ustawia
  `Placeable` oraz powód (`BuildingWarningType`).
- Początkowo był czerwony wszędzie z powodem **limit budynków**: gra liczy limit jako `BuildingLimit` odblokowanego
  etapu wsi (`BP_VillageManager`) razy `GS_GameState.BuildingLimitMultiplier`, a w świecie multiplayera to 0 × 1.
  Po ustawieniu `BuildingLimit` (etap odblokowany i obecny) na 1000 w pamięci gry „duch” w 0,2 s zrobił się
  **zielony**. Prawdziwy limit ma pilnować serwer.
- Widziane powody odmowy: **przeszkoda** (np. droga na polanie) i **zbyt nierówny teren** (zbocze); na płaskiej polanie
  i w jednym płaskim miejscu na zboczu było zielono. Gra ma też m.in. wodę, jaskinię, strefę zakazaną i poza mapą
  (niewidziane).
- Obrót: pole `BuildingRotation` (+90° zadziałało). Koniec: `DestroyBuildingGhostServer` i
  `SetInBuildingMode(false)`; duch znika, tryb budowania się wyłącza. Klawisze budowania gry są zablokowane, więc
  obrót, zatwierdzenie i anulowanie obsłuży nasz klient.

**Ustalony podział (propozycja właściciela projektu, 2026-11-29):** o terenie i kolizjach ze światem decyduje klient
kontrolą samej gry, a serwer sprawdza wszystko, co zna sam. To **świadomy wyjątek od zasady „100% po stronie
serwera”**: serwer nie ma mapy w 3D, więc przerobiony klient mógłby postawić dom w powietrzu, w skale albo w wodzie,
ale tylko blisko swojej postaci, poza domami innych i chronionymi miejscami, płacąc materiałami. Serwer zapisze, kto
i gdzie postawił budynek, a administracja będzie mogła go usunąć.

### Budowanie w grze: gotowe

**Zrobione** ([jak działa](gamemode.md#building), [protokół](protocol.md#buildings-and-furniture), [Lua](lua.md#buildings)):
budynki są obiektami serwera (protokół 13), klient stawia je u wszystkich klasami gry i pokazuje tylko to, co
zbudowane; miejsce wybiera się duchem gry; `rp_building` pilnuje technologii, limitów, odstępów, chronionych miejsc
i materiałów, a każda część to jedna transakcja. Katalog 29 budynków (poziom 1) robi `tools\make_items.py`.

Sprawdzone automatycznie: 16 zestawów testów; `test_rp` (1007 sprawdzeń, w tym budowanie ze sztucznym katalogiem:
restart serwera, drugi gracz, śmierć w trakcie stawiania, chowanie rzeczy pod obróconym budynkiem, `/rozbierz`) na
SQLite i na MariaDB; nowe okna w `test_ui`; fuzzing klienta i serwera po 2 minuty bez znalezisk.

Sprawdzone w grze (Valley, gra 2.7.0.5, jeden komputer, 2026-11-29), na domu prostym:
- okno `B`; duch zielony na płaskiej polanie, czerwony z powodem „przeszkoda” na postawionym domu;
- obrót `R` (15° na naciśnięcie, gra nie dokłada własnego), `Enter` przy czerwonym duchu nic nie robi, `Backspace`
  anuluje; lewy przycisk myszy jest zablokowany, więc gra nie stawia nim własnego budynku;
- po `Enter` fundament stanął tam, gdzie pokazywał go duch (gra przesunęła go o 7 cm do terenu);
- po zbudowaniu pojawiały się szkielet, ściana z drzwiami, ściana z oknem i ściany; postać weszła przez drzwi;
- po `restart rp_building` dom wrócił z tymi samymi częściami; po `/rozbierz` nie zostało nic (też drzwi);
- zapisy gry dla jednego gracza bez zmian (SHA-256 przed i po).

**Od razu po rozpakowaniu** (2026-11-29, po uwadze właściciela): paczki serwera z `tools\package.bat` mają katalogi
gry; materiały donosi się po trochu (wcześniej **8 z 29 budynków nie dało się zbudować**: szkielet ważył więcej niż
udźwig); deski robi się przy stole warsztatowym (wcześniej nie było gdzie: 6 budynków), tkaninę sprzedaje kupiec,
budynki rolnicze proszą o punkty budownictwa (punktów rolnictwa nie dało się zdobyć: 12 budynków); obok serwera jest
`vcruntime140.dll` (bez Visual C++ serwer z biblioteką MariaDB by się nie uruchomił). Te blokady wyszły dopiero przy
sprawdzeniu z prawdziwymi katalogami: testy mają sztuczne.

Poprawione po próbie: klawisz `B` otwierał też koło gestów samej gry (teraz zablokowane na stałe); podpowiedź
„[E] Buduj” pokazywała się z dalej, niż dało się budować; części czekające na szkielet wyglądały jak bez materiałów.

**Niesprawdzone:** dwie gry naraz; w grze inne budynki niż dom prosty (w tej części), dokończony dom z dachem,
chowanie drzew i kamieni pod budynkiem (tylko testy), rozbiórka przyciskiem w oknie, powrót domu po ponownym
uruchomieniu gry, Oxbow i Backwood, wiele budynków naraz (wydajność), budynek postawiony na innej postaci.

**Ograniczenia:**
- **Drzwi były lokalne:** otwierały się tylko u tego, kto w nie wchodzi, więc u innych jego postać przechodziła
  przez zamknięte. Naprawione po wydaniu 0.16.0: [próba](#drzwi-u-wszystkich-próba-techniczna),
  [wbudowane](#drzwi-u-wszystkich-wbudowane).
- Serwer nie zna geometrii: przechodzenia przez ściany nie wykryje, a teren ocenia gra gracza.
- Ozdobna trawa i rośliny spoza katalogu zbierania mogą zostać wewnątrz. Znaczniki gamemode'u widać przez ściany.
- Brak mebli, ulepszeń, zmiany ścian, napraw, niszczenia i własności z gry; postawione warsztaty nie działają jeszcze
  jako warsztaty rzemiosła.

### Drzwi u wszystkich: próba techniczna

**Wynik: da się, bez serwera i bez zmian w protokole.** (Valley, gra 2.7.0.5, jeden komputer, 2026-12-06, dom prosty
z drzwiami `BP_FurnitureActivity_Door_A`; polecenia `do building.doors|pusher|push|nopusher` w kliencie badawczym.)
Zamiast przesyłać stan drzwi, każda gra może dać postaciom innych graczy niewidzialne ciało, które popycha drzwi tak
jak własna postać.

| Pytanie | Odpowiedź |
|---|---|
| Czym są drzwi? | Skrzydło (`Door`) to ciało z symulacją fizyki na zawiasie: kanał PhysicsBody, blokuje kanał Pawn (postacie), ignoruje WorldDynamic i PhysicsBody. Kapsuła postaci ma 30 × 90 cm |
| Czy ciało od nas je otworzy? | Tak: aktor silnika `TriggerCapsule`, ruchomy, 30 × 90, własny kanał Pawn, ignoruje wszystko poza PhysicsBody, przesuwany co klatkę `K2_SetActorLocation` bez przeciągania i **bez teleportu** |
| Wejście z zewnątrz (450 cm w 2 s) | skrzydło odchyliło się o 135°, odbiło i po ok. 7 s stało znów zamknięte |
| Powolne przejście (600 cm w 30 s) | otwierało się stopniowo do 74°, otwarte drzwi widać było na ekranie, zamknęły się po przejściu |
| Wyjście od środka (450 cm w 1,5 s) | otworzyły się w drugą stronę o 86° i zamknęły |
| Czy przeszkadza własnej postaci? | Nie: przy żadnym przejściu postać się nie ruszyła, także gdy ciało startowało z jej miejsca |

**Projekt:** `client/game/avatars.cpp` daje każdej postaci innego gracza takie ciało, przesuwa je razem z nią i usuwa
z nią. Przy skoku (teleport, korekta serwera, pojawienie się) ciało trzeba przenieść teleportem, żeby niczym nie
rzuciło. Serwer nie dostaje nic nowego do wierzenia: drzwi to tylko obraz ruchu, który już zaakceptował. Kąt skrzydła
każda gra liczy sama, więc w trakcie ruchu może się lekko różnić. Takie ciało popchnie też inne luźne przedmioty fizyki,
tak jak zrobiłaby to własna postać.

Próba nie obejmowała prawdziwej postaci innego gracza; to sprawdzone niżej.

### Drzwi u wszystkich: wbudowane

Każda postać innego gracza ma w kliencie takie ciało (ruch o ponad 1 m w jednej klatce przenosi je teleportem).
Sprawdzone 2026-12-06 w jednej grze z botem jako drugim graczem (komenda bota `walk`), na tym samym domu; serwer
testowy lokalny, z wyłączonym egzekwowaniem ruchu.

| Co zrobił bot | Co było w grze |
|---|---|
| Wszedł do domu (1,2 m/s) | skrzydło odchyliło się o 73°, odbiło i po ok. 5 s stało zamknięte |
| Wyszedł powoli (0,45 m/s) | drzwi otworzyły się na zewnątrz (do 80°), na ekranie widać było wychodzącą postać; potem się zamknęły |
| Stanął w progu | drzwi stały otwarte (ok. 50°) i nie drgały |
| Rozłączył się, stojąc w progu | postać zniknęła, drzwi zamknęły się w ok. 4 s |
| Przeskoczył na drugą stronę drzwi (6,6 m, jak teleport) | raz skrzydło drgnęło o 27° i wróciło, drugi raz ani drgnęło (skok krótszy niż 10 m jest u innych wygładzany, więc ciało może przejść kawałek bez teleportu) |

Własna postać przez cały czas stała w miejscu, w logu klienta nie było błędów.

**Niesprawdzone:** dwie prawdziwe gry, ruch przy opóźnieniach i stratach przez internet, inne rodzaje drzwi (domy
z drewna i kamienia, budynki warsztatowe, wioski), inne przedmioty fizyki obok, wiele postaci naraz.

## Ekwipunek, praca i ścinanie jak w grze (0.17.0)

Protokół 16. [Opis dla graczy](players.md), [zasady](gamemode.md#work).

- **Ekwipunek:** miejsca na ubranie jak na postaci i **8 szybkich slotów** (klawisze 1–8, pasek u dołu, zapis w bazie).
  Narzędzie i broń własna postać **wyjmuje grą** (przez pierwszy szybki slot gry), a klawisze slotów i chowania
  z gry są zablokowane, dopóki ekwipunek należy do serwera.
- **Praca:** pasek na środku u dołu z napisem i sekundami, postać stoi, Backspace przerywa (`setPlayerFrozen`).
- **Ścinanie:** przy ścinaniu, wydobywaniu i drewnie u drwala postać **macha narzędziem** ciosem z gry, a ścięte
  drzewo **przewraca się** u wszystkich w pobliżu i po 9 s znika. Funkcja, którą narzędzie uszkadza drzewa i skały
  w grze klienta, jest zablokowana razem z walką.

| Sprawdzenie | Co |
|---|---|
| Testy | wszystkie 18 zestawów; nowe sprawdziły machanie, upadek i zwolnienie postaci po pracy (i znalazły dwa błędy, poprawione) |
| W grze (2026-12-06, Valley 2.7.0.5, serwer testowy, według logów) | 60 z 60 blokad; postać dostała siekierę i 12 s „pracowała”: stała w miejscu, 5 ciosów doszło do zablokowanej funkcji, sosna przewróciła się (powstał 1 aktor), postać została puszczona; wyjmowanie narzędzia przez grę sprawdzone wcześniej w próbie |
| Na ekranie gry (2026-12-06, ten sam serwer, grę prowadził Claude, jedna postać) | pasek 8 slotów u dołu z siekierą w slocie 1; klawisz 1 wyjmuje siekierę do ręki; okno ekwipunku z miejscami na ciele, listą i slotami (Esc zamyka); pasek „Zbierasz: Patyki” i „Ścinasz: Świerk” na środku u dołu nad paskiem slotów, z postępem; po „E” na sośnie pień się przewrócił, komunikat „Kłody (3) leżą obok pnia”, kłoda do podniesienia; po pracy ręka wolna |
| Okna | ekwipunek, pasek slotów i pasek pracy obejrzane na renderze bez gry, a potem w grze |

**Niesprawdzone:** klawisze 2–8 w grze (slot 1 działa), kilof na skale w grze, upadek drzewa widziany przez drugiego
gracza, dwie prawdziwe gry. Machania nie widzą inni gracze. Na ekranach 16:10 i 4:3 pasek pracy może lekko zachodzić
na dziennik czatu. W oknie ekwipunku klawisz „i” nie zamyka okna, zamyka je Esc lub przycisk (okno modalne przejmuje
klawiaturę).

## NPC prowadzone przez serwer (N12, pierwszy krok)

Decyzja: **serwer prowadzi postacie sam, jako „wirtualnych graczy”**; gra nie liczy ich AI (to łamałoby zasadę serwera).
Klient nie zmienia się wcale: postać serwera przychodzi jak gracz (`PlayerJoined`, `PlayerLook`, `Snapshot`), więc
ma płynny ruch, ubranie z kreatora, imię nad głową, przedmiot w ręce i kłodę na barku.

- **Serwer:** osobna lista `npcs_` obok sesji (bez połączenia, `peer` pusty; `net::Send` do nikogo nic nie robi). Uczestniczy
  w migawkach, w liście graczy dla nowo wchodzących i w sprawdzaniu imion (imię gracza i postaci nie mogą się
  powtórzyć, także w innej wielkości liter, więc nikt się pod postać nie podszyje). Nie ma jej w `Players()`, nie
  dostaje zdarzeń. Idzie **po prostej** do punktu z podaną prędkością, na końcu zgłasza `onNpcArrive`. Znika z zasobem.
- **Lua:** `createNpc`, `destroyNpc`, `walkNpc`, `setNpcPosition`, `stopNpc`, `isNpc`, `getNpcs`, zdarzenie `onNpcArrive`
  ([lua.md](lua.md#server-characters-npcs)); `exports.rp_characters:dress(postać, wygląd)` ubiera dowolną postać.
- **Gamemode `rp_npc`:** trzech mieszkańców Rozstajów (staruszek, młoda wieśniaczka, młody pastuch) chodzi po krótkich
  trasach z przerwami. **Sprawdzone w grze:** widać ich z nickami i w ubraniu z kreatora, poruszają się po trasach.
- **Nie ma jeszcze:** terenu (postać idzie przez podane wysokości, więc trasy to punkty zebrane przez gracza),
  rozmowy i handlu z postacią (miejsce `[E]` przy niej), harmonogramu dnia, zwierząt, walki. Nie sprawdzone: animacja
  nóg przy chodzie postaci serwera i wygląd z daleka przy wielu postaciach naraz.
- **Teren dolinki zeskanowany (2026-12-06):** wersja badawcza klienta (`do terrain.scan`, `client/game/research_terrain.h`) prowadzi z góry linie w dół po siatce co 2,5 m i zapisuje wysokość gruntu (kanał „Landscape”), pierwszą rzecz na linii (drzewo, skała, budynek) i wynik nawigacji gry. Mapa `Map_Persistent` (dolinka) ma kolizję całego terenu naraz: x od -1045 do 1067 m, y od -1015 do 1015 m, wysokości od -12,5 do 181,5 m, 661 tys. komórek terenu. **Gra nie ma siatki nawigacyjnej** w świecie klienta (`K2_ProjectPointToNavigation` nic nie znajduje), więc „patchfinding” trzeba liczyć u nas. `tools/make_terrain_grid.py` robi z zrzutu siatkę dla serwera (`gamedata/grid_valley.bin`, nie do repozytorium): wysokość oraz flagi „zajęte”, „stromo (>40°)”, „droga/rzeka”, „brzeg mapy”; 94% terenu da się przejść. Podgląd: `tools/terrain_view.py`. Oxbow (`Map_Persistent_Multi`, ±1015 m, 95% do przejścia) też jest zeskanowany; **Backwood nie**: gra, którą mamy, nie wchodzi na tę mapę (po „joining the world” wraca do menu, DLC nie jest zainstalowane), więc siatki dla niej nie ma i NPC tam chodzą po prostej. Nie ma jeszcze wody (jeziora i rzeki mają w siatce dno).
- **Następne kroki (propozycja):** miejsce interakcji przyczepione do postaci (rozmowa, kupiec, zadania: N11), trasy
  z danych (zapisane przejścia graczy), harmonogram dnia, potem proste zwierzęta jako ta sama lista z innym modelem.

## Własne modele serwera: próba techniczna (2026-12-06)

Pytanie: czy twórca serwera może dodać własne modele (budynki, meble, ubrania), które klient pobierze z serwera.

- **Paczki gry (.pak) odpadają.** Gra ma podpisane paczki (`Medieval_Dynasty-WindowsNoEditor.sig`, w programie komunikat
  „Couldn't find pak signature file”), więc obcej paczki nie zamontuje bez obejścia podpisu. Paczka to też nie tylko dane:
  może zawierać Blueprinty, czyli kod uruchamiany u gracza, a pliki od serwera mają być wyłącznie danymi
  (`shared/assets.h`, `IsAllowedType`).
- **Siatka zrobiona w czasie gry działa** (sprawdzone w grze, `client/game/research_model.cpp`, `do model.*`):
  `ProceduralMeshComponent` jest w grze; `CreateMeshSection` przyjmuje nasze tablice (wierzchołki, trójkąty, normalne, UV);
  kolizja działa (postać zatrzymuje się na sześcianie); obrazek z bajtów (`ImportBufferAsTexture2D`) staje się teksturą,
  a dynamiczna instancja materiału gry (`CreateDynamicMaterialInstance`, `SetTextureParameterValue`) kładzie ją na model,
  oświetloną jak reszta świata.
- **Pobieranie już jest:** pliki zasobów idą do klienta i leżą w pamięci podręcznej po SHA-256 (do 16 MB plik, 256 MB
  razem). Wystarczy dopuścić typ pliku modelu (np. `.glb`) i wczytać go w DLL.
- **Ubrania:** ubranie musi się zginać razem z ciałem (siatka szkieletowa). Przez refleksję silnika takiej siatki się nie
  zbuduje, ale przez funkcje silnika z pliku symboli gry już tak (następna sekcja).

Wniosek: budynki, meble, ozdoby i rzeczy w ręce z serwera są możliwe (glTF/GLB + PNG, statyczne, z kolizją), a ubrania
i zbroje jako prawdziwe siatki szkieletowe (następna sekcja).

## Mapy z własnym terenem: cała dolina znika, edytor w grze (2026-12-19)

**Próba z mapą z edytora (`testymapa8`, 512 × 512 m) nie przeszła oceny właściciela projektu.** Teren pojawił się jako łata
obok wciąż widocznej doliny. Przyczyna, sprawdzona na zrzutach ekranu z gry: przeszukiwanie aktorów
(`Unreal::FindSubclassInstances`) kończyło się na 4096 obiektach, a Valley ma ich więcej. Rozkaz `do model.world 1 63`
chował 4010 aktorów, a resztę zostawiał: między innymi 2872 z 3864 `StaticMeshActor`, 826 z 1108 rzeczy do podniesienia
i cały poziom tła `Map_Landscape_Background_C` z drugim krajobrazem, czyli góry na horyzoncie. Po zniesieniu granicy
(parametr `limit`, rozkaz badawczy przeszukuje wszystko) znika 11 905 aktorów. Na zrzucie zostaje wtedy tylko niebo,
teren z edytora i woda.

Decyzje właściciela projektu:

- **Dwa rodzaje map.**
  - **Nowa mapa:** cała dolina znika, zostaje tylko teren z edytora.
  - **Poszerzenie:** dolina zostaje, a nowe ziemie dochodzą do niej z boku, z równą krawędzią.
- **Edytor w grze.** Gry nie da się otworzyć w edytorze UE4: to UE 4.27 z podpisanym `.pak`, zaszyfrowanym indeksem
  i bez narzędzi do modów od twórców. Pełny podgląd z prawdziwymi budynkami, meblami i drzewami gry jest więc możliwy
  tylko w samej grze. Edytor Tk zostaje do pracy na całej mapie naraz: wzgórza, obraz PNG, rozmiar, eksport.

Kolejność:

1. **Cała dolina znika, sprawdzone obrazem.** Zrobione 2026-12-19 (`client/game/world_hider.h`, w badawczym
   kliencie rozkazy `do world.hide 0` i `do world.status 0`):
   - Chowane są wszyscy aktorzy wczytani z poziomów (`RF_WasLoaded`), poza słońcem, światłem nieba, mgłą, niebem,
     efektami kamery i tym, co prowadzi grę (menedżery, tryb gry, postacie). Na Valley to 11 899 z 11 932.
   - Chowane jest też to, co gra stawia w czasie gry, ale tylko jej rodzaje (`GameMade`): meble wsi, rzeczy, stosy
     (758 przy wejściu). Chowany jest też `BP_FurnitureInstanceManager_C`, który rysuje meble. Nigdy
     `SkeletalMeshActor` ani `StaticMeshActor`, bo tej klasy są nasze awatary i teren mapy. Sprawdzone także
     w odwrotnej kolejności (najpierw teren, potem chowanie) i po przeglądzie minutę później: teren zostaje.
   - Krajobraz traci kolizję przez usunięcie komponentów (304), roślinność i kamienie przez wyłączenie kolizji
     komponentów (3824). Skan 106 × 101 linii w lesie przy starcie (`do terrain.scan`):
     - przed: krajobraz i 20 rodzajów drzew i kamieni;
     - po: tylko nasz teren, czyli brzeg mapy (`ProceduralMeshComponent`), żadnego trafienia w krajobraz ani roślinność.
   - Dźwięki schowanych aktorów milkną (462).
   - Wejście trwa około 0,9 s. Potem cały świat jest przeglądany po kawałku (8192 obiekty na klatkę, około 4 ms przez
     24 klatki), gdy liczba obiektów zmieni się o 2000, i co minutę.
   - Eksport edytora dokłada brzeg (`border.glb`, z kolizją): dno morza, gdy mapa ma wodę (wtedy woda sięga 30 km),
     albo pierścień wzgórz kończący się urwiskiem.
   - Zrzuty z gry na mapie `testymapa8` ze środka i z krawędzi, w obie strony: widać tylko teren mapy, morze i niebo.
   - Zostaje do klienta map:
     - `SetOurs`: budynki i meble serwera są klasami gry, więc klient map musi je wskazać jako nasze.
     - Za morzem, około 3 km od krawędzi, kończy się dno.
     - Woda nie daje pływania.
2. **Klient map w zwykłej wersji** (protokół 24). **Zrobione (2026-12-19), sprawdzone w grze jako nowy gracz.**
   - Serwer: `setMapTerrain(zasób, kawałki, schowaj)` uruchamia zasób samych plików `.glb` (bez skryptu), bierze grunt
     z `data/terrain/<zasób>.bin` i wysyła wiadomość `Terrain` przed wejściem do świata, także graczom, którzy dojdą
     później. Zatrzymanie zasobu wraca do doliny.
   - `rp_mapa` woła go dla mapy z własnym terenem i stawia jej obiekty na nowym gruncie; mapa bez startu daje start na
     środku terenu.
   - Klient (`client/game/map_terrain.cpp`): kawałki z kolizją (bez kolizji woda), do 8 ms na klatkę; potem
     `WorldHider`; dopiero wtedy postać wchodzi. Budynki, meble i pola serwera oraz nasz teren są „nasze” (`SetOurs`),
     więc przegląd ich nie chowa. Zwierzęta i NPC gry są wtedy wyłączone.
   - Wynik na `testymapa8` (512 × 512 m, 18 kawałków, 137 218 trójkątów): pobranie 8,8 MB, kawałki w 2,2 s, schowanie
     doliny w 1 s (12 654 aktorów, 304 kawałki kolizji krajobrazu, 3679 kolizji roślin, 462 dźwięki). Zrzuty w cztery
     strony: tylko teren mapy, morze i niebo; ławka mapy stoi po 15 minutach; zwierzęta `rp_hunting` chodzą po
     wzgórzach mapy.
   - Zostaje: materiał terenu to nadal materiał ubrań gry; teren płaski na poziomie wody migocze z wodą; nie zmierzony
     czas kolizji na mapie 8 km.
3. **Poszerzenie doliny.**
   - Edytor zaczyna od siatki doliny (`data/terrain/valley.bin`) jako krawędzi, której nie wolno zmienić.
   - Nowy teren leży tylko poza granicami doliny (x od −1080 do +1502 m, y od −1040 do +1042 m), a wzdłuż krawędzi
     dochodzi do wysokości doliny.
   - Nic nie jest chowane.
4. **Edytor w grze**, dla administratora serwera, w kilku etapach:
   - wolna kamera i okno edytora (RmlUi);
   - pędzle terenu na żywo (przebudowa kawałków `ProceduralMeshComponent`) i malowanie podłoża;
   - stawianie i przesuwanie budynków, mebli i drzew gry (te same katalogi co w edytorze Tk), z obrotem i cofaniem;
   - zapis na serwer jako projekt `.mdmap` i eksport tak jak z edytora Tk.

## Własny teren mapy zamiast terenu gry: próba techniczna (2026-12-08)

**Wynik: da się.** (Valley, gra 2.7.0.5, jeden komputer; klient badawczy, `client/game/research_model.cpp`, rozkazy
`do model.world` i `do model.terrain`; serwer z gamemode'em `welcome` i małym zasobem, który przenosił postać
`spawnPlayer` i wypisywał jej położenie.)

Teren zrobiony w [edytorze map](mapy.md) (wzgórza 192 × 192 m co 2 m, w czterech kawałkach `.glb` z obrazem podłoża,
i woda) klient wczytał z plików nowym czytnikiem modeli bez szkieletu (`ReadStaticGlb` w `client/game/glb.cpp`).
Postawił go jako `ProceduralMeshComponent` z kolizją: 5 kawałków i 18 434 trójkąty, razem z teksturami w około 50 ms.

| Próba (postać zrzucona z 90 m w punkcie 42419, 14047) | Ląduje na | Znaczy |
|---|---|---|
| A: świat gry | 6398 (teren gry 6316 + 92) | punkt odniesienia |
| B: teren z edytora, świat gry schowany | 7231 (nasz teren 7140 + 92) | stoi na naszym terenie |
| C: bez naszego terenu, aktory krajobrazu schowane (`SetActorHiddenInGame`, `SetActorEnableCollision`) | 6387 | **kolizja krajobrazu zostaje** |
| C2: jak C, a do tego `SetCollisionEnabled(NoCollision)` na 304 komponentach `LandscapeHeightfieldCollisionComponent` | 6400 | nie działa: promień nadal trafia w krajobraz |
| C3: jak C2, a do tego `SetCollisionResponseToAllChannels(Ignore)` | 6394 | też nie działa |
| C4: komponenty kolizji krajobrazu usunięte (`K2_DestroyComponent`) | spada bez końca | krajobraz nie ma kolizji, gra działa dalej |
| E: C4 i teren z edytora, trzy punkty | 7233, 7144, 6792 | zgodnie z wysokościami edytora |

Wnioski dla klienta map:

- Kolizję krajobrazu gry da się zdjąć tylko na stałe, usuwając jej komponenty. Przywrócić ją może tylko ponowne
  wczytanie mapy, czyli ponowne wejście do gry. Mapa z własnym terenem ukrywa więc świat gry na całą sesję.
- Schowane są: krajobraz (6 aktorów), roślinność (8–9 `InstancedFoliageActor` i woluminy), 992–1091
  `StaticMeshActor` i 104 aktory wody. Spis klas aktorów Valley (138 klas, `do model.world 2 0`): poza nimi zostają
  budynki gry (`BP_Building_*`), meble i ozdoby, znaki, tablice, rzeczy do podniesienia (`BP_MasterItem_C`, 1106),
  miejsca pojawiania się zwierząt i NPC (`BP_POI_Spawner_C`, 550), światła i dźwięki. Klient map musi je chować
  (rodzaj 16 rozkazu) i wyłączać ich wytwarzanie.
- **Kolizja roślinności i kamieni zostaje** po schowaniu ich aktorów: promień trafił w kamień
  `BP_ResourceInfinity_Stone_C` (`InstancedFoliageActor`). Trzeba ją usunąć tak jak u krajobrazu albo przenieść
  obiekty pod ziemię, jak robi to zbieranie.
- **Obrazu nie sprawdziłem**: nie było zgody na zrzuty ekranu w tej próbie. Nie wiadomo jeszcze, jak wygląda nasz teren
  z teksturą na materiale gry (`M_Item_SimpleShoes`, wybór jak dla ubrań), czy schowany świat gry znika z ekranu w całości
  ani co z niebem, mgłą i odległymi LOD-ami.
- Następny krok to klient map w zwykłej wersji: pobranie zasobu terenu (`terrain.json` z eksportu edytora), osobny
  materiał terenu, zdjęcie świata gry przy wejściu na mapę własną i siatka serwera z eksportu dla `getGroundZ`.
  Wymaga to nowej wersji protokołu, a wydanie zgody właściciela projektu.

## Ubrania i zbroje z Blendera: siatka szkieletowa w czasie gry (2026-12-07)

Sprawdzone w grze (`client/game/research_skin.cpp`, tylko klient badawczy; `do model.bones 0`, `do model.skin 37 30 7 0`):
sześcian zbudowany w locie jako **`USkeletalMesh` silnika**, z wagami na kości `head`, z teksturą z pliku PNG na materiale
ubrań gry (`M_BaseFabric`, przez instancję `M_Item_SimpleShoes`, parametr `Diffuse`), rusza się z głową przy chodzeniu
i z kłodą na barku, oświetlony jak reszta postaci. Bez paczek, bez edytora UE.

- **Skąd adresy i układy:** gra ma w katalogu pełny plik symboli `Medieval_Dynasty-Win64-Shipping.pdb` (795 MB), z typami
  i polami. Narzędzie DIA2Dump (przykład z DIA SDK w Build Tools) daje z niego rozmiary i przesunięcia pól
  (`USkeletalMesh`, `FSkeletalMeshRenderData`, `FSkeletalMeshLODRenderData`, `FSkelMeshRenderSection`, bufory) i adresy
  funkcji (`FMemory::Malloc`, konstruktory, `FPositionVertexBuffer::Init`, `FStaticMeshVertexBuffer::Init`,
  `FSkinWeightVertexBuffer::operator=`, `FMultiSizeIndexContainer::RebuildIndexBuffer`, `FReferenceSkeleton::operator=`,
  `USkeletalMesh::CalculateInvRefMatrices`, `USkeletalMesh::InitResources`). Kodu gry nie zmieniamy, tylko go wywołujemy.
- **Droga (jak glTFRuntime):** pusty `USkeletalMesh` z `GameplayStatics.SpawnObject`, szkielet, materiał i granice
  skopiowane z ciała postaci, jeden LOD z jedną sekcją zbudowany ręcznie (pozycje, styczne, UV w pełnej precyzji, wagi do
  4 kości, indeksy, `DuplicatedVerticesBuffer` z jednym elementem, bo pusty bufor GPU jest odrzucany), `NeverStream`,
  potem `InitResources`. Pokazuje ją `SkeletalMeshActor` przypięty do ciała z `SetMasterPoseComponent`.
- **Bezpieczeństwo wersji:** przed pierwszym wywołaniem klient sprawdza, że exe to dokładnie ta wersja gry (GUID i wiek
  pliku symboli z nagłówka exe, `4a4425c4-...-3f26daf059ae`, 1) i że każdy adres to początek funkcji (przed nim `int3`).
  Inna wersja gry: nic nie jest wywoływane. Po aktualizacji gry adresy trzeba odczytać ponownie z nowego .pdb (narzędzie
  w repo, tabela kluczowana GUID-em).
- **Materiał:** materiały roślin (`MI_Flax`) nie mają włączonego użycia z siatkami szkieletowymi, więc silnik rysuje
  zastępczą szachownicę; materiały ubrań i skóry postaci (`M_BaseFabric`, `M_Skin`) działają.
- **Szkielet postaci:** 150 kości (`Root`, `Pelvis`, `spine_01..03`, `head`, ręce, palce, twarz, `skirt_*`), ten sam dla
  części postaci. Szablon dla Blendera to ten szkielet z pozą odniesienia.

### Zbroja z Blendera na postaci (GLB, sprawdzone w grze)

Kirys zrobiony w Blenderze na szablonie postaci, zapisany jako `.glb`, wczytany przez klienta i założony na postać
(`do model.glb` w `hooks.cfg` klienta badawczego czyta `%LOCALAPPDATA%\MDMP\test.glb`): leży na koszuli, rusza się
z tułowiem i ramionami, ma własną teksturę z pliku. Droga twórcy, bez UE i bez paczek:

1. **Szablon** (`tools/skeleton_template.py`): z `skeleton.json` (eksport z gry, `do model.skeleton 0`) powstaje
   `mdmp_skeleton.glb` z 150 kośćmi w pozie odniesienia i siatkami `Reference_*` (głowa, włosy, koszule, spodnie, buty;
   części męskie i żeńskie), żeby było na czym modelować. Każda siatka gry ma własną listę kości, więc eksport mapuje
   wagi na kości ciała po nazwie. Złączony w grze tułów (`NewMesh_`) nie ma kopii w pamięci, dlatego eksportowane są
   osobno wczytane części na tym samym szkielecie; pozycje bez sensu (zwolniona pamięć) są pomijane.
2. **Model w Blenderze:** import szablonu, modelowanie na siatkach odniesienia, grupy wierzchołków nazwane jak kości
   (modyfikator Armature), usunięcie `Reference_*`, eksport glTF Binary ze skórą. Przykład bez klikania:
   `tools/blender/make_test_armour.py` (kirys dopasowany do koszuli z szablonu: dla każdego pierścienia najdalszy punkt
   koszuli i spodni w danym kierunku plus 2 cm, bez rąk; wagi do miednicy, kręgosłupa, obojczyków i ramion; własna
   tekstura).
3. **Czytnik w kliencie** (`client/game/glb.cpp`, test `tests/test_glb.cpp`): plik z serwera nie jest zaufany, więc
   sprawdzane jest każde przesunięcie, rozmiar i numer, a wszystko, czego czytnik nie zna (rzadkie dane, morfy, inne
   tryby niż trójkąty, wymagane rozszerzenia, zewnętrzne bufory), odrzuca cały plik. Limity: 16 MB, 200 tys.
   wierzchołków, 1,2 mln indeksów, 1024 kości. Brak normalnych: liczone z trójkątów; wagi normalizowane do 255. Test:
   przykłady dobre i złe oraz 20 000 losowo zepsutych plików.
4. **Założenie na postać** (`research_skin.cpp`, `ShowSkinned`): kości z pliku po nazwie na kości postaci (nieznana
   kość: najbliższy znany rodzic, w ostateczności `Root`), najwyżej 255 kości w siatce, siatka szkieletowa zbudowana
   w locie jak wyżej, tekstura z pliku na materiale ubrań.

Znane braki: materiał ubrań gry rozjaśnia metal (potrzebny materiał bez połysku tkaniny albo parametry), jedna sekcja
i jeden materiał na plik, kształt ciała tylko męski (kobiece części są w szablonie, ale nic nie wybiera wersji),
widok tylko dla własnej postaci.

Dalej (do zrobienia): `.glb` na liście typów zasobów (`shared/assets.h`), API Lua (np. `setPlayerClothing`) i widok
u innych graczy, ukrywanie części ciała pod zbroją, narzędzie do odczytu adresów z .pdb do tabeli kluczowanej GUID-em,
dodatek do Blendera z przyciskiem eksportu.

## Walka między graczami (N10, 2026-12-07)

**Próba w grze** (`client/game/research_combat.cpp`, klient badawczy, rozkazy `do model.…`):

- Cios z gry w pierwszej osobie daje `LeftMouseInput(true)` przedmiotu w ręce (`BP_MasterMeleeHoldableItem`): gra sama
  gra animację, dźwięk i combo (`OnLeftClickLogic`, `CalculateAttackDamage`, `GetInitialComboAttack`). Przytrzymany
  przycisk ciosu nie powtarza. `PlayAnimMontage` na postaci zwraca 0 dla montaży pierwszej osoby: nie działa.
- **Śledzenie trafień gry nie trafia naszych awatarów** (nie ma `Hitting_Local`), więc i tak liczy je serwer. To dobrze:
  klient o trafieniu nie decyduje.
- `SetBlocking_Event(bool)` pokazuje postawę bloku; `OnHitBlocked`/`OnHitNotBlocked(ReceivedDamage)` tylko reakcję
  (zdrowie na HUD serwera zostało 100).
- Awatary grają sekwencję trzeciej osoby (`AOH_ComboFromRight_1_TP`, ok. 2 s) przez `PlayAnimation`. W trzeciej osobie
  gra nie pokazuje broni w ręce własnej postaci; w pierwszej widać.
- Dane: `DT_WeaponDamage` ma wiersze wszystkich broni białych (kąt, obrażenia 0–1, zasięg, część dla następnego,
  rodzaj), `DT_Armors` odporności na rodzaje ciosów, `Stats` w `DT_ListOfItems` `BlockDamageReduction`. Ścieżka klasy
  z `/Melee/` znaczy broń białą. `tools/make_items.py` przenosi to do katalogu (`weapon`, `armour`).

**Wbudowane (protokół 18):** serwer uzbraja gracza (`setPlayerWeapon`, `Armed`), klient na lewy przycisk gra cios z gry
i wysyła samo `Swing`, serwer szuka trafionych z przyjętych położeń, cofając się o opóźnienie atakującego
([protokół](protocol.md#combat)), i podaje ich zasobowi (`onPlayerSwing`). `rp_combat` liczy obrażenia liczbami z gry,
pancerz, blok, zużycie broni i śmierć ([gamemode](gamemode.md#combat)). Testy: `test_join` (zasięg, łuk, blok, cofanie
w czasie i jego granica, liczba celów, martwi, zamrożeni, odstęp), `test_rp` (miecz, kirys, blok, śmierć, ustawienia),
`test_client_game` (przyciski myszy), fuzzery.

**Znane braki:** awatary nie pokazują bloku ani drgnięcia; kobiety ze szkieletem mieszkanki nie machają; łuk i pięści
później; pancerz się nie zużywa; serwer nie zna geometrii, więc cios przechodzi przez ściany (zasięg miecza to 1,5 m).

## Kłody na barku (0.17.0)

Kłoda w ręce „w nicości” wyglądała źle, więc: **kłoda na ramieniu** (dwie wchodziły w głowę, więc tylko jedna), postać idzie z nimi dalej normalnym
krokiem. Gra nie ma animacji noszenia (tylko ręka z pochodnią lub bronią), a Blender ani edytor UE nie były potrzebne:

- **Próba (udana):** ciało z animacją chodu zostaje, ale jest ukryte (`VisibilityBasedAnimTickOption` = 0, inaczej
  animacja staje). Widoczne jest drugie ciało, `PoseableMeshComponent` dodany w czasie gry
  (`Actor.AddComponentByClass`), które co klatkę kopiuje pozę ciała z animacją (`CopyPoseFromSkeletalComponent`)
  i **układa prawe ramię na kłodzie**: dwukościowe IK w przestrzeni komponentu (`upperarm_r`, `lowerarm_r1`; łokieć
  w stronę `pole`, cel to miejsce na kłodzie `grip`), potem dłoń (`hand_r`) skierowana palcami w górę i lekko do przodu (`finger`) oraz obrócona wokół własnej długości (−71°) (`roll`), żeby leżała płasko, a kciuk nie tkwił w drewnie.
  Włosy i reszta idą za ciałem. Koszt: około 85 µs na klatkę na noszącego.
- **Kłoda:** model gry („Log”, wiersz tabeli przedmiotów z `grip.mesh`) przyczepiony do kości `spine_03` ciała z animacją,
  więc kołysze się razem z chodem. Ułożenie dostrojone na ekranie: kłoda (21, 31, 16) cm wzdłuż kręgosłupa, do przodu
  i w prawo, obrót yaw 90°, skala 0,38; dłoń w (-9, 16, 12) cm od środka kłody, ustawiona ręcznie
  przez użytkownika narzędziem `tools/carry_tuner.py` (cudza postać, bot); własna postać z pierwszej osoby i ciało kobiece **niesprawdzone**. Wartości można zmieniać
  w kliencie badawczym (`hooks.cfg`: `do carry.log|grip|pole|finger|roll …`, plik `client/game/research_carry.cpp`).
- **Protokół:** `Carry` (przedmiot, ilość) dla własnej postaci i dwa pola w `PlayerLook` dla pozostałych. Protokół
  zostaje na 16, bo 0.17.0 nie jest wydane.
- **Zasady po stronie Lua (`rp_inventory`):** „Weź na ramię” / „Odłóż z barku” w oknie ekwipunku, najwyżej jedna, tylko
  rzeczy z `carry = true` (drewno). Ręce zajęte: nic do ręki, żadnej pracy (`rp_ui:setBurden`), bez biegu
  (`rp_policy:setBurden`). Wyrzucenie, oddanie lub sprzedaż drewna, śmierć i zatrzymanie zasobu zdejmują ładunek.
  Serwer jest autorytatywny: klient tylko rysuje to, co usłyszał.
- Narzędzie strojenia (tylko wersja badawcza): `client/game/research_carry.cpp`, rozkazy `carry.log`, `carry.upper`,
  `carry.fore` w `hooks.cfg`.

## Czynności widziane przez innych (etap C)

Sprawdzone w grze 2026-12-10 na postaci bota (`/czynnosc` od administratora, obserwacja z drugiej gry):

- **Jak:** `PlayerLook.activity` (protokół 19) niesie klucz z [`shared/activities.h`](../shared/activities.h).
  Klient ładuje montaż gry z `/Game/GFX/Characters/Male/Mature/Animations/` (tabele `DT_PlayerAnimMontages`,
  siedzenia i `DT_Emotes`), bierze sekwencję z jego `SlotAnimTracks` i gra ją na ciele cudzej postaci
  (`SkeletalMeshComponent.PlayAnimation`, jak zamach bronią). Montaż z kilku części (sen: kładzenie się 6 s, potem
  leżenie 8,3 s) gra pierwszą część raz, a ostatnią w kółko. `swing` bierze pierwszy cios trzeciej osoby z klasy
  narzędzia w ręce (`InitialComboMontages_*_TP`).
- **Wynik:** praca rękami (`AM_Crafting_Loop_TP`), kowadło, siedzenie na ziemi (`AM_Sit_Idle_NPC`), sen, drwal
  (`AM_Lumberjack1_NPC`, 25,8 s), trafienie, machanie ręką i taniec wyglądają dobrze. Zamach siekierą
  (`AM_AOH_ComboFromRight_1_TP`) idzie z siekierą w ręce. Przy kowadle postać nie ma młotka w ręce (montaż gry go nie
  daje, rekwizyt dokłada gra osobno).
- **Ograniczenia:** własna postać nie pokazuje czynności. Animacje z gry mają szkielet mężczyzny, ciało kobiety też;
  wersje `_Fem` są tam, gdzie gra je ma. Ciało poruszające się jak kobiety z wioski (inny szkielet) nie gra czynności.

## Zwierzyna (pierwsza część etapu H)

Sprawdzone w grze 2026-12-10 (zasób `rp_hunting`, teren doliny z `data/terrain/valley.bin`):

- **Próba:** klient badawczy (`client/game/research_animal.cpp`, rozkazy `model.animal`, `model.aspawn`,
  `model.aplay`) znalazł klasy zwierząt gry (`/Game/Blueprints/Animals/GroundAnimals/Prey/...`), ich siatki i próbki
  przestrzeni chodu (`BS_Deer_WalkRun`: stanie, chód, kłus, bieg, sprint; dzik, zając i wilk bez kłusa). Animacji
  śmierci zwierzęta gry nie mają.
- **Jak:** zwierzę to postać serwera z `PlayerLook.creature` (protokół 19, klucz z
  [`shared/creatures.h`](../shared/creatures.h)) i flagą „martwe”. Klient nie robi istoty gry (jej AI), tylko
  `SkeletalMeshActor` z siatką zwierzęcia i gra jedną z czterech animacji zależnie od prędkości (szybkość animacji
  dopasowana do prędkości, 0,6–1,8). Martwe leży na boku (obrót 90°). Serwer trafia zwierzęta ciosem w miarę ich
  promienia (`Server::Swing`); co robią, postanawia Lua.
- **Wynik:** sarny stoją i chodzą po gruncie, uciekają przed postacią; martwa sarna leży na boku na ziemi (bez
  zapadania się i wiszenia); oprawianie nożem: pasek pracy, „Oprawiono: 10 × Mięso, 4 × Skóra.”, ciało znika; dzik
  podbiega i gryzie (przy 21 co 1,5 s postać stojąca w miejscu ginęła, więc domyślnie 14 co 2 s). Zapisy gry bez zmian.
- **Niesprawdzone w grze:** wygląd biegu przy ucieczce z bliska (zwierzę widziane tylko z daleka), jeleń i zając
  z bliska, wilk.
- **Ograniczenia:** brak animacji śmierci i ataku, zwierzęta nie omijają się nawzajem, nie ma stad za przewodnikiem.

## Walka w czterech kierunkach (etap I)

**Próba** (klient badawczy, rozkazy `model.combos`, `model.cload`, `model.aplay N id`): gra ma ciosy jednej broni
w ręce w trzech kombinacjach z prawej i trzech z lewej (`/Game/GFX/Characters/Male/Mature/Animations/Combat/`: `TP/AOH`
w trzeciej osobie, `FP/AttackOneHand` w pierwszej), blok (`TP/Block/AOH_Block_TP`, `AOH_HoldUp_NonAdditive_TP`,
w pierwszej `AOH_Block_Up/Down/Center`), pchnięcie włócznią tylko w trzeciej osobie (`Pike/TP/AM_Pike_Attack_TP`)
i łuk (`AM_B_Shoot_TP`, `AM_Bow_Shoot_FP`). Kierunek ciosu odczytany z toru prawej dłoni (`GetSocketTransform`
`hand_r` co 50 ms): `ComboFromRight_1` to cios poziomy z prawej, `ComboFromLeft_1` z lewej, `ComboFromRight_3`
z góry (dłoń z 158 do 69 cm), `ComboFromRight_2` zamach z lewej od dołu, `Pike_Attack` pchnięcie (dłoń 55 cm do przodu
w 450 ms). Wybrane: prawo `Right_1`, lewo `Left_1`, góra `Right_3`, pchnięcie `Pike_Attack` (trzecia osoba)
i `Right_2` (pierwsza osoba, bez pchnięcia w grze). Zamach to animacja ciosu zatrzymana w szczycie (prędkość 0),
cios to jej dalszy ciąg.

**Wbudowane (protokół 20):** kierunek z ruchu myszy (obrót kamery z ostatnich 250 ms, co najmniej 1,5°: w prawo, w lewo,
w górę: z góry, w dół: pchnięcie). Trzymany lewy przycisk to zamach (`Swing` faza 0, inni widzą `PlayerSwing`),
puszczony to cios (faza 1), który serwer puszcza nie wcześniej niż po `windup` i liczy trafienia `strike` ms później.
Prawy przycisk to blok po stronie myszy (`Guard` ze stroną, `PlayerGuard`), w trakcie zamachu to zwód. Blok działa tylko
po stronie ciosu (`GuardAgainst`) i przodem do atakującego. `stopPlayerSwing` przerywa zamach i lecący cios (w
`rp_combat` każdy cios przyjęty bez bloku). Testy: `test_join` („blows”: kierunki, zamach, opóźnienie, strony bloku,
zwód, przerwanie), `test_rp` (blok po złej stronie, z góry, mnożniki).

**W grze (2026-12-10, serwer testowy, bot z mieczem jako przeciwnik):** u bota widać zamach z lewej zatrzymany
w szczycie (dłoń z mieczem cofnięta na lewe biodro), zamach z góry (miecz uniesiony nad prawym barkiem) i jego cios
po puszczeniu, a także postawę bloku (miecz poziomo przed ciałem). Serwer rozstrzygnął moje ciosy zgodnie z regułą:
cios z prawej w blok bota po jego lewej był zablokowany, cios z lewej w ten sam blok przeszedł. Własny cios
w pierwszej osobie gra się (`PlayAnimMontage` zwraca 2 s), ale na ekranie nie widać ani rąk, ani miecza. Nie wiadomo,
czy to błąd, czy ograniczenie widoku, bo zdalnie sterowana mysz obracała kamerę skokami. Zapisy gry bez zmian.

**Niesprawdzone:** własny widok ciosu i bloku w pierwszej osobie (do obejrzenia przez gracza), wskaźnik kierunku na
ekranie (go nie ma: kierunek widać dopiero po animacji), blok własnej postaci po stronie (gra ma jedną postawę bloku),
przerwanie ciosu po trafieniu widziane przez innych.

## Walka z konia i łuk (etap J)

**Wbudowane (protokół 21):** `PlayerLook.mount` (klucz zwierzęcia, na którym gracz siedzi; inni widzą go w siodle
i w animacjach jeźdźca z gry, tak szybkich jak koń, siedzenie `35` do przodu i `65` w górę od środka konia, dobrane
w grze), `Armed` z rodzajem broni (`on = 2`: łuk), `Swing` z nachyleniem kamery (`i16`, dziesiąte części stopnia),
wiadomości `Arrow` (id, strzelec, położenie i prędkość) i `ArrowEnd` (id, jak: zgubiona, wbita, trafienie, miejsce).
Serwer: dosiadanie (`mountPlayer`/`dismountPlayer`; koń z NPC kopiuje stan jeźdźca), strzały liczone co tik
(`kArrowGravity` 980, `kMaxArrowSpeed` 12000), trafienia tym samym wyborem celów co cios, `onPlayerShoot` (z
`cancelEvent`) i `onPlayerSwing` ze strzałą. Gamemode: `rp_inventory` liczy strzały w ekwipunku (`rp:arrows`,
`spendArrow`), `rp_combat` uzbraja w łuk i liczy obrażenia strzały, `rp_riding` to koń gracza (`/kon`, `/zsiadz`).
Testy: `test_join` („riding and a bow”), `test_coverage`.

**W grze (2026-12-10, serwer testowy, bot jeździec jako cel):** jeździec na koniu u innych (koń z gry, siedzący bot
w chodzie konia, siedzenie dobrane rozkazem `carry.seat`); łuk w ręce (pierwsza osoba pokazuje łuk), strzały
wypuszczane po naciągu 1,2 s dochodzą do serwera (`shoots (draw 1.00), N arrows left`), klient rysuje strzałę z gry
(`S_Arrow_Stone`, 84 cm wzdłuż osi X, więc obrót zerowy to lot po osi; sprawdzone rozkazem `carry.arrow x y z yaw pitch`)
i pokazuje ją aż do wbicia; strzał z konia wychodzi z wysokości siedzącego. Własny widok jeźdźca jest uproszczony:
koń pod własną postacią nie jest rysowany (kamera byłaby w jego głowie), a kamera zostaje na wysokości stojącego.

**Niesprawdzone / do zrobienia:** trafienie strzałą w bota i w konia w grze (serwer przechodzi to w testach), pozycja
strzały w locie względem celownika, animacje łuku z gry (`AM_B_Shoot_TP`, `AM_Bow_Shoot_FP`, `B_AimPose`: dziś strzelec
robi ruch pchnięcia), łuk w rękach strzelca w trzeciej osobie, własny widok jeźdźca z kamerą na wysokości siodła,
prędkość gracza na koniu (jedzie tak szybko, jak biegnie), cios z konia widoczny jako cios jeźdźca (animacje ciosu
to cała postać, więc siedzenie się gubi), strzały zatrute.

## Meble: gotowe (0.15.0)

Meble działają jako część gamemode'u ([opis](gamemode.md#furniture)): `rp_furniture`, katalog z gry
(`make_items.py`), protokół 14 (mebel wśród budynków, flagi stawiania), `createFurniture`, miejsca „w ostateczności”
(`createWorldObject { fallback }`: bez tego w domu `E` otwierał dom zamiast skrzyni).

**Sprawdzone w grze** (Valley, gra 2.7.0.5, jeden komputer, zwykły klient, 2026-11-30): menu **B → Meble** z nazwami z
gry; skrzynia i łóżko zielonym duchem w domu postawionym przez serwer; skrzynia po restarcie serwera, `E`, włożenie
rzeczy (także w bazie serwera); łóżko „Tu się odradzam” (zapis w bazie); ognisko na dworze, rzemiosło przy nim,
zabranie ze zwrotem patyków. **Tylko w testach automatycznych:** odrodzenie przy łóżku po śmierci, odmowy (cudzy i
niegotowy budynek, chronione miejsca, za daleko), drugi gracz i zamknięta skrzynia, blokada rozbiórki z meblami,
`/usunmebel`, MariaDB. **Niesprawdzone:** dwie gry naraz, pozostałe 170 mebli w grze (te same klasy tworzenia),
piętra.

## Meble: próba techniczna

**Wynik: da się, także wewnątrz domu (meble stawiane na podłodze). Nierozwiązane: meble na ścianach.** (Valley, gra
2.7.0.5, jeden komputer,
2026-11-30; kod badawczy `client/game/research_furniture.cpp`, tylko w kliencie badawczym.)

W grze jest **377 mebli** (`DT_ListOfFurniture`, 357 klas): każdy ma materiały (`Resources`), technologię i zasady
stawiania (na ziemi, na podłodze, na ścianie).

| Pytanie | Odpowiedź |
|---|---|
| Duch mebla jak w singlu? | Tak: `SpawnFurnitureGhost`, a gra sama prowadzi go **za wzrokiem** gracza po ziemi (kamera musi patrzeć na ziemię w pobliżu) |
| Dlaczego czerwony? | Najpierw „koszt”: gra sprawdza materiały w swoim (pustym w multiplayerze) ekwipunku. Po wyczyszczeniu listy materiałów **w kopii ducha** (`FurnitureData.Resources`) ognisko na polanie było **zielone**; materiały i tak zabiera serwer |
| Mebel postawiony przez klienta (jak z serwera)? | Utworzenie klasy wiersza z `BuildAtTheBeginning`, bez ducha, właściciel 0. Wygląda najpierw jak biały model; **`DisableGhost` daje prawdziwy wygląd** (sprawdzone: skrzynia, łóżko). `FinishFurniture` tego nie robi |
| Kolizja? | Tak: postać zatrzymała się na skrzyni |
| Usunięcie? | `K2_DestroyActor` (nic nie zostaje) |
| **Wewnątrz domu postawionego przez nas?** | Sama gra: **nie** (duch zapada się pod podłogę, także w domu z wioski). Z dwiema poprawkami po stronie klienta: **tak** (niżej) |

**Proponowany projekt** (ten sam podział co przy budynkach):

- **Na zewnątrz** (ogniska, stoły, warsztaty na ziemi): duch gry z wyczyszczonym kosztem; serwer sprawdza materiały,
  limit, odstępy, chronione miejsca; klient tworzy mebel i woła `DisableGhost`.
- **Wewnątrz domu:** duch gry z dwiema poprawkami (niżej); serwer sprawdza, że mebel, którego wiersz nie pozwala stać
  na ziemi, leży w obrysie budynku (z wyłączonym wymogiem terenu gra przyjęłaby też ziemię na zewnątrz).
- **Co meble robią (po stronie serwera):** skrzynia = pojemnik z oknem (jak ekwipunek), łóżko = miejsce odrodzenia,
  **ognisko, stół warsztatowy i inne = warsztaty rzemiosła** (to załatwia też punkt 9 roadmapy).
- Katalog mebli z gry robi `make_items.py`, jak katalog budynków; protokół: meble jak budynki (numer, wiersz,
  miejsce, obrót).

### Duch mebla wewnątrz domu: przyczyny i poprawki (wariant B)

1. **Linia ducha omija podłogi.** Gra prowadzi ducha linią od kamery po kanale śledzenia **`Landscape`** (typ 7,
   `ECC_GameTraceChannel7` = 20). Części budynków go nie blokują, więc linia trafia w teren pod domem (w sprawdzonych
   miejscach 31–65 cm niżej). W domu z wioski gry jest tak samo. Jak gra dla jednego gracza stawia meble w domach,
   **nie ustaliłem**.
   *Poprawka:* na czas ducha `BuildingModuleMesh` części budynków w pobliżu blokuje kanał 20
   (`SetCollisionResponseToChannel`), potem wraca do poprzedniej odpowiedzi (sprawdzone: 17 z 17, linia znów trafia
   w teren). Same części podstawy = podłogi; wszystkie części = także ściany, wtedy duch nie przechodzi przez ścianę,
   a skrzynia przyłożona do ściany jest czerwona.
2. **Duch skrzyni ma cudze zasady.** Jego `FurnitureData` pochodzi z wiersza klasy (`Chest`), nie z wiersza, o który
   prosiliśmy (`SimpleChest`): ma `PlacementOnLandscape = true`, choć `SimpleChest` ma `false`. Gra wymaga wtedy, żeby
   trafiony obiekt miał tag `Landscape`, i pokazuje „przeszkodę”.
   *Poprawka:* klient ustawia tę flagę w duchu według wiersza z katalogu (tak jak czyści koszt).

**Sprawdzone w grze** (dom `House1` utworzony kodem badawczym poza wioską, tą samą metodą, co domy z serwera): skrzynia
i łóżko **zielone** na podłodze (`placeable=1`, wysokość podłogi); prawdziwa skrzynia utworzona w tym domu stoi i
wygląda poprawnie. Flaga `interior` zostaje 0, ale duchowi nie przeszkadza; o tym, czy mebel jest w domu, rozstrzyga
serwer z obrysu budynku.

**Do zrobienia przy właściwej funkcji:** dla wierszy „teren i podłoga” (np. ognisko) wymóg terenu wyłączać na
podłodze (planowana reguła: wymagany tylko gdy wiersz ma teren i nie ma podłogi; **niesprawdzone**).

**Nierozwiązane: meble na ścianach** (`Shelf_A`, `Shelf_B`). Próba przy właściwej funkcji: ściana przestaje blokować
kanał `Placeability`, na którym mebel ścienny szuka przeszkód (słupy nadal ją dają), a duch dostaje limit kąta 95°
(gra mierzy kąt między pionem mebla a powierzchnią: na ścianie 90°, więc przy 30° mówi „zbyt nierówny teren”). Duch
był wtedy **zielony**, ale **postawiona półka znika w plecionce ściany** (punkt trafienia leży w niej, a obrót ducha
nie bierze pod uwagę ściany); obracanie `R` tego nie naprawia. Potrzebne byłoby odsunięcie od ściany i ustawienie
przodem na zewnątrz. Kod ścienny usunięty; gamemode mebli ściennych nie pokazuje.

**Niesprawdzone:** drzwiczki i animacje skrzyni (otwieranie skrzynią serwera), dom postawiony przez serwer (menu **B**),
inne domy niż `House1`, piętra i schody, ustawienie wielu mebli naraz, dwie gry.

## Rolnictwo (N9): próba techniczna

**Wynik: da się, i to polami samej gry.** Klient stawia pole w działającej grze, a o każdym kwadracie (ziemia, roślina,
etap wzrostu) decydują zapisane w nim dane, więc może nimi rządzić serwer. (Valley, gra 2.7.0.5, jeden komputer,
2026-12-01; kod badawczy `client/game/research_field.cpp`, tylko w kliencie badawczym.)

| Pytanie | Odpowiedź |
|---|---|
| Czy pola gry działają w świecie multiplayera? | Tak: 21 pól (`BP_Field`) i 9 sadów (`BP_Orchard`) wiosek; widziany z bliska dojrzały len |
| Jak pole jest zbudowane? | Kwadraty 2 × 2 m, w każdym 4 miejsca na rośliny (listy `ListOfChunks` i `ListOfPlantSlots`): stan (nieoczyszczony, niezaorany, z nawozem, zaorany, rośnie, do zbioru), etap rośliny, nasiono, żyzność |
| Czy klient postawi pole w działającej grze? | Tak, czterema krokami (niżej). Siatka sama dopasowuje się do rozmiaru: 600 × 400 cm to 3 × 2 kwadraty. Stają paliki gry |
| Ziemia? | Zapis stanu i `UpdateChunkGround`: **zaorana ziemia** wygląda jak w grze (widziana). Stan „nieoczyszczony” zmazuje ją i trawa wraca. Wyglądu nawozu nie sprawdziłem |
| Rośliny? | Zapis etapu i nasiona, potem `UpdateChunkInstances`: na różnych kwadratach **różne rośliny** (len i młoda pszenica, widziane). Stan „zaorany” je zdejmuje |
| Pory roku? | Po zmianie pory przez serwer na zimę rośliny przykrył śnieg, a **dane pola się nie zmieniły**: gra niczego sama nie przestawia (sprawdzone przy zmianie pory; dłuższej gry nie) |
| Usunięcie? | Najpierw wszystkie kwadraty na „nieoczyszczony” i `UpdateChunkGround`, potem `K2_DestroyActor`: nic nie zostaje. Samo `K2_DestroyActor` zostawia zaoraną ziemię namalowaną na gruncie |
| Podgląd wytyczania jak w singlu? | `SpawnFieldGhost`: palik gry chodzi za wzrokiem, gra mówi, czy można. Rozciągania do drugiego rogu **nie sprawdziłem** (po `SetFirstCorner` pierwszy róg dalej szedł za wzrokiem; przypuszczam, że brakuje znacznika `IsFirstCorner`, który ustawia obsługa kliknięć gry) |

**Jak postawić pole:**

1. Utworzyć aktora `BP_Field` z `BuildAtTheBeginning`, `InitSize` (rozmiar w cm) i właścicielem 0.
2. Wpisać mu `SystemsManagerReference` (obiekt `BP_SystemsManager_C`). Pola wiosek to mają, nowe nie; **bez tego
   kwadraty nie powstają**.
3. `CreateField(false)`: znika zielony podgląd, stają paliki.
4. `CreateChunks(1, false)`: kwadraty i miejsca na rośliny. **Powstają z opóźnieniem** (były po kilkunastu sekundach;
   dokładnego czasu nie mierzyłem), więc klient musi na nie poczekać, zanim zapisze w nich stan.

**Dane gry:** `DT_ListOfSeeds` ma dla każdego nasiona porę siewu i zbioru oraz dla każdego etapu model rośliny, liczbę
pór roku i plon; `DT_ItemToSeed` łączy przedmiot z nasionem.

**Proponowany projekt** (ten sam podział co przy budynkach):

- **Serwer** trzyma pola (miejsce, rozmiar) i każdy kwadrat; sprawdza narzędzie (motyka, kosa), nasiona, nawóz, porę
  siewu, odległość i limity; wzrost liczy ze swojego kalendarza; plon i zużycie to jedna transakcja.
- **Klient** stawia pole czterema krokami wyżej, wpisuje stan kwadratów i każe grze narysować ziemię i rośliny. Teren i
  przeszkody przy wytyczaniu ocenia gra gracza (ten sam uzgodniony wyjątek co przy budynkach).
- **Praca na polu:** klawisz **E** na kwadracie (obsługa narzędzi samej gry zostaje zablokowana).

**Niesprawdzone:** dwie gry naraz, pole na zboczu, duże pole i wiele pól (wydajność), sady, pozostałe rośliny, nawóz,
chowanie drzew i kamieni pod polem, powrót pola po ponownym wejściu do świata, Oxbow i Backwood.

### Rolnictwo: gotowe, sprawdzone w grze

Pola, praca na nich i wzrost są w platformie (protokół 15) i w gamemode `rp` (zasób `rp_farming`,
[opis](gamemode.md#farming)). W grze (Valley, 2.7.0.5, jeden gracz, 2026-12-05) sprawdzone na polu 4 × 4 m:
wytyczenie duchem gry od **B** do słupka, odrzucenie pola za blisko budynku i na przeszkodzie, orka, siew pszenicy
jarej i ozimej, podgląd tego, co rośnie, dojrzała (złota) pszenica po zmianie pory, także na żywo, zbiór do
ekwipunku ze zużyciem narzędzi, okno pola, usunięcie pola pustego i z roślinami, powrót pola po ponownym wejściu.

Co próba w grze zmieniła w stosunku do [próby technicznej](#rolnictwo-n9-próba-techniczna):

- **Kroki 1–4 muszą pójść w tej samej klatce, w której powstaje aktor.** Gdy `CreateField` i `CreateChunks` szły
  po 150 ms, pole wytyczone duchem nie dostało żadnego kwadratu; w kliencie badawczym po 17 s też nie, a w tej samej
  klatce od razu 4 z 4. Same kwadraty pojawiają się po około 1,5–2 s.
- **Pole szerokie na jeden kwadrat nie dostaje kwadratów**, a gra stawia je na siatce 50 cm. Dlatego boki mają od 2
  kwadratów (4 m), a róg jest zaokrąglany do siatki.
- **Duch rozciąga się do drugiego rogu**, gdy po `SetFirstCorner` zapisze się `IsFirstCorner`. Liczbę kwadratów
  i przeciwległe rogi bierze się z `XSize`, `YSize` i `Corners` ducha. Drugi róg da się wskazać tylko kilka metrów od
  postaci; przy większym polu trzeba podejść (można w trakcie wytyczania).
- **Po zmianie etapu trzeba wywołać `UpdateMeshes`.** Pole ma jeden model na roślinę i na polu utworzonym w trakcie
  gry zostaje on modelem pierwszego etapu, także dla dojrzałej pszenicy. Skutek uboczny: gdy na jednym polu stoi ta
  sama roślina w dwóch etapach (np. zeszłoroczna ozima przed zniknięciem obok świeżo zasianej), obie wyglądają tak samo.

**Niesprawdzone w grze:** dwóch graczy, nawożenie, inne rośliny niż pszenica, pole większe niż 4 × 4 m wytyczone
duchem, pole na zboczu, wiele pól (wydajność), Oxbow i Backwood. Sadów nie ma.

**Wydane w 0.16.0-alpha (2026-12-05).** Spakowany serwer Windows z danymi gry przeszedł z botem drogę nowego gracza
od zera do plonu (motyka i sierp spod ręki, worek i ziarno od kupca, pole, orka, siew, jesień ustawiona przez
właściciela z konsoli, zbiór). Za monety na start starcza na worek i jedno ziarno, czyli jeden kwadrat. Na VPS
sprawdzone: start serwera z 9 roślinami polowymi, bot przez internet dochodzi do logowania, kopia launchera 0.15.1
sama się zaktualizowała. Samego rolnictwa na serwerze alpha nikt jeszcze nie grał.

## N6 i dalej: mechaniki z singla

Dane gry (przedmioty, receptury, budynki, meble, kupcy, zadania: `gamedata/`, 311 tabel) są podstawą. Każdy etap
kończy się próbą w grze.

| Etap | Co | Jak po stronie serwera | Ocena |
|---|---|---|---|
| N5 | rzemiosło i warsztaty (receptury 1:1) | transakcje: składniki → produkt, czas po stronie serwera | realne |
| N6 | zbieranie: drzewa, kamienie, rośliny | serwer pamięta, co ścięte i kiedy odrośnie; klient pokazuje i prosi | próba udana ([wyżej](#n6-zbieranie-próba-techniczna)) |
| N7 | umiejętności i doświadczenie, potrzeby, temperatura, pory roku, pogoda | liczby i czas na serwerze | realne |
| N8 | budowanie i meble | budynek jako obiekt serwera, stawiany u wszystkich | budowanie **zrobione** ([wyżej](#budowanie-w-grze-gotowe)); meble [od 0.15.0](#meble-gotowe-0150); drzwi dla innych graczy [wbudowane](#drzwi-u-wszystkich-wbudowane), wydane w 0.17.0 |
| N9 | rolnictwo i zwierzęta gospodarskie | wzrost i stan na serwerze | rolnictwo **zrobione** ([wyżej](#rolnictwo-gotowe-sprawdzone-w-grze)); sady i zwierzęta nie |
| N10 | walka między graczami | trafienia sprawdzane na serwerze | broń białą i pancerze **wydano** w 0.19.0 ([niżej](#walka-między-graczami-n10-2026-12-07)); łuk i pięści nie |
| N11 | handel z kupcami, zadania, podatki, wieś i dynastia | Lua na danych gry | dużo pracy, mało ryzyka technicznego |
| N12 | zwierzęta dzikie i NPC | ktoś musi prowadzić ich sztuczną inteligencję | **największe ryzyko**: serwer nie ma gry; „wybrana gra liczy NPC” łamie zasadę serwera. Pierwszy krok zrobiony: [postacie prowadzone przez serwer](#npc-prowadzone-przez-serwer-n12-pierwszy-krok) |

„Lepiej niż w singlu” tam, gdzie multiplayer na to pozwala: handel i frakcje graczy, wspólne budowanie z uprawnieniami,
okna czytelniejsze niż w grze. Nie obiecuję, że wszystko da się 1:1. Przy N6, N8, N10 i N12 najpierw będzie próba
techniczna z odpowiedzią, czy i jak da się to zrobić.

To praca na **wiele sesji**. Terminu nie podaję. Zaczynam od N1, N2 i N3.

## Zgody, o które zapytam po drodze

Fonty (N2), ewentualne narzędzia do badania gry, kolejne zmiany ustawień gry. Instalacja Cheat Engine nadal wymaga
osobnej zgody. Przed każdą próbą w grze kopia zapisów.

## Jazda z gry (badania 2026-12-11 i 12)

Cel: dosiadanie i jazda zrobione przez samą grę (wtyczka AdsMountingSystem), a na koniu nasza walka mieczem i łukiem.
Stan (2026-12-12): **jazda z gry działa** (przepis niżej), sprawdzona w grze klawiszem W: koń rusza i biegnie (640 do 718
cm/s, bieg jeździecki 722, galop 1076), kamera jest poza koniem. Nic z tego nie jest jeszcze w kliencie produkcyjnym; są
narzędzia badawcze (tylko wersja badawcza klienta:
`model.hbuy/ride/unride/prep/hint/hsummon/hcan/hposs/hctl/hdrive/hmove/hcam/hcams/dis/cride/cdis/hrc/hmode/hbpi/hstate/hplayer/hview`).

**Przepis na jazdę z gry (kolejno, wszystko na kliencie):**
1. `BP_AnimalsManager_C.SpawnHusbandryAnimal("Horse_Male" lub "Horse_Female", Home = najbliższy `BP_MasterBuilding_C`,
   `UseTransform/Home` = false)`, potem `K2_SetActorLocation` konia obok postaci.
2. Kontroler gracza (`PC_Player_C`): `BeginMountingActor(newMount = koń, linkedActor = 0, mountingResponse)` (to jest natywny
   tor wtyczki; `StartPawnMounting` na postaci daje to samo). Kontroler przejmuje konia (`riderController.mountActor` = koń,
   `ownedPawn` = postać, pionek = koń), a `HasDriver` konia jest prawdą.
3. **`PlayerReference` konia := postać jeźdźca** (zapis wskaźnika w pamięci). Bez tego zdarzenie konia
   `MoveForward/Backwards_Axis` (`BP_HusbandryAI_C`) nic nie robi: sprawdza `HasDriver` i `IsValid(PlayerReference)`, a potem
   flagi jeźdźca (`bLockMovement`, `Inventory Open`, `bIsInDialogue` i inne), i dopiero wtedy ustawia `TargetMountInputForward`.
   Tego pola nie ustawia ani `BeginMountingActor`, ani `StartPawnMounting` (ustawia je prawdziwy tor z `Interact`).
4. Kamera: `UpdateMountCamera(ViewMode, Force = true)` na koniu (bez tego ramię ma długość 0 i kamera jest we wnętrzu konia).
   Tryb 0 i 1 dały podobny widok z poziomu jeźdźca; trzecia osoba zza konia jeszcze nie sprawdzona.
5. **Jeździec jako pionek (wybrane rozwiązanie produkcyjne):** po `BeginMountingActor` i kamerze oddać kontroler postaci
   (`Possess(jeździec)`): kamera i ręce pierwszej osoby zostają jeźdźca (widać uszy konia z siodła, miecz i łuk w rękach), a
   kontroler dalej steruje koniem, jeśli `InputMode` kontrolera jest 2 (`Possess` zeruje go: zapisywać 2 co klatkę, gdy nie
   ma okna). Z koniem jako pionkiem też jeździ, ale ręce i kamera postaci przepadają. Oś konia wołana jest przez
   `BP_HusbandryAI_C` (nie `BP_AnimalBase_C`), co klatkę, także z zerem. Sprawdzone: W (do 540 cm/s i więcej), mysz kieruje
   (koń wjechał w drzewo), `BeginDismountingActor` stawia jeźdźca obok i wraca widok pieszy.
6. Zsiadanie: `BeginDismountingActor(Response)` na kontrolerze (postać wraca jako pionek).

**W kliencie produkcyjnym (od protokołu 22, `client/game/riding.cpp`):** serwer mówi `Ride` (`/kon`), klient robi konia, dosiada go
tym przepisem i trzyma stan (`InputMode` 2, `PlayerReference`), a gdy postać zsiadła z konia kluczem gry albo koń zginął,
wysyła `Ride` 0, na co serwer zdejmuje jeźdźca. Blokada zwierząt (`animals`) jest zdejmowana tylko na jedno wywołanie
(`FeatureSwitches::Lend`). Serwer podnosi limit prędkości jeźdźca (`ridingSpeed`) i przywraca go po zsiadzie.

**Łuk i miecz w siodle (2026-12-12):** miecz z konia działa tak jak z ziemi (zamach z gry widać z siodła). Łuk: zamach tak
samo; pozę naciągu daje **`StartAiming` / `StopAiming`** (na trzymanym `BP_HoldableItem_Bow_C` i na postaci; interfejs
`BPI_RangeHoldable`): same ręce unoszą łuk. Nie działają i nie dają widocznej zmiany: `SetAnimBowStretch`,
`Set Range Strength`, `SetStrengthAlpha`, `PlayShootMontage`, `PlayReloadMontage` (naciąg potrzebuje prawdziwego wejścia gry
i strzały w jej ekwipunku, który mamy pusty), a `RightMouseInput`/`LeftMouseInput` nie ustawiają `Aiming`. Na koniu
animacja jeźdźca (`Player_AnimBP`, `IsMounted`) zabiera ręce do uzdy i nie ma póz broni: tam naciąg to pchnięcie
pierwszej osoby wstrzymane w połowie (`kBowDrawnAt`), a puszczenie je dokańcza. Narzędzie badawcze: `model.aim`.
Sprawdzone dalej (2026-12-12): strzała w ekwipunku gry (`aim 18`) nie zmienia pozy: naciągu cięciwy nie da się wywołać
`LeftMouseInput`/`SetAnimBowStretch`, bo prawdziwy naciąg idzie z wejścia myszy samej gry (nasz klient ją omija); strażnik
pustego ekwipunku wyrzuca też dodane strzały. Z konia: miecz trafia bota (17,6 z pchnięcia), strzała trafia bota (30,0),
koń serwera stoi dokładnie pod jeźdźcem dla innych (ta sama pozycja). Klawisz zsiadania gry to X (`DismountAction`); jego
wejście nie dociera do jeźdźca jako pionka, więc klient czyta X sam (`GetAsyncKeyState`, tylko gdy okno gry jest na
wierzchu i nic nie bierze wejścia), mówi serwerowi `Ride` 0 i zsiada.
**Naciąg z konia 1:1 jak pieszo (2026-12-12, protokół 23, sprawdzone w grze na jednym komputerze):** zastąpił pchnięcie
i ręczne IK opisane niżej. Klient trzyma ukryte „ciało dawcy” (komponent z `Player_AnimBP` postaci i dopiętymi
warstwami łuku), któremu wpisuje to, co ma postać pieszo w pierwszej osobie (`ALS_ViewMode`, `ToolType`,
`IsHoldingBow`, `FullBodyAimOffset`…), i przenosi z niego tułów na poseable jeźdźca. Model jeźdźca na koniu jest
przechylony, więc tułów ustawia się **w świecie** (pionowo, obrót za kamerą), a w pierwszej osobie pochyla razem z
kamerą wokół oczu (1 cm w prawo, 10 do przodu, 5 w górę od kości głowy). Zmierzone w układzie kamery: głowa, ramiona,
dłonie, łuk i strzała zgadzają się z pieszym co do 1 cm przy każdym kącie. Na łuku widać strzałę z gry (własny
komponent `Arrow` łuku), bez strzał łuku nie da się naciągnąć (`Armed` 3), a serwer wypuszcza strzałę z miejsca
cięciwy. Nie sprawdzone: co widzą inni gracze (strzała na ich cięciwie nie jest rysowana), miecz w siodle po przechyle
modelu.

Naciąg łuku z konia, dalsze badania (2026-12-12, narzędzie `model.aim 19–24`): animacje łuku gry to sekwencje
`Bow_Ready_Center_NonAdditive`, `Bow_Hold_Center_NonAdditive`, `Bow_Mid_Stretch_NonAdditive` (ręce pierwszej osoby),
`B_HoldPose_TP`, `B_MiddlePose_TP_NonAdditive` i przestrzeń `AO_Bow_Stretching(_TP)` (sam naciąg), grane przez
`Player_Bow_AnimBP`, którego jeździec nie używa (ma `Player_Rider_AnimBP` bez póz łuku). Montaże łuku (`AM_Bow_Shoot_FP`,
`AM_Bow_Reload_From_Hold_FP`, `AM_BowNew_*_FP`) grają w slocie `FireWeapon`, zdjęcie łuku (`AM_TakeOut_Bow_FP`) w `TakeOutLH`;
sloty postaci to `FullBody`, `AlwaysFullBody`, `LeftHand`, `RightHand`, `Emote`. Sekwencja łuku zagrana jako slot
(`PlaySlotAnimationAsDynamicMontage`) w `FullBody` pokazuje na koniu sam łuk przed jeźdźcem (bez rąk), w `FireWeapon`
nic; montaż `AM_BowNew_Reload_FP` unosi łuk z dołu. Żadna z nich nie pokazuje ani rąk, ani naciągniętej cięciwy, więc
produkcyjnie zostaje wstrzymane pchnięcie. Pieszy ma natywny naciąg gry (poza celowania). Własne ręce (2026-12-12, sprawdzone w grze): w pierwszej osobie gra rysuje ręce przez część „Torso” postaci (przy ukrytym
ciele), która idzie za ciałem z animacją; bank łuku trzyma kość `Socket_LeftHand` ciała. Podczas naciągu z konia klient
(`Avatars::OwnBow`, `PlayerControl::BowDraw`) robi poseable kopię ciała (jak przy kłodzie na barku), układa na niej obie ręce
dwukościowym IK (`ReachArm`: lewa trzyma łuk pionowo przed sobą, prawa idzie do cięciwy, od 0 do 1 w 0,6 s), przestawia
„Torso” i włosy/czapkę/brodę na to poseable (ukryte: w widoku z pierwszej osoby widać tylko ręce) i przepina łuk z gry do
`Socket_LeftHand` poseable; po strzale wszystko wraca. Cel rąk liczony od barku w przestrzeni siatki (x lewo, y przód,
z góra; cm), dostrojone na ekranie: lewa (-14, 42, 38) z obrotem dłoni 90°, prawa (6, 24, 44). Strojenie bez budowania:
`do carry.bow N` (N % naciągu, -1 koniec), `carry.bowl/bowlp/bowlr` (lewa: cel, łokieć, obrót), `carry.bowf/bowr/bowrp/bowrr`
(prawa: z, do, łokieć, obrót). Niesprawdzone: widok z trzeciej osoby, widok innych graczy.

**Po zsiadzie z konia (2026-12-12, sprawdzone w grze): ruch i klawisz P.** `BeginDismountingActor` zostawia postać z wyłączonym
komponentem ruchu (`CharacterMovement.IsActive` = 0, tick wyłączony): W nic nie robi, choć kamera i mysz działają. Koniec
zsiadania gry (`OnDismountingPawnFinished`) włącza go z powrotem, ale u nas koń znika przed jego końcem. Do tego gra
zostawia „kamerę akcji" w użyciu, więc `CanSwitchToTP` (bramka klawisza P, `CameraActionInput` → `PressedInput_CameraAction`)
zwraca 0 i P nie przechodzi do trzeciej osoby. Poprawka w `Riding::Remove`: `SetActive(true)` i `SetComponentTickEnabled(true)`
na `CharacterMovement` jeźdźca oraz `Change Camera(bUsePlayerCamera = true, BlendTime = 0)` na jeźdźcu; to jedyne miejsce, przez
które przechodzi każde zsiadanie (`/zsiadz`, klawisz X, śmierć konia). Po poprawce: prędkość 380 po zsiadzie, `CanSwitchToTP` = 1,
P przełącza widok. Narzędzia badawcze do tego: `model.pstate` (flagi pionka, ruchu, kamer i wszystkie pionki gracza),
`model.pquery` (odpowiedzi funkcji gry), `model.pmount` (stan komponentu jeźdźca), `model.pdetach`; cele czasowników `call`/`set`:
`movement`, `capsule`, `mesh`, `anim`, `tpcam`, `fpcam`, `tparm`, `fparm`. Pułapka testowa: `/kon` mówi „Koń jest za daleko", gdy
koń serwera został dalej niż `callRange` (400 cm) od postaci; klawisz 2 chowa miecz, gdy jest już w ręce.

**Dwa konie w jednym i T-pose w trzeciej osobie (2026-12-12).** Klient chował konia serwera pod jeźdźcem tylko w promieniu 30 cm,
a jego wygładzony tor spóźnia się w galopie o metr i więcej, więc obok konia z gry pojawiał się drugi. Teraz, gdy jazda z gry
trwa, najbliższy koń serwera w promieniu 8 m (`kRiddenNear`) nie jest rysowany jeźdźcowi (`Adapter::ownHorse_`). T-pose i głowa
osobno od korpusu w trzeciej osobie brały się z poseable kopii ciała pod jeźdźcem przy łuku i mieczu (ciało gry pokazuje się
tam samo): własne ręce łuku i miecza są więc tylko w pierwszej osobie. Animacja jeźdźca z gry w trzeciej osobie działa sama
(`model.ranim`: `IsMounted` = 1, `MountAnimalType` = 15, `MountMovementMode` = 1 w AnimBP i na pionku).

**Kamera na koniu (2026-12-12, sprawdzone w grze).** Po dosiadzie widokiem kontrolera zostawał koń (`PlayerCameraManager.ViewTarget` =
`BP_Horse_Male_C`, odczyt `model.pcam`), więc własne kamery jeźdźca (P, przejście pierwsza/trzecia osoba, ramię sprężynowe) nie
były widoczne: P do trzeciej osoby działało przez kamerę konia, z powrotem już nie (kamera zostawała 300 cm za jeźdźcem, a głowa
znikała jak w pierwszej osobie), a mysz nie zmieniała perspektywy. `Riding::KeepView` oddaje widok jeźdźcowi
(`SetViewTargetWithBlend`, co 200 ms, gdy `ViewTarget` to nie on). Po tym P przełącza widoki normalnie, także z mieczem w ręku.
Mysz na koniu nie ruszała widokiem w pierwszej osobie: gra obraca nią tylko kamerę konia (`GetMountCameraRotation`, obrót w
świecie, startuje od kierunku konia), nie kontroler. `KeepView` co klatkę ustawia kontrolerowi ten obrót (`SetControlRotation`), więc
pierwsza osoba, trzecia i wybór kierunku ciosu idą za myszą (sprawdzone: w bok, w górę, w dół). Konia obracają A i D; W jedzie
wzdłuż konia, nie tam, gdzie patrzy jeździec (sprawdzone). Na koniu nie ma ciosu z góry: mysz w górę wybiera pchnięcie, a
kompas nie pokazuje pola „z góry".

**Ręce z bronią idą za widokiem (2026-12-12).** Rysowane ręce (łuk, miecz) siedzą na kopii ciała zwróconej w stronę konia,
więc po obróceniu widoku zostawały z boku i zasłaniały ekran. `Avatars::TurnToView` obraca wszystko nad miednicą wokół głowy o
odchylenie widoku od ciała i o jego pochylenie. Ręka z łukiem stoi dalej od oczu (`bow_.left` = -4, 54, 22; poprzednio łuk
wypełniał ekran).

**Miecz z konia i kierunki (2026-12-12).** Wskaźnik kierunku (`mdmp:blows`, `ShowBlows`): cztery pola („z góry", „z lewej",
„z prawej", „pchnięcie") i napis BLOK; podświetla kierunek wybrany ruchem myszy (log klienta: „the mouse chose the direction").
Na koniu animacja jeźdźca nie ma ciosów gry, więc własne ręce rysuje klient (`Avatars::OwnFence`, `PoseFence`, poseable kopia ciała
jak przy łuku i kłodzie): zamach do góry po wciśnięciu, cios przy puszczeniu, blok pod prawym przyciskiem, lewa ręka na wodzach;
kierunek bierze z ruchu myszy, a miecz przepina do gniazda chwytu poseable. Fazy: 0 spoczynek, 100 zamach, 200 koniec ciosu,
300 spoczynek; czasy 350 / 220 / 420 ms (`PlayerControl::Fence`). Strojenie bez budowania: `do carry.fence KIERUNEK FAZA [blok]`
(-1 puszcza), `carry.fencew/fences/fencer/fencep` (zamach, koniec ciosu, spoczynek, łokieć prawej), `carry.fencel/fencelp/fencelr`
(lewa), `carry.fencerr/fencerw/fencers` (obroty dłoni). Sprawdzone w grze w widoku z pierwszej osoby, ręka w siodle i przy
zamachu w każdym z czterech kierunków i w bloku; rzeczywisty przebieg (przytrzymanie, puszczenie) tylko raz, w gęstym lesie, więc
niewiele widać. Chwyt miecza w dłoni jest do dostrojenia własnym narzędziem. `rp_riding.hit` pomija ciosy i strzały samego jeźdźca
(wcześniej własny miecz zabijał mu konia).

Co jeszcze **nie** było sprawdzone w chwili badań (część dalej niżej): `InputMode` kontrolera po dosiadaniu to 2 (tryb jazdy; w nim kontroler woła oś konia przez
`GetCharacterMount`); przy 0 kontroler woła oś postaci. A/D i mysz na koniu, zsiadanie w ruchu, zatrzymanie, zachowanie
konia po zsiadzie (zostaje pod AI hodowlanym), obrażenia konia, miecz i łuk w siodle. Tor `fin` (`OnMountingPawnFinished`)
nie jest do jazdy potrzebny.

- **Koń z gry powstaje.** `BP_AnimalsManager_C.SpawnHusbandryAnimal` zwraca konia, gdy `Home` jest budynkiem z świata
  (`BP_MasterBuilding_C`, w dolinie jest ich 118; pierwszy z listy wystarczył) **i `UseTransform/Home` = false** (koń staje
  przy budynku, nie w naszym miejscu). Z `UseTransform` = true i z `Home` pustym nie zwraca nic. Ownership 0 do 13 wszystkie
  działają, `Save` 0; jaka wartość oznacza „konia gracza", nie wiem (wartość 1 mają dzikie zwierzęta, 3 osły, 6 kury).
  Wymagana jest też reguła `animals` (`rp_policy.features`) i klasy konia w pamięci. Koń z managera ma kolizję i stoi na
  ziemi; surowy koń z `SpawnActor` spada przez teren.
- **Dosiadanie:** `StartPawnMounting(koń, 0, odpowiedź)` na postaci: status 0, sukces 1. Postać siedzi i jest przypięta do
  konia; kontroler przejmuje wtedy konia jako pionka (klient musi uznawać konia za postać: `ReadLocalPlayer`, zrobione).
  `PrepareToMount` ma sukces, ale nic nie zaczyna; `Interact` na koniu, `SummonMount` i `Interact` nie dosiadają.
  Wszystkie konie są `IsMountableByPawn`, `CanMountActor` i `IsMountableActor` = prawda.
- **Widok:** z koniem jako pionkiem kamera jest wewnątrz konia (ramię 0). Gdy kontroler oddać postaci jeźdźca
  (`Possess(postać)`), kamera jest dobra: pierwsza osoba z siodła, a `GetCharacterMount` zwraca konia.
- **(Przestarzałe: sterowanie działa, patrz przepis wyżej.)** Z koniem jako pionkiem klawisz W nie rusza (kontroler woła `MoveForward/Backwards_Axis` konia przez
  `GetCharacterMount` postaci, a jej już nie ma). Z postacią jako pionkiem koń ma nadal `AIC_Husbandry_C` (kontroler AI), nasze
  wywołanie osi nic nie rusza, a ruch postaci i konia bez kontrolera nie jest liczony (`bRunPhysicsWithNoController` = 0).
  Po `UnPossess` kontrolera AI koń z jeźdźcem został wyrzucony z miejsca (pozycja skoczyła o 100000 cm w kilka sekund):
  fizyka konia z jeźdźcem jest niestabilna.
- **Tor dosiadania w kodzie gry (ustalony z grafu wywołań, 2026-12-12):** koń `Interact`/`Interact_Client` -> postać
  `PrepareToMount` (-> `PrepareToMount_Client`, `ResetHoldable`, `Set ALS_Gait`) -> `MoveToMountingLocation` -> `PrepareForMounting` ->
  wtyczka `MountPawn` (`StartPawnMounting`) -> `MoveToMountingLocationComplete` -> `PlayMountingAnimation` ->
  `CheckIfFinishedMounting` -> `OnMountingPawnFinished` (`Change Camera`, `ReleasePlayerInputs`, `BindMountStatsHUD`, statystyki
  konia). Moje wywołanie `StartPawnMounting` omija środek; wołanie `OnMountingPawnFinished` po nim (`model.fin`) kończy się
  tym, że koń z jeźdźcem odlatuje (kilkanaście tysięcy cm w kilka sekund).
- **Zdarzenia konia nic nie dają z mojego wywołania:** `Interact` (też z `Timer`), `InteractStart`, `InteractInput` na koniu
  oraz `PressedInput_InteractAction` na postaci (klawisz E gry) nie zaczynają dosiadania; `IsInteractable` jest prawdą dla
  wszystkich własności, tylko własność 0 ma `ShowTimerUI` (przytrzymanie). Klawisz E naszej gry (RP) przechwytuje
  najbliższy obiekt (ognisko). Niesprawdzone: E z celownikiem dokładnie na koniu.
- **Najbliższy budynek** jako `Home` trzeba brać po odległości: kolejność budynków w świecie nie jest taka sama przy każdym
  uruchomieniu, a w okolicy startu nie ma żadnego bliżej niż 230 m (`hbuy` stawia konia obok postaci przez `K2_SetActorLocation`).
- **Następne kroki:** (1) odtworzyć prawdziwy tor dosiadania gry: zdarzenie postaci wołane przy E na koniu
  (`BP_Horse_Male_C.ExecuteUbergraph` woła `PrepareToMount` postaci, a `MoveToMountingLocation` woła `PrepareForMounting`);
  bytecode zdarzeń `Interact_Client`/`InteractInput` konia; (2) sprawdzić, jaki ownership i jaki `PlayerID`
  (`SetPlayerID_BPI`) daje „konia gracza", który `SummonMount` przywołuje; (3) znaleźć, kto przy prawdziwej jeździe przejmuje
  konia (AI wyłączone, kontroler gracza) i kamerę; (4) dopiero potem walka i łuk w siodle (nasze `Swing/Arm`) i naciąg
  łuku samymi rękami (`AM_B_Shoot_TP`, `B_AimPose`).

## Walka mieczem z siodła (2026-12-13)

- **Wzór:** nagrania z Bannerlorda (miecz z konia): zamach trzymany z ostrzem po stronie ataku, długie cięcie z obrotem
  tułowia, miecz w spoczynku nisko przy boku. Z Life is Feudal znalazła się tylko walka kopią w pierwszej osobie.
  O obrażeniach: Bannerlord liczy je z prędkości obu stron (wpis twórców, za PC Gamer 2017).
- **Animacja:** gra nie ma ciosów jeźdźca, a ciosy piesze nie tną po skosie, więc prawą rękę prowadzi klient
  (`Avatars::LeadBlade`): położenie dłoni i kierunek ostrza od oczu dla zamachu, środka i końca, łokieć przez IK.
- **Chwyt:** obrót dłoni liczy się z gniazda broni na animowanym ciele postaci. Odczyt z pozowanego szkieletu jest o klatkę
  spóźniony i potrafił dać zerowy kwaternion, który potem sam się podtrzymywał (ostrze nie słuchało kierunku).
- **Zasady (serwer):** własny koń nie jest trafiany (wcześniej każdy cios z siodła trafiał go z odległości 0), cios z boku
  sięga dalej w swoją stronę, siła z prędkości względnej (`rp_combat`).
- **Podgląd:** `carry.swing <kierunek> <faza*100> [1: blok]`, `-1` puszcza.
- **U innych graczy:** ich jeździec dostaje pozowalną kopię animowanego ciała i ten sam prowadzony miecz
  (`Avatars::PoseRider`); czasy ciosu są wspólne (`client/game/fence.h`). Tory liczone dla pierwszej osoby z zewnątrz
  wyglądały jak wyciągnięta ręka, więc widok z zewnątrz (inni i własna trzecia osoba) ma osobne tory i spoczynek.
  Trzymany blok nie gaśnie po czasie (gaśnie tylko niepuszczony zamach, po 20 s).
- **Sprawdzone w grze (bot jako drugi jeździec):** spoczynek, cięcia z prawej i z lewej, blok, własna trzecia osoba.
- **Niesprawdzone:** pchnięcie u drugiego gracza, trafienie w grze w drugiego jeźdźca, dwie prawdziwe gry.
