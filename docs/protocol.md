# Protokół (wersja 5)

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
w `Snapshot` niosą **czas pomiaru według zegara nadawcy**. Serwer go nie zmienia i wysyła migawki 30 razy na sekundę
(`tick_rate`).

Odtwarzanie ([`interpolation.h`](../client/core/interpolation.h)):

- gracz jest rysowany na osi czasu **nadawcy**, trochę w przeszłości, więc nierówne przychodzenie pakietów nie zmienia tempa;
- powtórzony lub starszy stan jest pomijany (jest tylko znakiem życia);
- różnicę zegarów wyznacza najszybszy z ostatnich pakietów, a zapas to 95. percentyl przerw między stanami i wahań sieci
  plus 12 ms (od 60 do 300 ms);
- zapas zmienia się powoli (odtwarzanie najwyżej o 4% szybsze lub wolniejsze);
- gdy brakuje danych, ruch jest przedłużany najwyżej o 100 ms, potem postać stoi.

Pomiar w grze (`python -I tools\measure_motion.py`, bot z `--follow 1`, gracz stoi nieruchomo).

Flagi stanu: `0x80` gracz nie ma teraz postaci w świecie (menu, ładowanie; inni przestają go widzieć), `0x01` postać
jest przyczepiona do wierzchowca lub innego nośnika.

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

Nie ma: weryfikacji ruchu (serwer wierzy w pozycję od klienta, który jest w świecie; M8).
