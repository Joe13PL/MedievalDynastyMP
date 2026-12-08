# Ile serwer udźwignie

## Pomiary (2026-11-28)

Serwer Release z gamemode'em [`rp`](gamemode.md), baza SQLite, `view_players 64`, `tick_rate 30`. Gracze to
programy ([`mdmp_load`](../tools/load.cpp)): każdy sam zakłada konto i postać, chodzi (30 pozycji na sekundę) i co
20 s coś mówi na czacie. **Wszystko na jednym komputerze** (Ryzen 7 7800X3D, 15 GB RAM), po sieci lokalnej bez
opóźnień i strat; generator graczy działał na tym samym procesorze. Pomiar trwa 60 s po wejściu wszystkich.

**Wszyscy w jednym miejscu** (każdy widzi tylu, na ilu pozwala `view_players`):

| Graczy | Procesor (% jednego rdzenia) | Najdłuższy przebieg pętli | Odstęp pozycji p99 | Czat p50 / p99 | Wysyła serwer | Na gracza | Pamięć |
|---|---|---|---|---|---|---|---|
| 25 | 2% | 1,5 ms | 35 ms | 3 / 3 ms | 0,7 MB/s | 27 KB/s | 12 MB |
| 50 | 6% | 2,4 ms | 35 ms | 3 / 4 ms | 2,7 MB/s | 55 KB/s | 14 MB |
| 100 | 15% | 6 ms | 34 ms | 4 / 8 ms | 7,3 MB/s | 73 KB/s | 18 MB |
| 200 | 30% | 19 ms | 37 ms | 9 / 19 ms | 15,2 MB/s | 76 KB/s | 27 MB |
| 400 | 71% | **59 ms** | **59 ms** | **32 / 74 ms** | 33,2 MB/s | 83 KB/s | 45 MB |

**Rozproszeni** (co 80 m; każdy widzi kilkunastu, sprawdzanie ruchu wyłączone, żeby ich tam postawić):

| Graczy | Procesor | Najdłuższy przebieg | Odstęp pozycji p99 | Czat p50 / p99 | Wysyła serwer | Na gracza | Pamięć |
|---|---|---|---|---|---|---|---|
| 25 | 3% | 2 ms | 35 ms | 3 / 4 ms | 0,3 MB/s | 13 KB/s | 12 MB |
| 50 | 4% | 2 ms | 35 ms | 3 / 4 ms | 0,8 MB/s | 15 KB/s | 14 MB |
| 100 | 8% | 3 ms | 35 ms | 3 / 4 ms | 1,7 MB/s | 17 KB/s | 17 MB |
| 200 | 16% | 4 ms | 35 ms | 3 / 6 ms | 3,7 MB/s | 19 KB/s | 24 MB |
| 400 | 34% | 9 ms | 35 ms | 3 / 10 ms | 7,8 MB/s | 20 KB/s | 37 MB |

„Najdłuższy przebieg pętli” to odczyt komendy `status` z 10 sekund pod koniec pomiaru. Przy 30 migawkach na
sekundę pozycje powinny przychodzić co 33 ms. Każdy gracz wysyła do serwera ok. 1,7 KB/s.
W żadnym przebiegu nikt nie odpadł, a w logach serwera nie było błędów.

**Wejście wielu naraz:** przy 100 łączących się na sekundę 200 graczy założyło konta i weszło w 14 s, czyli ok. 15
nowych kont na sekundę. Hasła liczy jeden osobny wątek (Argon2id, celowo wolny); kto trafi na pełną kolejkę, próbuje
jeszcze raz. Gra sama toczy się dalej.

Liczby ruchu to dane ENet. W sieci dochodzi szyfrowanie i nagłówki UDP/IP, według oszacowania ok. 5–10% więcej.

## Pomiar na VPS (2026-12-08)

Serwer alpha z 0.19.0 (Linux, 4 rdzenie wirtualne AMD EPYC, 8 GB RAM), osobny serwer próbny z gamemode'em `rp` na
127.0.0.1, wszyscy w jednym miejscu, 60 s. Boty (`mdmp_load`, Linux) działały **na tym samym VPS**.

