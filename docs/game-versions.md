# Wersje gry

Klient sięga do gry po nazwach jej klas i funkcji, więc aktualizacja gry może go zepsuć. Dlatego pilnuje wersji
w dwóch miejscach.

| Sprawdzona wersja | SHA-256 `Medieval_Dynasty-Win64-Shipping.exe` |
|---|---|
| 2.7.0.5 (Steam) | `a69d5bd1ebede84e06e905463531593473dcf8461c75ec10ebed80ae07335d60` |

Lista jest w [`shared/game_builds.h`](../shared/game_builds.h).

## Launcher

Przed załadowaniem klienta liczy sumę pliku działającej gry. Gdy nie ma go na liście, **nie ładuje klienta** i mówi
dlaczego. `--any-game` (albo `anygame=1` w `launcher.cfg`) ładuje mimo to. Blokady zapisu działają także wtedy: gdy
nie dadzą się nałożyć, klient nie wchodzi na serwer.

## Serwer

W `rp` ustawienie `rp_policy.gameBuilds` to lista sum, które mogą wejść (oddzielone spacją, puste = każda):

```
setting rp_policy.gameBuilds a69d5bd1ebede84e06e905463531593473dcf8461c75ec10ebed80ae07335d60
```

Sumę gracza pokazuje log serwera przy wejściu (`[join] ... game <suma>`). Bot i podgląd okien nie mają gry (`none`),
więc przy niepustej liście są odrzucane. W swoim gamemodzie to samo robi `onPlayerConnect` (jego czwarty argument).

**To tylko słowo klienta.** Chroni przed grą po aktualizacji i starym klientem, a nie przed kimś, kto zmienił klienta.

## Po aktualizacji gry

1. Zbuduj klienta i uruchom testy (`tools\build.bat`).
2. Z kopią zapisów sprawdź w grze: wejście na serwer, blokadę zapisu i wczytywania (menu `Esc`), okna, ruch,
   innych graczy (bot) i rozłączenie.
3. Dopiero potem dopisz nową sumę i numer wersji (z menu głównego) do `shared/game_builds.h`.
