# Roadmapa po wydaniu alpha

> This planning document is kept in Polish.

Co dalej i w jakiej kolejności, a na końcu wszystko, co trzeba wiedzieć, żeby rozwijać platformę dalej. Priorytet
wynika z tego, co najbardziej przeszkodzi ludziom grającym w alphę. Terminów nie ma; rzeczy z „najpierw próba” mogą
się okazać niemożliwe albo droższe, niż wyglądają. Stan na **2026-12-09**. Historia: [plan-v2.md](plan-v2.md)
(etapy N1–N12 i próby techniczne), pierwszy plan platformy: [roadmap.md](roadmap.md) (M0–M15).

## Stan teraz

**Wydane: 0.20.0-alpha** (2026-12-09, protokół 18): serwer dedykowany bez gry (Windows i Linux), launcher
z automatycznymi podpisanymi aktualizacjami (HTTPS, zapasowo HTTP), konta, postacie z kreatorem jak w singlu, HUD,
potrzeby, temperatura i pory roku, ekwipunek ze slotami, plecak na plecach, rzemiosło, zbieranie i ścinanie,
budowanie z domownikami i zamykaniem, meble (bez wieszanych na ścianach), rolnictwo, drzwi u wszystkich, kłody na
barku, mieszkańcy prowadzeni przez serwer, walka bronią białą z pancerzami, ubrania gry i z Blendera na postaci,
umiejętności, ekonomia, frakcje, prace, administracja, mapy z edytora (`rp_mapa`), publiczna lista serwerów (serwer
jest na niej domyślnie), raporty awarii, MariaDB także na Linuksie, Lua i RmlUi dla twórców
([spis funkcji](lua-reference.md)).

Na VPS (2026-12-09): serwer alpha 0.20.0 (od commita 3ea04c1: budowanie z kłodą na barku) na UDP 7778, lista `mdmp-list` na UDP 7782 (serwer alpha na niej jest),
kanał aktualizacji na `https://31.220.91.214/` i `http://31.220.91.214:7780/mdmp/` (wydanie 1796774170); poprzedni
program w `/opt/mdmp-server.prev-0.20.0` (starszy: `.prev-0.19.0`), kopia baz przed ostatnim wgraniem
`mdmp-20261209-013827.tar.gz`.

**Sprawdzone przy wydaniu:** 23 testy; w grze z paczek jak nowy gracz: konto, postać, plecak (+20 kg), dom, miejsce
i tablica z `rp_mapa`, domownicy z drugą postacią (bot): zaproszenie, zamknięcie, usunięcie; launcher 0.20.0 ze
starszym numerem sam się zaktualizował i uruchomił ponownie. **Niesprawdzone:** dwie prawdziwe gry przez internet,
model plecaka na plecach widziany z zewnątrz.

**Nie ma (w 0.20.0):** łuku i walki pięściami, sadów, zwierząt, zadań, kupców z gry, mebli na ścianach, spania w łóżku
i siadania na meblach, własnego terenu map w zwykłym kliencie.