| Graczy | Procesor (% jednego rdzenia) | Najdłuższy przebieg pętli | Odstęp pozycji p50 / p99 / max | Czat p50 / p99 | Wysyła serwer |
|---|---|---|---|---|---|
| 25 | 15–25% | 40–200 ms | 33 / 128 / 406 ms | 4 / 69 ms | 0,7 MB/s |
| 50 | 34–38% | 108–116 ms | 32 / 99 / 329 ms | 6 / 141 ms | 2,8 MB/s |
| 100 | 58–59% | 187–260 ms | 30 / 132 / 523 ms | 11 / 201 ms | 6,8 MB/s |
| 200 | 84–92% | 114–201 ms | 28 / 132 / 573 ms | 25 / 173 ms | 14,1 MB/s |

Nikt nie odpadł, w logach nie było błędów, wejście 200 graczy trwało 25 s. Procesor na gracza jest ok. 6 razy droższy
niż na komputerze z pomiaru wyżej, więc **200 graczy w jednym miejscu to granica tego VPS**, a domyślne 100 się
mieści.

**Długie przebiegi pętli** (dziesiątki i setki milisekund) to **przestoje maszyny wirtualnej VPS**, nie kod
serwera. Sprawdzone 2026-12-08:

- zdarzają się także przy **0 graczy** (do 577 ms) i w całości przypadają na czekanie ENet na pakiety
  (`enet_host_service` z limitem 1 ms); skrypty, obsługa wiadomości, świat, migawki, pliki i wysyłka zajmują wtedy 0 ms
  (`status` pokazuje teraz każdą z tych części osobno);
- zwykła pętla w Pythonie, która tylko czeka 1 ms na gnieździe UDP (`poll`), ma na tym samym VPS takie same przerwy:
  w minucie p99 4,6 ms, 45 przerw dłuższych niż 33 ms, najdłuższa **275 ms**; serwer alpha w tej samej minucie miał
  najdłuższe przebiegi 59–168 ms;
- grupa procesów nie jest dławiona (`nr_throttled 0`), a „steal” w `vmstat` pokazuje 0, więc przestojów nie widać
  w zwykłych licznikach systemu.

20 botów z komputera z Windows **przez internet** (UDP 7783) weszło do świata bez błędów; odstęp pozycji p50 / p99 /
max: 33 / 88 / 495 ms, czyli tyle samo co przy botach na samym VPS.

Wniosek: na tym VPS (współdzielone rdzenie wirtualne) gracze co jakiś czas zobaczą szarpnięcie innych postaci,
niezależnie od liczby graczy. Kod tego nie naprawi; pomoże serwer z **dedykowanymi rdzeniami**. Przed zmianą
dostawcy uruchom na nowej maszynie tę samą pętlę `poll(1 ms)` przez minutę i sprawdź najdłuższą przerwę.

## Co z tego wynika

- **Łącze kończy się wcześniej niż procesor.** 100 graczy w jednym miejscu to ok. **58 Mbit/s wysyłania** (po
  doliczeniu narzutu więcej), a 100 rozproszonych ok. 14 Mbit/s. Przed podniesieniem `max_players` sprawdź prędkość
  **wysyłania** swojego łącza.
- Domyślne `max_players 100` mieści się z zapasem w procesorze tego komputera.
- Na tym procesorze granica płynności to **gdzieś między 200 a 400 graczy w jednym miejscu**. Główna pętla działa na
  jednym rdzeniu, więc słabszy procesor skończy się wcześniej.
- W tłumie pomaga mniejsze `view_players` (gracz dostaje pozycje mniejszej liczby innych), a rzadsze migawki
  (`tick_rate`) zmniejszają ruch kosztem płynności. **Efektu żadnej z tych zmian nie mierzyłem.**

## Czego pomiar nie obejmuje

- internetu: opóźnień, strat i prawdziwego łącza;
- prawdziwych gier (rysowanie wielu postaci przez klienta to osobna sprawa, **niesprawdzona**);
- dużo handlu, ekwipunku i prac naraz (boty tylko chodzą i rozmawiają), więc obciążenie bazy było małe;
- [MariaDB](database.md) pod obciążeniem;
- godzin ciągłej pracy.

## Sprawdź u siebie

W działającym serwerze komenda `status` pokazuje procesor, najdłuższy przebieg pętli (i ile z niego zajęły skrypty,
czekanie ENet, obsługa wiadomości, świat, migawki, pliki i wysyłka),
liczbę przebiegów dłuższych niż 33 ms i ruch z ostatnich 10 sekund. Gdy przebiegi stale przekraczają ok. 33 ms,
serwer nie nadąża z migawkami. Pomiar na własnym komputerze
(ze źródeł, po `tools\build.bat`):

```
python tools\load_run.py --players 50 100 --seconds 60
```
