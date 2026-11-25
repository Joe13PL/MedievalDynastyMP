# Protokół (wersja 3)

Jedna paczka ENet = jedna wiadomość: `u8` typ i treść, little-endian. Definicje: [`shared/protocol.h`](../shared/protocol.h).
Pod ENet wszystko idzie w DTLS 1.2 ([bezpieczeństwo](security.md)); największy datagram ENet ma 1200 bajtów.

| Kanał | Rodzaj | Zawartość |
|---|---|---|
| 0 | niezawodny, w kolejności | wejście, czat, lista plików, komendy i zdarzenia UI |
| 1 | zawodny, bez kolejności | ruch gracza i migawki pozostałych |
| 2 | niezawodny, w kolejności | dane plików, żeby pobieranie nie wstrzymywało zdarzeń |

## Wejście

`Hello` (magia, wersja, nick), potem `Welcome` (identyfikator, limit graczy, nazwa serwera, **mapa**) i `Manifest`
albo `Reject`.
`Query` zwraca `Info` bez wchodzenia na serwer (launcher).

## Ruch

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
każdego pola, limit wielkości wiadomości od klienta (64 KB), limity częstości (wiadomości, czat, zdarzenia UI; kto stale
przekracza limit wiadomości, jest rozłączany), 10 s na `Hello`, unikalne nicki.

Nie ma: kont i haseł, weryfikacji ruchu (serwer wierzy w pozycję od klienta).
