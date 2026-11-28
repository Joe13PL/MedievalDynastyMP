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

W działającym serwerze komenda `status` pokazuje procesor, najdłuższy przebieg pętli i ruch z ostatnich 10 sekund.
Gdy najdłuższy przebieg stale przekracza ok. 33 ms, serwer nie nadąża z migawkami. Pomiar na własnym komputerze
(ze źródeł, po `tools\build.bat`):

```
python tools\load_run.py --players 50 100 --seconds 60
```
