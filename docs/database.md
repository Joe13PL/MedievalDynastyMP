# Bazy danych: SQLite albo MariaDB

Serwer ma dwie bazy: **kont** (konta, skróty haseł, bany, grupy; skrypty jej nie widzą) i **gry**, do której piszą
skrypty (postacie, pieniądze, przedmioty). Domyślnie to dwa pliki SQLite: `data/core.db` i `data/game.db`. Można
zamiast nich użyć serwera **MariaDB** (sprawdzone z MariaDB 13.0.2 na Windows i 11.8.6 na Ubuntu 26.04, za każdym
razem na tym samym komputerze). **MySQL od Oracle nie był sprawdzany.**

Nie ma narzędzia przenoszącego dane z SQLite do MariaDB: po przełączeniu serwer zaczyna z pustymi bazami.

## Budowanie

Serwer łączy się przez [MariaDB Connector/C](https://mariadb.com/kb/en/mariadb-connector-c/) (LGPL 2.1). Biblioteki
nie ma w repozytorium: CMake szuka jej w `C:\Program Files\MariaDB 13.0` (inne miejsce: `-DMDMP_MARIADB_DIR=...`).
Bez niej serwer buduje się tylko z SQLite i odmawia startu z `database_server`. Paczka `dist\server` dostaje wtedy
`libmariadb.dll`, wtyczki logowania (`mariadb-plugins\`) i [informację o bibliotece](../third_party/mariadb-connector-NOTICE.txt).
Paczka dostaje też [tekst licencji LGPL 2.1](../third_party/mariadb-connector-LGPL-2.1.txt) (instalacja MariaDB go nie
zawiera, więc leży w repozytorium); bez niego [`tools\package.bat`](../tools/package.bat) odmawia złożenia paczki.

**Linux** (`tools\build_linux.bat`): do budowy wystarczą nagłówki z tej samej instalacji (`include\mysql`, inne
miejsce: `-DMDMP_MARIADB_HEADERS=...`; przy budowie na Linuksie domyślnie `/usr/include/mariadb`). Biblioteki program
nie dołącza i paczka jej nie zawiera: serwer wczytuje systemową `libmariadb.so.3` (pakiet `libmariadb3`) dopiero przy
`database_server`, więc z SQLite działa także bez niej. Gdy jej brak, nie startuje i mówi, co doinstalować.

## Włączanie

1. Na serwerze MariaDB (jako administrator) dwie bazy i **dwóch różnych użytkowników**, każdy tylko ze swoją:

   ```sql
   CREATE DATABASE mdmp_game CHARACTER SET utf8mb4 COLLATE utf8mb4_nopad_bin;
   CREATE DATABASE mdmp_accounts CHARACTER SET utf8mb4 COLLATE utf8mb4_nopad_bin;
   CREATE USER 'mdmp_game'@'localhost' IDENTIFIED BY '...długie losowe hasło...';
   CREATE USER 'mdmp_accounts'@'localhost' IDENTIFIED BY '...inne...';
   GRANT ALL PRIVILEGES ON `mdmp\_game`.* TO 'mdmp_game'@'localhost';
   GRANT ALL PRIVILEGES ON `mdmp\_accounts`.* TO 'mdmp_accounts'@'localhost';
   ```

   Porównywanie tekstu **musi** być binarne (`..._bin`), żeby działało jak w SQLite: inaczej np. „Łęcka” i „lecka”
   byłyby tym samym nazwiskiem.
2. Plik z ustawieniami, np. `database.cfg` (chroń go, są w nim hasła):

   ```
   host 127.0.0.1
   port 3306
   game_database mdmp_game
   game_user mdmp_game
   game_password ...
   accounts_database mdmp_accounts
   accounts_user mdmp_accounts
   accounts_password ...
   ```

   Do tego `tls verify` (domyślnie) albo `off` (tylko dla serwera na tym samym komputerze) i opcjonalnie `ca plik`
   (certyfikat, którym podpisany jest certyfikat serwera).
3. W `server.cfg`: `database_server database.cfg`. `data` nadal trzyma pliki zasobów, a `database` nie jest używane;
   `accounts off` dalej wyłącza konta.

**Serwer nie startuje**, gdy czegoś brakuje; nigdy nie przechodzi po cichu na SQLite. Sprawdza:

- połączenie z TLS i zweryfikowanym certyfikatem (przy `verify`);
- binarne porównywanie tekstu;
- że użytkownik gry nie ma praw globalnych (`... ON *.*` poza `USAGE`);
- że użytkownik gry **nie widzi bazy kont**. To jedyne, co chroni skróty haseł przed SQL-em skryptów. W SQLite
  robi to osobny plik.

## Wspólny SQL

Skrypty i platforma piszą SQL tak, jak przyjmuje go SQLite, w części wspólnej obu baz. Przed MariaDB serwer go
[tłumaczy](../server/db/dialect.cpp), a SQLite dostaje go bez zmian.

**Zasady, żeby ten sam skrypt działał w obu:**

- kolumna tekstowa będąca kluczem (`PRIMARY KEY`, `UNIQUE`, indeks) to `VARCHAR(n)`, nie `TEXT`;
- `INTEGER PRIMARY KEY` to numer nadawany przez bazę. Tabela z jednym wierszem (`CHECK(id = 1)`) ma
  `id BIGINT NOT NULL PRIMARY KEY` (MariaDB nie pozwala na `CHECK` na numerowanej kolumnie);
- nazwy zajęte przez MariaDB lub MySQL piszemy w odwrotnych apostrofach: `` `key` ``, `` `character` ``,
  `` `change` ``, `` `rank` ``, `` `until` ``;
- `INSERT OR IGNORE` musi mieć listę kolumn: `INSERT OR IGNORE INTO bank(owner, balance) VALUES(?, 0)`;
- klucz obcy zapisujemy osobno (`FOREIGN KEY(x) REFERENCES t(id)`): ten dopisany przy kolumnie MariaDB pomija;
- bez rzeczy tylko z SQLite (`PRAGMA`, `rowid`, `DEFAULT VALUES`, `strftime` itp.);
- kolejność wierszy bez `ORDER BY` może być inna;
- po liczbie stawiaj spację: MariaDB czyta `1e` albo `2abc` jako nazwę, więc liczbę sklejoną z literami serwer
  odrzuca. Punkt tuż po nazwie należy do niej (`t.5` to kolumna `5`, a nie liczba).

**Co serwer tłumaczy:** `INTEGER` w tabelach na `BIGINT` (z `AUTO_INCREMENT` przy kluczu), `INSERT OR IGNORE`
i `ON CONFLICT ... DO UPDATE SET x = excluded.x` / `DO NOTHING` na `ON DUPLICATE KEY UPDATE`, `INSERT OR REPLACE`
na `REPLACE`, `MIN`/`MAX` z kilkoma wartościami na `LEAST`/`GREATEST`, `==` na `=`, `SELECT` z `WHERE` bez `FROM`
na `FROM DUAL`. `||` łączy teksty, `"..."` to nazwa, a `\` to zwykły znak, jak w SQLite. Błędy ograniczeń mają te
same słowa (`UNIQUE constraint failed: tabela`, `CHECK constraint failed: tabela`), a liczba zmienionych wierszy to
liczba pasujących, jak w SQLite.

**Różnice, o których trzeba pamiętać:**

- `ON DUPLICATE KEY UPDATE` działa przy **każdym** kluczu unikalnym tabeli, nie tylko wskazanym w `ON CONFLICT`;
  `DO UPDATE ... WHERE` nie jest obsługiwane;
- **zmian tabel nie ma w transakcji:** `CREATE`/`ALTER`/`DROP` w `dbBatch` i w transakcji przedmiotów serwer
  odrzuca. Tabele twórz przez `dbMigrate`. Krok migracji ze zmianami tabel MariaDB zapisuje po jednej instrukcji:
  po awarii serwer zaczyna od tej, na której skończył. Zabicie procesu dokładnie między instrukcją a zapisaniem
  postępu zostawi krok do poprawienia ręcznie (druga próba zobaczy, że tabela już jest);
- **zerwane połączenie:** serwer niczego nie wysyła drugi raz. Następna instrukcja łączy się od nowa. Gdy
  połączenie padnie w trakcie `COMMIT`, skrypt dostaje błąd, choć zmiana **mogła** wejść. Pieniądze i przedmioty
  zostają spójne, bo są w jednej transakcji z księgą.

## Piaskownica SQL na serwerze

SQLite ma własną kontrolę dostępu, MariaDB nie. Dlatego SQL skryptów serwer najpierw dzieli na tokeny i sprawdza, a
do MariaDB wysyła **tylko tekst złożony ze sprawdzonych tokenów**, bez komentarzy (także tych, które MariaDB
wykonałaby, `/*! ... */`). Skrypt może tylko `SELECT`, `INSERT`, `UPDATE`, `DELETE`, `REPLACE`, `WITH` oraz
`CREATE`/`ALTER`/`DROP` tabel, indeksów i widoków. Nie dosięgnie tabel `mdmp_*` ani schematów serwera, nie użyje
`@zmiennych`, plików (`LOAD_FILE`, `INTO OUTFILE`, `LOAD DATA`), blokad i czekania (`SLEEP`, `GET_LOCK`,
`BENCHMARK`), innych silników tabel ani nie wyśle dwóch instrukcji naraz. Nazwy tabel i kolumn pisze zwykłymi
literami. Drugą linią obrony są **uprawnienia użytkownika bazy**: daj mu prawa tylko do jego bazy.

## Testy na MariaDB

`tools\build.bat` testuje SQLite (`test_database` sprawdza wtedy tylko tłumaczenie, piaskownicę i plik ustawień).
Serię na prawdziwym serwerze uruchamia po nim:

```powershell
tools\test_mariadb.bat
```

Domyślnie czyta `tests\mariadb\test.local.cfg` (plik z hasłami, **poza gitem**) w formacie jak wyżej. Testy
**opróżniają** obie bazy i odmawiają, gdy nazwa bazy nie zaczyna się od `mdmp_test`. Seria to `test_database`,
`test_accounts`, `test_items`, `test_rp` i `test_economy`.

Na Linuksie buduje się tylko `test_database` (`cmake --build build-linux --target test_database` po
`tools\build_linux.bat`); uruchamia się go tak samo, ze zmienną `MDMP_TEST_DB`. 2026-12-08 na VPS (Ubuntu 26.04,
MariaDB 11.8.6, osobna instancja tylko na 127.0.0.1): 284 sprawdzenia bez błędu, a serwer z gamemode'em `rp` na tej
bazie przyjął 20 botów (konta i postacie zapisane w MariaDB).
