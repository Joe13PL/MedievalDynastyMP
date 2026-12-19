# Protokół (wersja 22)

Jedna paczka ENet = jedna wiadomość: `u8` typ i treść, little-endian. Definicje: [`shared/protocol.h`](../shared/protocol.h).
Pod ENet wszystko idzie w DTLS 1.2 ([bezpieczeństwo](security.md)); największy datagram ENet ma 1200 bajtów.

| Kanał | Rodzaj | Zawartość |
|---|---|---|
| 0 | niezawodny, w kolejności | wejście, zasady, lista plików, komendy i zdarzenia UI |
| 1 | zawodny, bez kolejności | ruch gracza i migawki pozostałych |
| 2 | niezawodny, w kolejności | dane plików, żeby pobieranie nie wstrzymywało zdarzeń |

## Wejście

O tym, czy, kiedy i gdzie gracz wchodzi do świata, decyduje gamemode. Serwer bez działającego gamemode'u nikogo nie
wpuszcza, a gdy gamemode zostanie zatrzymany (restart to nie zatrzymanie), wyrzuca wszystkich.

| Krok | Wiadomość | Uwagi |
|---|---|---|
| 1 | klient: `Hello` (magia, wersja protokołu, nick, wersja klienta, SHA-256 pliku gry albo pusty tekst) | 10 s na wysłanie |
| 2 | serwer: `Reject` albo `Welcome` (identyfikator, limit graczy, nazwa serwera) | po sprawdzeniu nicku i banów skrypty mogą odmówić (`onPlayerConnect`) |
| 3 | serwer: `Policy` (numer, **włączone** funkcje gry), klient: `PolicyAck` (numer, funkcje, których nie umie przełączyć) | przy wejściu i po każdej zmianie |
| 4 | serwer: `Manifest`, klient: pliki, `AssetsReady` | skryptom: `onPlayerReady` |
| 5 | okna gamemode'u (`UiShow`), np. logowanie, jeszcze w menu głównym gry | |
| 6 | serwer: `EnterWorld` (numer wejścia, mapa z listy, opcjonalnie miejsce i kierunek) | `spawnPlayer` w Lua |
| 7 | klient: `Spawned` (numer wejścia), gdy postać jest w świecie we wskazanym miejscu | skryptom: `onPlayerSpawn` |