**Po 0.20.0, jeszcze niewydane (protokół 19, wymaga nowego klienta):** czynności widziane przez innych (etap C):
praca rękami, zamach narzędziem, animacje warsztatów, `/siad`, `/gest`, `/czynnosc` dla administracji
([opis](gamemode.md#activities-seen-by-others)). Zwierzyna (pierwsza część H): sarny, jelenie, dziki
i zające prowadzone przez serwer po terenie mapy, ucieczka, szarża dzika, polowanie bronią, oprawianie nożem
([opis](gamemode.md#animals-and-hunting)).

## Zrobione z poprzedniej wersji tej roadmapy

| # | Punkt | Wynik |
|---|---|---|
| P0-2 | zgłaszanie błędów | przycisk „Zbierz logi” w launcherze; **kanału na zgłoszenia nadal brak** (etap B) |
| P0-3 | kopie bazy | codziennie na VPS (`mdmp-backup.timer`); **kopii poza VPS brak** (etap B) |
| P0-5 | stabilność serwera | restart w usłudze, raport awarii, próba obciążenia na VPS (200 graczy w tłumie to granica tego VPS); długie przebiegi pętli to przestoje maszyny wirtualnej VPS, nie kod ([pomiar](capacity.md#measurement-on-a-vps-2026-12-08)); płynniej będzie tylko na dedykowanych rdzeniach |
| P0-6 | drzwi u wszystkich | 0.17.0 |
| P0-7 | nowe wersje gry | procedura w [game-versions.md](game-versions.md) |
| P1-9 | warsztaty z budynków | po 0.15.1 |
| P1-10 | rolnictwo | 0.16.0 (bez sadów) |
| P1-12 | uprawnienia do budynków | domownicy, zamykanie; ulepszeń i napraw nie ma, bo budynki się nie zużywają |
| P1-14 | lista serwerów | gotowa; włączenie przy 0.20.0 |
| P2-15 | walka | broń biała i pancerze (0.19.0); łuk i pięści w etapie F |
| P2-19 | HTTPS kanału | gotowe; port 443 czeka na panel dostawcy |
| P2-20 | MariaDB na Linuksie | gotowe; serwer alpha nadal na SQLite |

**Doszło poza roadmapą:** mapy własne (edytor, `rp_mapa`, udana próba własnego terenu z kolizją), modele z Blendera
(ubrania, zbroje, plecak; [clothes.md](clothes.md)), mieszkańcy chodzący po siatce terenu z wyszukiwaniem drogi A*
([plan-v2.md](plan-v2.md#npc-prowadzone-przez-serwer-n12-pierwszy-krok)), siatki terenu Valley i Oxbow w paczkach
serwera.

## Etap A: wydanie 0.20.0 (zakończony 2026-12-09)

Wszystkie kroki zrobione; **W** to kroki właściciela projektu.

| Krok | Co | Kto |
|---|---|---|
| 1 | ~~otworzyć w panelu dostawcy VPS: TCP 443, UDP 7782, UDP 7783~~ zrobione 2026-12-08, wszystkie trzy sprawdzone | **W** |
| 2 | ~~zdecydować o domyślnym `public`~~ 2026-12-09: domyślnie `public 1`, serwer na 127.0.0.1 się nie zgłasza | **W** |
| 3 | ~~paczka i próba w grze~~ zrobione 2026-12-09 (poprawione po drodze okno placu budowy) | ja |
| 4 | ~~zgoda, serwer na VPS i usługa `mdmp-list`~~ zrobione 2026-12-09 | **W**, ja |
| 5 | ~~kanał HTTPS jako pierwszy adres, publikacja, `check`~~ zrobione 2026-12-09, oba adresy podają wydanie | ja |
| 6 | ~~próba botami przez internet, wyjaśnienie długich przebiegów (P0-5)~~ zrobione 2026-12-08: przestoje VPS | ja |

## Etapy dalej

Kolejność wynika z zależności. Etapy C i D zaczynają się od prób technicznych i od ich wyniku zależy reszta.

**Kolejność ustalona 2026-12-09 (W):** najpierw C (animacje czynności u innych), potem zwierzyna (pierwsza część H),
potem I (walka w czterech kierunkach) i J (walka i strzelanie z konia). B idzie równolegle, gdy będą testerzy.

| Etap | Zakres | Zależy od | Ryzyko |
|---|---|---|---|
| **B. Stabilność z ludźmi** | dwie i więcej prawdziwych gier przez internet; kanał zgłoszeń; kopie bazy poza VPS; czysty komputer, SmartScreen, certyfikat podpisywania kodu | A, testerzy | wymaga ludzi i pieniędzy (certyfikat) |
| **C. Świat żyje** | ~~animacje czynności u innych (ścinanie, budowanie, praca); siadanie na ziemi; gesty~~ zrobione 2026-12-10; zostało: spanie w łóżku i siadanie na meblach (animacje `sleep` i `sit` już są), meble na ścianach | — | niskie dla łóżek, wysokie dla ścian |
| **D. Mapy własne w grze** | klient map w zwykłej wersji: pobranie terenu z zasobu, ukrycie świata gry, usunięcie kolizji roślinności, własne modele `.glb` w świecie, siatka terenu z eksportu edytora; nowy protokół | próba z 2026-12-08 | średnie: obrazu jeszcze nie sprawdzono |
| **E. Pozostałe mapy** | Oxbow: katalog zbierania, miejsca gamemode'u, chronione miejsca; Backwood, jeśli będzie DLC | — | niskie dla Oxbow |
| **F. Pełniejsza rozgrywka** | kupcy, zadania, podatki, wieś i dynastia (Lua na danych gry); łuk i pięści; konie i wozy; drzewka umiejętności | C przy łuku i koniach | kupcy i zadania niskie, reszta wysokie |
| **G. Mocniejsza kontrola ruchu** | przechodzenie przez ściany: najpierw budynki graczy, potem siatka terenu | D (siatki) | średnie |
| **H. Zwierzęta i NPC** | sztuczna inteligencja NPC i zwierząt na serwerze (na siatce terenu), polowanie, łowienie; ~~zwierzyna (sarny, jelenie, dziki, zające: chodzenie, ucieczka, polowanie, mięso i skóry)~~ zrobione 2026-12-10; zostało: łosie, żubry, niedźwiedzie, stada, łowienie ryb, rozmowy z NPC | pierwszy krok NPC (jest) | **największe** |
| **I. Walka w czterech kierunkach** | ~~cios i blok z góry, z dołu, z lewej i z prawej (kierunek z ruchu myszy), blok tylko po stronie ciosu, zamach widoczny dla innych, zwód, przerwanie ciosu trafieniem; serwer rozstrzyga~~ zrobione 2026-12-10 (protokół 20, [plan-v2](plan-v2.md#walka-w-czterech-kierunkach-etap-i)); zostało: własny widok w pierwszej osobie do sprawdzenia, wskaźnik kierunku na ekranie, kontra | C (animacje u innych) | średnie: pierwsza osoba niesprawdzona |
| **J. Walka z konia** | ~~koń gracza (dosiadanie, ruch na serwerze), cios z konia z prędkością, łuk z konia i z ziemi (pociski na serwerze)~~ zrobione 2026-12-10 (protokół 21, [plan-v2](plan-v2.md#walka-z-konia-i-łuk-etap-j)); zostało: animacje łuku z gry, własny widok jeźdźca z kamerą w siodle, prędkość gracza na koniu, trafienie strzałą w grze, cios z konia jako cios jeźdźca | I, łuk z F | wysokie: własny widok jeźdźca i animacje |
| **J2. Jazda z gry** | koń i jazda z gry zamiast konia serwera (prośba 2026-12-11): serwer mówi `Ride`, klient robi konia z gry (`SpawnHusbandryAnimal`), dosiada go torem wtyczki (`BeginMountingActor`), daje koniowi jeźdźca (`PlayerReference`) i kamerę, oddaje kontroler jeźdźcowi i jedzie z klawiatury (protokół 22, `client/game/riding.cpp`); do tego miecz i łuk w siodle (nasze Swing/Arm) i naciąg łuku samymi rękami. Badania i przepis w [plan-v2](plan-v2.md#jazda-z-gry-badania-2026-12-11-i-12) Dopisane 2026-12-12: po zsiadzie klient włącza z powrotem ruch i kamerę (wcześniej postać stała, a P nie działał), własne ręce z mieczem na koniu i wskaźnik kierunku ciosu; do sprawdzenia: rzeczywisty przebieg ciosów z konia w otwartym terenie, wygląd u innych graczy. | J | wysokie: miecz i łuk w siodle jeszcze niesprawdzone w grze |

### Szczegóły etapów

**B. Stabilność z ludźmi**
- 2–5 testerów na serwerze alpha: wejście, widoczność, ruch przy opóźnieniach, handel, budowanie na oczach innych,
  walka, drzwi, domownicy. Wynik zapisać tutaj.
- Kanał zgłoszeń: gdzie gracz wysyła paczkę z „Zbierz logi” (np. Discord albo formularz); decyzja **W**.
- Kopie poza VPS: `mdmp-backup` kopiuje na inny serwer albo dysk (np. `rsync` po SSH); decyzja **W**, dokąd.
- Antywirusy: czysty Windows, SmartScreen; certyfikat podpisywania kodu kosztuje, decyzja **W**.

**C. Świat żyje** (czynności zrobione 2026-12-10, wynik w [plan-v2.md](plan-v2.md#czynności-widziane-przez-innych-etap-c))
- Zrobione: `PlayerLook.activity` (klucz z listy klienta), sekwencja z montażu gry grana na postaci innego gracza
  (`PlayAnimation`), montaż z kilku części gra wejście, potem ostatnią część w kółko (sen). Własna postać tych animacji
  nie pokazuje.
- Zostało: łóżko (`sleep` przy łóżku, ewentualnie przeskok czasu), ławy i stołki (`sit`); meble na ścianach: gra
  odrzuca je jako przeszkodę (opis w [plan-v2.md](plan-v2.md#meble-próba-techniczna)).

**D. Mapy własne w grze** (plan w [plan-v2.md](plan-v2.md#własny-teren-mapy-zamiast-terenu-gry-próba-techniczna-2026-12-08))
- Kolizję krajobrazu gry da się zdjąć tylko na całą sesję; trzeba chować budynki, rzeczy do podniesienia, miejsca
  pojawiania się zwierząt i usuwać kolizję roślinności i kamieni.
- Do sprawdzenia: wygląd terenu z teksturą, niebo, mgła, odległe LOD-y. Potrzebna zgoda na zrzuty ekranu w próbie.

**H. Zwierzęta i NPC** (zwierzyna zrobiona 2026-12-10, wynik w [plan-v2.md](plan-v2.md#zwierzyna-pierwsza-część-etapu-h))
- Zrobione: `PlayerLook.creature` i `setNpcCreature` (klient rysuje siatkę i chód zwierzęcia z gry), trafienia
  w zwierzęta w `Server::Swing`, zasób `rp_hunting` (pasienie, chodzenie, ucieczka, szarża dzika, śmierć, oprawianie,
  nowe zwierzęta w miejsce ubitych). Bez terenu mapy zwierząt nie ma.
- Zostało: łosie, żubry i niedźwiedzie (klasy gry są, brak wpisów w `shared/creatures.h`), stada za przewodnikiem,
  omijanie się, łowienie ryb, łuk (etap J), rozmowy z NPC.

## Informacje do dalszego rozwoju

### Zasady

1. O wszystkim, co się liczy, decyduje serwer; wyjątki (jak teren przy stawianiu budynku) są zapisane i uzgodnione.
2. **Wszystko ma działać od razu po rozpakowaniu**: bez ręcznych kroków i komend administratora; test sprawdza
   nowe funkcje z prawdziwymi danymi gry.
3. Przy niepewnych rzeczach najpierw próba techniczna z odpowiedzią „da się / nie da się”, zapisana w
   [plan-v2.md](plan-v2.md).
4. Wszystkie zasady gry są w gamemodzie Lua (`server/resources/rp_*`), rdzeń C++ daje mechanizmy.
5. Każde wydanie: testy, próba w grze, podpisana aktualizacja; zapisy gry dla jednego gracza zawsze bez zmian.
6. Opisy uczciwe: co sprawdzone automatycznie, co w grze, co niesprawdzone.

### Gdzie co jest

| Folder | Co |
|---|---|
| `server/` | serwer: sieć, ruch, konta (`core/`), bazy (`db/`: SQLite, MariaDB), Lua (`scripting/`), lista serwerów (`list_*`), `linux/` (usługi systemd) |
| `server/resources/` | gamemode `rp` i jego zasoby `rp_*` (każdy: `meta.xml`, `main.lua`, `ui/`), przykład `welcome` |
| `client/` | DLL w grze: `core/` (połączenie), `game/` (wywołania gry, awatary, ubrania, badania), `ui/` (RmlUi w DX12), `dll/` |
| `launcher/` | launcher z oknem, aktualizacje (`update.*`), zbieranie logów (`report.*`) |
| `shared/` | protokół (`protocol.h`), DTLS (`secure_transport.*`), lista serwerów, ENet |
| `tools/` | budowa i paczki, edytor map, eksport danych gry, próby obciążenia, fuzzing, kanał HTTPS (`feed/`) |
| `tests/` | testy (`test_*.cpp`, harness gamemode'u `rp_harness.h`) |
| `sdk/` | definicje dla edytora twórców (LuaLS) |
| `gamedata/` | eksport danych gry: **poza repozytorium**, nie commitować |

Dokumenty: dla graczy [players.md](players.md); dla twórców serwerów [creators.md](creators.md), [lua.md](lua.md),
[lua-reference.md](lua-reference.md), [ui.md](ui.md), [gamemode.md](gamemode.md), [mapy.md](mapy.md),
[clothes.md](clothes.md), [database.md](database.md), [linux.md](linux.md); techniczne [protocol.md](protocol.md),
[security.md](security.md), [capacity.md](capacity.md), [game-versions.md](game-versions.md); dla wydawcy
[releasing.md](releasing.md).

### Budowa i testy

| Co | Polecenie |
|---|---|
| budowa, testy, paczki | `tools\build.bat`, potem `tools\package.bat` (paczki w `release\`) |
| wszystkie testy (ok. 10 min) | `cd build`, `ctest` |
| część gamemode'u | `build\test_rp.exe furniture` (nazwa części jako argument) |
| testy na MariaDB | `tools\test_mariadb.bat` ([opis](database.md#tests-on-mariadb)) |
| serwer dla Linuksa | `tools\build_linux.bat` (Zig; testy Linux: tylko `test_database`) |
| obciążenie | `python tools\load_run.py --players 50 100 --seconds 60` ([capacity.md](capacity.md)) |
| fuzzing | `tools\fuzz.bat` |
| próba w grze | tylko przez `dist\client\mdmp_launcher.exe --server 127.0.0.1:PORT --name Test`, przed próbą kopia zapisów |

Pilnujące testy: `coverage` (każda funkcja Lua platformy jest używana przez `rp_*` albo ma powód na liście),
`lua_reference` (spis funkcji zgodny z kodem), pusty gamemode nic nie daje.

### Wydanie i VPS

Opis w [releasing.md](releasing.md). VPS (Ubuntu 26.04, 4 rdzenie, 8 GB): serwer alpha `mdmp-server` (UDP 7778),
kanał aktualizacji (TCP 7780 `/mdmp/` i HTTPS 443 `mdmp-feed`), lista serwerów `mdmp-list` (UDP 7782, po 0.20.0),
kopie `mdmp-backup.timer`. Na tym samym VPS działają inne projekty (G3MP na 7777, 7780, 7781, 80; G1R:MP na 7790,
7791): ich nie ruszamy. **Zapora jest w panelu dostawcy**, nie na VPS: nowy port otwiera właściciel projektu.
Klucz podpisywania wydań zostaje tylko na komputerze wydawcy.

### Ograniczenia techniczne

- Gra to Unreal Engine 4 z podpisanymi plikami `.pak`: nowych poziomów i zasobów do gry dodać się nie da; własne
  modele i teren klient tworzy w trakcie gry (`ProceduralMeshComponent`, siatka szkieletowa z GLB).
- Klient obsługuje tylko znane wersje gry (suma pliku): aktualizacja gry w Steam wymaga wydania
  ([game-versions.md](game-versions.md)).
- Mbed TLS jest zbudowany bez wątków: całe DTLS i ENet w jednym wątku.
- Serwer nie ma gry: nie zna geometrii świata poza siatkami terenu (`gamedata`, Valley i Oxbow; Backwood wymaga DLC).
- Certyfikat HTTPS kanału jest na adres IP i żyje ok. 6 dni (odnawia się sam; zapasowe HTTP zostaje).
- Postacie kobiece mają szkielet mężczyzny (animacje męskie); ciosu ze szkieletem mieszkanki nie ma.

### Co wymaga zgody właściciela projektu

Każde wydanie i publikacja (VPS, kanał aktualizacji), zmiany w panelu dostawcy, pobieranie bibliotek i narzędzi,
zmiany ustawień gry, zrzuty ekranu w próbach, wydatki (certyfikat podpisywania kodu, DLC).
