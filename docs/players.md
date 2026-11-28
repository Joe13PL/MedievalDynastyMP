# MDMP: instrukcja dla gracza

Nieoficjalny multiplayer dla Medieval Dynasty. **Launcher niczego nie zmienia w folderze gry**: uruchamia ją przez
Steam i ładuje do niej klienta (`mdmp_client.dll`). Na czas startu dopisuje jedno ustawienie w `Game.ini`, żeby
pominąć loga firm, i potem je usuwa.

## Przed pierwszą grą

- Zrób kopię zapisów z gry dla jednego gracza (`%LOCALAPPDATA%\Medieval_Dynasty\Saved\SaveGames`). W multiplayerze
  klient blokuje zapis i wczytywanie, ale kopia nie zaszkodzi.
- Rozpakuj całą paczkę klienta do jednego folderu.
- Antywirus może zgłosić ładowanie DLL do gry: tak właśnie działa ten klient. Uruchamiaj tylko paczki z miejsca,
  któremu ufasz, i porównaj sumę SHA-256 paczki z podaną przy pobieraniu.

## Granie

Zamknij grę, jeśli działa, a potem:

```
mdmp_launcher.exe --server ADRES:PORT --name TwojNick
```

Można też zapisać to w `launcher.cfg` obok launchera (`server=...` i `name=...`) i uruchamiać dwuklikiem. Gra sama
wejdzie na serwer, z pominięciem filmów. Logowanie i postać pokaże serwer.

- **F10** chowa i przywraca okna serwera (awaryjne wyjście).
- Po wejściu do świata multiplayera klient **zostaje w grze do jej zamknięcia**. Żeby grać solo albo połączyć się
  ponownie, zamknij grę i uruchom ją od nowa.
- Pierwsze połączenie zapamiętuje klucz serwera. Jeśli klient później mówi, że to nie ten serwer, nie łącz się, dopóki
  właściciel nie potwierdzi, że go zmienił.
- Log klienta: `%LOCALAPPDATA%\MDMP\client.log`.

## Wersja gry

Klient jest sprawdzony tylko w wybranych wersjach gry. W innej launcher go nie załaduje i wypisze sumę pliku gry.
Zwykle trzeba poczekać na nową wersję MDMP. Można spróbować mimo to (`--any-game`), ale gra może się wysypać.