`EnterWorld` i komendy UI klient oddaje programowi dopiero, gdy ma pliki. Mapa to tylko nazwa z listy
(`valley`, `oxbow`, `backwood`); numer, pod którym zna ją gra, ma klient. `Policy` wymienia funkcje z listy w
[`shared/protocol.h`](../shared/protocol.h) ([opis](lua.md#funkcje-gry)); wszystko, czego tam nie ma, jest w grze
zablokowane na stałe. Klient, który nie umie przełączyć włączonej funkcji, sam nie wchodzi do świata, a po jego
`PolicyAck` serwer go wyrzuca. Potwierdzenie od klienta **nie jest dowodem** (klient oszusta napisze, co zechce).

`Query` zwraca `Info` bez wchodzenia na serwer (launcher).

## Ruch

Każdy `Move` niesie **numer wejścia**, do którego należy. Pozycja w świecie liczy się tylko od gracza, który potwierdził
(`Spawned`) **ostatnie** `EnterWorld`; wcześniejsze i spóźnione stany serwer pomija, więc po `spawnPlayer` stare pakiety
niczego nie cofną. Dopóki gracz nie jest w świecie, inni go nie widzą i on nie dostaje ich pozycji. Inną mapę klient
w grze wczytuje przez menu główne (to nie jest wyjście z serwera).

Klient wysyła stan najwyżej co 30 ms (około 30 razy na sekundę, w grze: co którąś klatkę). `Move` i każdy wpis
w `Snapshot` niosą **czas pomiaru według zegara nadawcy**; serwer pilnuje tylko, żeby nie wyprzedzał jego zegara o
więcej niż 2 s i nie cofał się. Migawki wysyła 30 razy na sekundę (`tick_rate`).

### Sprawdzanie ruchu

Serwer przyjmuje tylko ruch, na który pozwalają limity gracza ([`movement.h`](../server/core/movement.h)): poziomo
`speed`, w górę `rise`, w dół `fall` (jednostki gry, cm/s; domyślnie 800, 1000, 6000). Liczy się **wyłącznie zegar
serwera**: od ostatniego przyjętego miejsca postać mogła przejść tyle, ile pozwala limit w tym czasie.

- Odłożyć można najwyżej sekundę ruchu, a po ciszy (nic nie przychodziło) sekundę i tyle, ile trwała cisza, najwyżej
  5 s; ten dodatek działa przez 750 ms, czyli tyle, ile potrzeba na dostarczenie zaległych pakietów. Dlatego lag nie
  powoduje korekty, a średnia prędkość i tak nie przekroczy limitu, jakkolwiek klient dobiera chwile wysłania.
- Luz 60 cm (np. na schodek) jest dawany raz: wchodzi w dług, który trzeba odrobić.
- Po `spawnPlayer` z miejscem pierwsza pozycja musi być przy nim (300 cm i sekunda drogi); bez miejsca pierwsza
  pozycja jest przyjmowana, jaka jest. Ruch po wyjściu do menu liczy się od ostatniego miejsca w świecie.
- **Ruch poza limitem** nie jest przyjmowany: inni go nie widzą. Serwer wysyła `Correct` (nowy numer, ostatnie
  przyjęte miejsce i kierunek), klient stawia tam postać i dalej wysyła ruch z tym numerem. Stare pakiety przepadają.
  Kolejna korekta najwcześniej po 500 ms, dopóki klient na poprzednią nie odpowiedział. Korekta **niczego nie
  daruje**: dalej liczy się od tego samego miejsca.
- Klient, który przez 10 s nie wykona korekty, jest zgłaszany gamemode'owi (`ignored`), a korekta idzie ponownie.
- O tym, co dalej, decyduje Lua ([`onPlayerMoveViolation`](lua.md#sprawdzanie-ruchu)): może ruch przepuścić albo
  gracza usunąć. `movement_check log` w `server.cfg` tylko zapisuje, `off` nie sprawdza.
- W `Snapshot` prędkość podana przez klienta jest przycinana do limitów.

**Czego to nie wykryje:** przechodzenia przez ściany i latania mieszczącego się w limitach (serwer nie zna geometrii
świata), ani szybkiego ruchu na raz w granicach odłożonego zapasu (np. skok o ok. 8 m po staniu w miejscu). Klawisz
„jestem na wierzchowcu” (flaga `0x01`) nie zmienia limitów.

Odtwarzanie ([`interpolation.h`](../client/core/interpolation.h)):

- gracz jest rysowany na osi czasu **nadawcy**, trochę w przeszłości, więc nierówne przychodzenie pakietów nie zmienia tempa;
- powtórzony lub starszy stan jest pomijany (jest tylko znakiem życia);
- różnicę zegarów wyznacza najszybszy z ostatnich pakietów, a zapas to 95. percentyl przerw między stanami i wahań sieci
  plus 12 ms (od 60 do 300 ms);
- zapas zmienia się powoli (odtwarzanie najwyżej o 4% szybsze lub wolniejsze);
- gdy brakuje danych, ruch jest przedłużany najwyżej o 100 ms, potem postać stoi.

Pomiar w grze (`python -I tools\measure_motion.py`, bot z `--follow 1`, gracz stoi nieruchomo; bot chodzi wokół
gracza, więc serwer na próbę ma `movement_check off`).

Flagi stanu: `0x80` gracz nie ma teraz postaci w świecie (menu, ładowanie; inni przestają go widzieć), `0x01` postać
jest przyczepiona do wierzchowca lub innego nośnika.

## Życie

`Life` (serwer) mówi, czy postać żyje. Serwer wysyła „nie żyje” po `killPlayer`, a „żyje” przed `EnterWorld`, które
ją przywraca. Od śmierci do następnego `spawnPlayer` serwer **nie słucha ruchu** tego gracza i nie pokazuje go innym.
Klient kładzie postać (bezwładny upadek z gry), trzyma ją tak i ignoruje jej chodzenie, a po „żyje” stawia ją na nogi.
Statystyk (zdrowie, głód ...) serwer klientowi nie wysyła: pokazują je okna gamemode'u. Klient nie ma wiadomości,
którą mógłby je zmienić.

## Własna postać

| Wiadomość | Treść | Uwagi |
|---|---|---|
| serwer: `Frozen` | włączone, macha (`u8`; macha tylko, gdy włączone) | `setPlayerFrozen`: postać stoi (nie chodzi i nie skacze, rozgląda się), a z „macha” uderza przy tym narzędziem z ręki, ciosem z gry; po każdej zmianie |
| serwer: `Carry` | wiersz z tabeli przedmiotów gry (do 64 bajtów; pusty: nic) i ilość (`u8`, 1) | `setPlayerCarry`: co własna postać niesie na barku (kłody); po każdej zmianie |
| serwer: `Hand` | wiersz z tabeli przedmiotów gry (do 64 bajtów; pusty: nic) | `setPlayerHeldItem`: co własna postać ma wyjąć do ręki; po każdej zmianie |
| serwer: `Wear` | liczba (`u8`, 0–4) i tyle ścieżek plików `.glb` z listy plików (`zasób/plik.glb`), potem ubrania z gry (`u8` czy są, `u8` liczba, 0–6, i tyle nazw wierszy) | `setPlayerClothing` i `setPlayerOutfit`: co własna postać nosi na ciele; po każdej zmianie |

Obie są poleceniami dla gry klienta, nie dowodem: zamrożenie nie zastępuje sprawdzania po stronie serwera, a przedmiot
w ręce nie istnieje w żadnym pojemniku.

## Walka

| Wiadomość | Treść | Uwagi |
|---|---|---|
| serwer: `Armed` | uzbrojony (`u8`: 0 nie, 1 broń biała, 2 łuk, 3 łuk bez strzał – nie da się go naciągnąć), najkrótszy odstęp między ciosami (`u16`, ms, 200–10 000; 0, gdy nie), najkrótszy zamach (`u16`, ms, 0–3000) | `setPlayerWeapon`: lewy przycisk myszy bierze zamach i zadaje cios, prawy podnosi broń do bloku (łuk: lewy napina i puszcza strzałę, bloku nie ma); po każdej zmianie |
| klient: `Swing` | faza (`u8`: 0 zamach, 1 cios, 2 zwód), kierunek (`u8`: 0 z prawej, 1 z lewej, 2 z góry, 3 pchnięcie), wysokość celowania (`i16`, dziesiąte części stopnia, w górę dodatnie, do ±900), kierunek celowania (`i16`, dziesiąte części stopnia, ±1800; 32767: tam, gdzie patrzy postać), skąd leci strzała (3 × `i16`, cm od środka postaci; pierwsza 32767: nie podano) | serwer nie bierze od klienta celu; cios idzie nie wcześniej niż po najkrótszym zamachu; wysokość, kierunek i początek służą tylko łukowi (zwolnienie fazy 1 wypuszcza strzałę); początek liczy się tylko blisko postaci (do 2 m w bok, od 1 m niżej do 2,5 m wyżej), inaczej strzała leci sprzed twarzy |
| klient: `Guard` | podniesiona (`u8`, 0–1), strona (`u8`, jak kierunek, tak jak widzi to broniący się) | trzyma broń do bloku po tej stronie albo ją opuścił; blok w trakcie zamachu przerywa zamach |
| serwer: `PlayerSwing` | numer gracza (`u16`), faza (`u8`: 0 zamach, 1 cios, 2 zamach przerwany), kierunek (`u8`) | jego postać gra zamach, cios albo opuszcza broń (trzecia osoba) |
| serwer: `PlayerGuard` | numer gracza (`u16`), podniesiona (`u8`), strona (`u8`) | jego postać trzyma blok albo go opuszcza |
| serwer: `Arrow` | numer strzały (`u32`), strzelec (`u16`, numer gracza), początek (3 × `f32`), prędkość (3 × `f32`, cm/s) | strzała wyleciała; klient rysuje ją na krzywej serwera (prędkość, grawitacja `kArrowGravity` = 980 cm/s²) |
| serwer: `ArrowEnd` | numer strzały (`u32`), jak (`u8`: 0 zgubiona, 1 wbita, 2 trafiła), miejsce (3 × `f32`) | koniec lotu; wbita zostaje 10 s |
| serwer: `Ride` | siedzi (`u8`, 0–1) | `mountPlayer` / `dismountPlayer`: postać siedzi na koniu (1) albo już nie (0); klient robi wtedy konia z gry i dosiada go jego własnym torem, albo zsiada i konia zabiera |
| klient: `Ride` | tylko 0 (`u8`) | postać zsiadła (klawisz zsiadania z gry albo konia nie udało się zrobić); serwer zdejmuje jeźdźca (`dismountPlayer`) i odpowiada `Ride` 0 |
| serwer: `Terrain` | flagi (`u8`: 1 schowaj świat gry), liczba kawałków (`u16`, do 2048), tyle razy: ścieżka `.glb` (tekst) i flagi kawałka (`u8`: 1 z kolizją) | `setMapTerrain`: własny teren mapy z plików serwera (od protokołu 24). Przychodzi przed wejściem do świata; klient stawia kawałki, chowa świat gry, a dopiero potem wpuszcza postać. Pusta lista: z powrotem dolina gry (świat już schowany wraca dopiero przy ponownym wejściu do gry) |
| serwer: `Hurt` | zablokowany (`u8`), ile (`f32`, 0–1 000 000) | `showPlayerHurt`: własna postać pokazuje trafienie (drgnięcie z gry albo cios przyjęty na broń); tylko obraz |

Łuk (`setPlayerWeapon { ranged, draw }`): zamach napina łuk, puszczenie wypuszcza strzałę, jeśli napięcie trwało
co najmniej `windup`; moc to napięcie / `draw` (0,15–1), prędkość strzały to `ranged` × moc (cm/s). Zasób może wstrzymać
strzał (`onPlayerShoot`, np. brak strzał w kołczanie). Strzałę lecącą po paraboli (grawitacja, początek tuż przed twarzą
strzelca, w kierunku jego spojrzenia i wysokości celowania z `Swing`) liczy serwer co krok, aż trafi gracza, zwierzę,
teren albo przeleci 7 s / 120 m; trafienie idzie do `onPlayerSwing` (`ranged`, `power`, `speed`). Blok po stronie
strzału wstrzymuje strzałę. Jeździec: `look.mount` (`PlayerLook`, klucz zwierzęcia) mówi, że gracz siedzi na figurze
serwera (`mountPlayer`), która kopiuje jego ruch. Sam jeździec dostaje `Ride`: jego klient jedzie koniem z gry
(przypięty do niego, więc pozycja, którą wysyła, jest pozycją konia), a figura serwera dla niego nie jest rysowana.

Kogo cios sięga, liczy **serwer**. Zamach (`Swing` w fazie 0) przyjmuje, gdy: postać jest w świecie i żyje, ma przyjęte
położenie, jej ruch nie jest korygowany, ma broń, nie trzyma bloku, żaden zasób jej nie trzyma w miejscu, nie trwa inny
zamach ani cios, a od poprzedniego ciosu minęło co najmniej 85% odstępu broni (najwyżej 10 wiadomości `Swing` na sekundę
w zapasie 20). Cios (faza 1) idzie w chwili puszczenia przycisku, ale nie wcześniej niż po najkrótszym zamachu broni,
i dochodzi `strike` ms później: dopiero wtedy serwer liczy, kogo sięga. Zwód (faza 2) albo blok przerywa zamach,
a skrypt może przerwać zamach i lecący cios (`stopPlayerSwing`). Atakujący stoi tam, gdzie serwer go ostatnio przyjął,
i patrzy w tamtą stronę. Trafiony jest każdy żywy gracz w świecie i tym samym wymiarze, którego środek był w zasięgu
broni + 35 cm (pół ciała) + 15 cm zapasu, w łuku broni (poszerzonym o szerokość ciała i 10° z każdej strony) i najwyżej
160 cm wyżej lub niżej, **tam, gdzie atakujący go widział**: serwer pamięta położenia z ostatniej sekundy i patrzy wstecz
o opóźnienie atakującego + 300 ms (tyle klient rysuje innych z tyłu), najwyżej 600 ms. Kto teraz stoi dalej niż zasięg
+ 3 m, nie jest trafiony nigdy. Blok liczy się, gdy trafiony trzyma broń podniesioną **po stronie ciosu** (blok po lewej na cios z prawej, po prawej
na cios z lewej, w górze na cios z góry, w dole na pchnięcie) i stoi przodem do atakującego (do 70° w bok). Najbliżsi trafieni, tylu, ile pozwala broń, idą do zasobu, który dał broń (`onPlayerSwing`); co cios
zabiera, decyduje skrypt. Inni gracze w zasięgu widoczności dostają `PlayerSwing` (zamach, cios, przerwanie) i `PlayerGuard`.

## Świat

| Wiadomość | Treść | Uwagi |
|---|---|---|
| serwer: `ObjectAdd` | numer, położenie, zasięg użycia, czy „w ostateczności”, napis, podpowiedź | gdy obiekt wchodzi w zasięg pokazywania; pusta podpowiedź = nie do użycia |
| serwer: `ObjectRemove` | numer | wyszedł z zasięgu, zniknął, zmienił się wymiar, postać umarła albo nie ma jej w świecie |
| klient: `Interact` | numer | prośba o użycie; serwer sprawdza ją [tak](lua.md#świat-obiekty-strefy-wymiary-i-czas) i dopiero wtedy mówi skryptowi |
| serwer: `Clock` | czy czas należy do serwera, sekunda doby, sekundy gry na sekundę; pora roku (`u8`: 0–3 od wiosny, 255 = kalendarz gry), rodzaj dnia (`u8`, 0–15), dzień pory (`u16`) i rok (`u16`) | po zmianie i co 30 s |
| serwer: `ResourceKinds` | warstwy zasobów świata gry: nazwa, podpowiedź, zasięg | po wejściu i po zmianie; zawsze cała lista |
| serwer: `Resources` | `0` od nowa, `1` zabierz, `2` przywróć, `3` zabierz ścięte; do 400 razy (warstwa, x, y) | cała lista zabranych po wejściu (zawsze `0`), potem zmiany |
| klient: `UseResource` | warstwa, x, y, z | prośba o obiekt świata gry; serwer sprawdza ją [tak](lua.md#zasoby-świata-gry) |

Serwer patrzy na obiekty i strefy co 200 ms. Gracz dostaje najwyżej 64 obiekty naraz (najbliższe); raz pokazany
znika dopiero 10% za zasięgiem, żeby nie migał na granicy.

Zabrane obiekty klient przesuwa 10 km pod świat (tak robi też gra; znika obraz i kolizja), a przywrócone stawia z
powrotem. Którego obiektu dotyczy `E`, wybiera sam: patrzy po miejscach obiektów wymienionych warstw, wczytanych
raz do siatki, i bierze ten przed kamerą. Miejsce serwera (obiekt z `ObjectAdd`) ma pierwszeństwo.

Przy `3` klient, który ma to drzewo do 150 m od kamery, najpierw każe grze utworzyć w jego miejscu **padające drzewo**
(to samo, co w singlu), po 9 s je usuwa, a stojące zabiera jak przy `1`. Ciosy machającej postaci nie niszczą drzew
w grze klienta: funkcja, którą narzędzie je uszkadza, jest zablokowana razem z walką.

Klient rysuje znaczniki nad miejscami (własne okno pod oknami serwera, położenie z rzutu kamery gry, o klatkę
spóźnione przy szybkim obracaniu) i sam wybiera, którego miejsca dotyczy `E`: najbliższego w zasięgu. Klawisz `E`
słyszy tylko, gdy coś jest do użycia i żadne okno serwera nie przyjmuje pisania. Czas, porę roku i pogodę klient
ustawia funkcjami zegara gry (`StopTimer`, `SetTimeAndWeather`: sama zmienia też śnieg i liście). `Clock` z porą spoza
zakresu klient odrzuca w całości.

## Budynki i meble

| Wiadomość | Treść | Uwagi |
|---|---|---|
| serwer: `Buildings` | `0` od nowa, `1` nowe lub zmienione, `2` usunięte; do 100 pozycji: numer i (poza usuniętymi) czy to mebel, nazwa z tabeli budynków albo mebli gry, położenie, obrót, maska zbudowanego (mebel: 0) | cała lista po wejściu, potem zmiany; budynki i meble razem do 4000 na serwerze |
| serwer: `Placing` | włączone, flagi (1 mebel, 2 tylko na ziemi, 4 pole), nazwa (pusta przy wyłączeniu) | `setPlayerPlacing`; wyłącza też śmierć, nowe wejście do świata i odmowa serwera |
| klient: `Placed` | potwierdzone, nazwa, x, y, z, obrót, wszerz, wzdłuż | koniec stawiania: duch gry pozwolił postawić albo gracz zrezygnował (same zera). Pole: x, y to róg, obrót 0, rozmiar w kwadratach (po 2–16; serwer bierze róg do najbliższych 50 cm); poza polem rozmiar 0 |

Maska: bit 0 to szkielet (belki na fundamencie), bit `1 + s` to moduł w gnieździe `s` (ściany, dach; do 61). Fundament
stoi od początku. Klient stawia budynek klasą gry z jej wiersza i ukrywa (razem z kolizją i tym, co gra na modułach
zawiesza, np. drzwiami) to, czego maska jeszcze nie ma.

`Placed` serwer przyjmuje tylko na swoją prośbę `Placing` o tę samą nazwę. Potwierdzone sprawdza: postać jest
w świecie, żyje, w wymiarze 0, jej ruch nie jest korygowany, miejsce jest do 30 m w poziomie i 15 m w pionie od niej,
nie za często. Odmowa kończy stawianie jak rezygnacja. **Teren, wodę i przeszkody świata gry ocenia gra klienta**
(serwer nie ma mapy), więc oszust mógłby postawić budynek w powietrzu, skale czy wodzie, ale tylko blisko swojej
postaci. To jedyny wyjątek od zasady, że o wszystkim, co się liczy, decyduje serwer; resztę (technologia, limit, inne
budynki, chronione miejsca, materiały) sprawdza gamemode po stronie serwera.

**Mebel** klient tworzy klasą gry z wiersza tabeli mebli, jako zbudowany, i wywołuje `DisableGhost` (bez tego wygląda
jak biały model). Stawianie mebla to duch mebla gry z dwiema poprawkami na czas ducha: części budynków w pobliżu
blokują kanał śledzenia `Landscape`, po którym gra prowadzi ducha (inaczej zapadałby się pod podłogę), a w duchu
zapisane są zasady z wiersza serwera (bez kosztu materiałów, wymóg terenu według flagi). Wszystko wraca po
zakończeniu.

## Pola

| Wiadomość | Treść | Uwagi |
|---|---|---|
| serwer: `Fields` | `0` od nowa, `1` nowe lub zmienione, `2` usunięte; do 16 pól: numer i (poza usuniętymi) róg x, y, z, wszerz, wzdłuż i po 3 bajty na kwadrat: stan (0–5), nasiono (0–14), etap rośliny (0–127) | cała lista po wejściu, potem zmiany; do 500 pól i 20 000 kwadratów na serwerze |
| serwer: `FieldPrompts` | 6 napisów klawisza `E`, po stanach kwadratu (do 64 bajtów; pusty: nic) | po wejściu i po zmianie |
| klient: `UseField` | numer pola, numer kwadratu (`u16`, od 0) | prośba o pracę na kwadracie |

Kwadrat ma 2 × 2 m, pole leży wzdłuż osi świata: kwadrat `i * wzdłuż + j`, `i` wzdłuż x. Boki pola mają od 2 do 16
kwadratów, a róg leży na siatce 50 cm: polu węższemu niż 2 kwadraty i polu z rogiem poza siatką gra nie daje
kwadratów. Klient stawia polem gry
(`BP_Field`), wpisuje w jej dane kwadratów to, co mówi serwer, i każe grze narysować ziemię i rośliny; którego kwadratu
dotyczy `E`, wybiera sam (tuż przed postacią, inaczej ten pod nią; miejsce serwera ma pierwszeństwo, pole przed
zasobem świata).

`UseField` serwer przyjmuje, gdy: postać żyje, jest w świecie, w wymiarze 0, jej ruch nie jest korygowany, kwadrat
istnieje, jego stan ma napis, środek kwadratu jest do 2,5 m + 1 m w poziomie od przyjętego położenia i do 15 m
w pionie, nie za często (ten sam kwadrat co 0,5 s). Dopiero wtedy pyta skrypt (`onPlayerUseField`), który sprawdza
właściciela, narzędzia, nasiona i porę roku. Wytyczone miejsce (teren, przeszkody) ocenił klient, jak przy budynkach.

## Wygląd innych graczy

| Wiadomość | Treść | Uwagi |
|---|---|---|
| serwer: `PlayerLook` | numer gracza, flagi (ma wygląd, kobieta, twarz z kreatora, martwe zwierzę), 7 numerów części (255 = brak), przy twarzy z kreatora jej wybory, przedmiot w ręce, przedmiot na barku z ilością (`u8`, 0–1), czynność (klucz z [`shared/activities.h`](../shared/activities.h), do 24 bajtów; pusty: nic), zwierzę (klucz z [`shared/creatures.h`](../shared/creatures.h), do 16 bajtów; pusty: człowiek; flaga „martwe” tylko przy zwierzęciu), zwierzę, na którym siedzi (klucz jak wyżej, do 16 bajtów; pusty: pieszo), noszone modele (`u8` liczba, 0–4, i tyle ścieżek `.glb`), ubrania z gry (`u8` czy są, `u8` liczba, 0–6, i tyle nazw wierszy), napis nad głową, jego kolor i zasięg | patrz niżej |

Serwer wysyła ją dopiero temu, komu pokazuje tego gracza w `Snapshot`: gdy zobaczy go pierwszy raz, a potem po każdej
zmianie, dopóki go widzi. Zmiana poza zasięgiem dociera, gdy znów się zobaczą. Gracz, o którego wyglądzie żaden
skrypt nic nie powiedział, nie ma tej wiadomości. Czynność spoza listy klienta odrzuca całą wiadomość. Limity (część do 63, nazwa i napis do 64 bajtów, zasięg do
10000) sprawdzają obie strony; zła wiadomość jest odrzucana w całości. Nazw plików ani funkcji gry w niej nie ma.

Klient rysuje napis w oknie znaczników nad głową postaci, gdy stoi ona w jego zasięgu i kamera widzi to miejsce
(promień gry, pytany co 150 ms). Gdy okno serwera zabiera sterowanie, napisów nie ma.

## Kreator postaci

| Wiadomość | Treść | Uwagi |
|---|---|---|
| serwer: `Creator` | czy podgląd ma być, a jeśli tak: kamera (numer z `kCreatorCameras`), ciało i 30 liczb wyborów (`kCreatorFields`) | `setPlayerCreator`; znika też, gdy zasób, który go pokazał, staje |

Wybory to liczby ze stałymi granicami (wiek 18–100, siły w dziesiątych 0–10, odbicie 0–1, głos do 15, reszta do 63),
sprawdzane przez obie strony. Klient pokazuje je kreatorem samej gry ([opis](lua.md#kreator-postaci)). **To tylko
obraz** na ekranie tego gracza; klient niczego z niego nie odsyła.

## Klawisze

| Wiadomość | Treść | Uwagi |
|---|---|---|
| serwer: `Keys` | wszystkie klawisze, o których serwer chce teraz wiedzieć (`bindKey`) | po każdej zmianie; nazwy z listy w [`shared/protocol.h`](../shared/protocol.h), bez `Esc` i `F10` |
| klient: `Key` | nazwa, wciśnięty czy puszczony | tylko klawisze z ostatniego `Keys` |

Serwer pomija klawisz, o który nie prosił. Skryptom oddaje naciśnięcie tylko wtedy, gdy klawisz nie był już wciśnięty,
a puszczenie tylko po naciśnięciu; limit dotyczy naciśnięć (30 na sekundę, zapas 60), więc żaden klawisz nie zostaje
„wciśnięty” przez limit. Klient nie wysyła powtórzeń przytrzymanego klawisza, a gdy okno gry traci klawiaturę, wysyła
puszczenia. Gdy okno serwera przyjmuje pisanie, wysyła tylko `F1`–`F12`. Jak zawsze: **to, co mówi klient, nie jest
dowodem**.

## Pliki interfejsu

1. `Manifest`: numer wersji i lista (ścieżka wirtualna, SHA-256, rozmiar).
2. Klient porównuje listę z cache i prosi (`FileRequest`) tylko o brakujące treści.
3. Serwer wysyła `FileData` w kawałkach po 16 KB; limit prędkości `download_kbps`, najwyżej 256 KB niepotwierdzonych danych na gracza.
4. Klient sprawdza SHA-256 i wysyła `AssetsReady(wersja)`.
5. Komendy UI, które przyszły wcześniej, klient wstrzymuje do skompletowania plików.

Na dysku gracza plik nazywa się jak jego suma SHA-256, więc serwer nie wybiera tam żadnej ścieżki.
Uszkodzony plik w cache jest pobierany ponownie.

## Bezpieczeństwo: stan

Jest: szyfrowanie i rozpoznawanie serwera po kluczu, limity połączeń ([szczegóły](security.md)), sprawdzanie długości
każdego pola, limit wielkości wiadomości od klienta (64 KB), limity częstości (wiadomości, zdarzenia UI; kto stale
przekracza limit wiadomości, jest rozłączany), 10 s na `Hello`, unikalne nicki.

Ruch sprawdzają limity ([wyżej](#sprawdzanie-ruchu)), nie geometria świata. Pozostałe rzeczy od klienta (np. to,
co umie przełączyć) nie są dowodem.
