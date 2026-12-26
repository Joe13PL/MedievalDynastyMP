# Databases: SQLite or MariaDB

The server has two databases: the **account** one (accounts, password hashes, bans, groups; scripts do not see it) and the
**game** one, which scripts write to (characters, money, items). By default these are two SQLite files: `data/core.db` and
`data/game.db`. A **MariaDB** server can be used instead (checked with MariaDB 13.0.2 on Windows and 11.8.6 on Ubuntu
26.04, each time on the same computer). **Oracle's MySQL was not checked.**

There is no tool moving data from SQLite to MariaDB: after switching, the server starts with empty databases.

## Building

The server connects through [MariaDB Connector/C](https://mariadb.com/kb/en/mariadb-connector-c/) (LGPL 2.1). The library
is not in the repository: CMake looks for it in `C:\Program Files\MariaDB 13.0` (another place:
`-DMDMP_MARIADB_DIR=...`). Without it the server is built with SQLite only and refuses to start with `database_server`. When
the library is found, the `dist\server` package gets `libmariadb.dll`, the login plugins (`mariadb-plugins\`) and the
[notice about the library](../third_party/mariadb-connector-NOTICE.txt). The package also gets the
[text of the LGPL 2.1 licence](../third_party/mariadb-connector-LGPL-2.1.txt) (the MariaDB installation does not contain it,
so it lies in the repository); without it [`tools\package.bat`](../tools/package.bat) refuses to make a package.

**Linux** (`tools\build_linux.bat`): for building the headers from the same installation are enough (`include\mysql`,
another place: `-DMDMP_MARIADB_HEADERS=...`; when building on Linux `/usr/include/mariadb` by default). The program does not
link the library and the package does not contain it: the server loads the system `libmariadb.so.3` (package
`libmariadb3`) only with `database_server`, so with SQLite it works without it too. When it is missing, it does not start
and says what to install.

## Switching it on

1. On the MariaDB server (as administrator) two databases and **two different users**, each with its own only:

   ```sql
   CREATE DATABASE mdmp_game CHARACTER SET utf8mb4 COLLATE utf8mb4_nopad_bin;
   CREATE DATABASE mdmp_accounts CHARACTER SET utf8mb4 COLLATE utf8mb4_nopad_bin;
   CREATE USER 'mdmp_game'@'localhost' IDENTIFIED BY '...a long random password...';
   CREATE USER 'mdmp_accounts'@'localhost' IDENTIFIED BY '...another one...';
   GRANT ALL PRIVILEGES ON `mdmp\_game`.* TO 'mdmp_game'@'localhost';
   GRANT ALL PRIVILEGES ON `mdmp\_accounts`.* TO 'mdmp_accounts'@'localhost';
   ```

   Text comparison **must** be binary (`..._bin`) to work as in SQLite: otherwise e.g. „Łęcka” and „lecka” would be the same
   surname.
2. A settings file, e.g. `database.cfg` (protect it, it has passwords):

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

   Also `tls verify` (default) or `off` (only for a server on the same computer) and optionally `ca file` (the certificate
   the server's certificate is signed with).
3. In `server.cfg`: `database_server database.cfg`. `data` still holds the resources' files, and `database` is not used;
   `accounts off` still switches accounts off.

**The server does not start** when something is missing; it never quietly falls back to SQLite. It checks:

- a connection with TLS and a verified certificate (with `verify`);
- binary text comparison;
- that the game user has no global rights (`... ON *.*` besides `USAGE`);
- that the game user **cannot see the account database**. It is the only thing that protects the password hashes from
  scripts' SQL. In SQLite a separate file does that.

## Common SQL

Scripts and the platform write SQL the way SQLite accepts it, in the part common to both databases. Before MariaDB the server
[translates it](../server/db/dialect.cpp), and SQLite gets it unchanged.

**Rules for the same script to work in both:**

- a text column that is a key (`PRIMARY KEY`, `UNIQUE`, index) is `VARCHAR(n)`, not `TEXT`;
- `INTEGER PRIMARY KEY` is a number given by the database. A table with one row (`CHECK(id = 1)`) has
  `id BIGINT NOT NULL PRIMARY KEY` (MariaDB does not allow a `CHECK` on a numbered column);
- names taken by MariaDB or MySQL are written in backquotes: `` `key` ``, `` `character` ``, `` `change` ``, `` `rank` ``,
  `` `until` ``;
- `INSERT OR IGNORE` must have a column list: `INSERT OR IGNORE INTO bank(owner, balance) VALUES(?, 0)`;
- a foreign key is written separately (`FOREIGN KEY(x) REFERENCES t(id)`): MariaDB skips the one added on the column;
- without things only SQLite has (`PRAGMA`, `rowid`, `DEFAULT VALUES`, `strftime` etc.);
- the order of rows without `ORDER BY` may differ;
- put a space after a number: MariaDB reads `1e` or `2abc` as a name, so the server rejects a number glued to letters. A dot
  right after a name belongs to it (`t.5` is column `5`, not a number).

**What the server translates:** `INTEGER` in tables to `BIGINT` (with `AUTO_INCREMENT` on a key), `INSERT OR IGNORE` and
`ON CONFLICT ... DO UPDATE SET x = excluded.x` / `DO NOTHING` to `ON DUPLICATE KEY UPDATE`, `INSERT OR REPLACE` to
`REPLACE`, `MIN`/`MAX` with several values to `LEAST`/`GREATEST`, `==` to `=`, a `SELECT` with `WHERE` without `FROM` to
`FROM DUAL`. `||` joins strings, `"..."` is a name, and `\` is an ordinary character, as in SQLite. Constraint errors have
the same words (`UNIQUE constraint failed: table`, `CHECK constraint failed: table`), and the number of changed rows is the
number of matched ones, as in SQLite.

**Differences to remember:**

- `ON DUPLICATE KEY UPDATE` acts on **every** unique key of the table, not only the one named in `ON CONFLICT`;
  `DO UPDATE ... WHERE` is not supported;
- **there are no table changes in a transaction:** the server rejects `CREATE`/`ALTER`/`DROP` in `dbBatch` and in an item
  transaction. Create tables through `dbMigrate`. A migration step with table changes MariaDB records statement by statement:
  after a failure the server starts from the one it stopped at. Killing the process exactly between a statement and recording
  the progress leaves a step to fix by hand (the second attempt will see that the table already exists);
- **a broken connection:** the server sends nothing a second time. The next statement connects anew. When the connection
  drops during `COMMIT`, the script gets an error although the change **may** have gone in. Money and items stay consistent,
  because they are in one transaction with the ledger.

## SQL sandbox on the server

SQLite has its own access control, MariaDB does not. So the server first splits scripts' SQL into tokens and checks them,
and sends MariaDB **only text put together from checked tokens**, without comments (also those MariaDB would execute,
`/*! ... */`). A script can only `SELECT`, `INSERT`, `UPDATE`, `DELETE`, `REPLACE`, `WITH` and `CREATE`/`ALTER`/`DROP`
tables, indexes and views. It cannot reach the `mdmp_*` tables or the server's schemas, use `@variables`, files
(`LOAD_FILE`, `INTO OUTFILE`, `LOAD DATA`), locks and waiting (`SLEEP`, `GET_LOCK`, `BENCHMARK`), other table engines, or
send two statements at once. It writes table and column names in ordinary letters. The second line of defence is the
**database user's permissions**: give it rights to its own database only.

## Tests on MariaDB

`tools\build.bat` tests SQLite (`test_database` then checks only the translation, the sandbox and the settings file). The
series on a real server is run after it by:

```powershell
tools\test_mariadb.bat
```

By default it reads `tests\mariadb\test.local.cfg` (a file with passwords, **outside git**) in the format above. The tests
**empty** both databases and refuse when a database name does not start with `mdmp_test`. The series is `test_database`,
`test_accounts`, `test_items`, `test_rp` and `test_economy`.

On Linux only `test_database` is built (`cmake --build build-linux --target test_database` after `tools\build_linux.bat`);
it is run the same way, with the `MDMP_TEST_DB` variable. On 2026-12-08 on a VPS (Ubuntu 26.04, MariaDB 11.8.6, a separate
instance on 127.0.0.1 only): 284 checks without error, and a server with the `rp` gamemode on that database accepted 20 bots
(accounts and characters saved in MariaDB).
