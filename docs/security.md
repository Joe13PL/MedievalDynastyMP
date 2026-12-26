# Security

## What there is

- **Everything is encrypted.** Every datagram between client and server is DTLS 1.2
  ([Mbed TLS 4.1.2 LTS](../third_party/mbedtls)), also the launcher's question about a server's state. There is no version
  without encryption: a client without DTLS gets no reply at all. We write no cryptography of our own.
- Cipher suites only with ECDHE exchange and authenticated encryption (AES-GCM, ChaCha20-Poly1305). DTLS rejects repeated
  datagrams.
- **Server identity:** an ECDSA P-256 key in a self-signed certificate, made at the first start in the `identity` folder
  (`server.cfg`). The server prints its fingerprint (SHA-256 of the certificate), and the launcher shows it too.
- **The client remembers the key** (`%LOCALAPPDATA%\MDMP\known_servers.txt`, a line `address:port fingerprint`). A server
  with another key at the same address is rejected before it gets anything from the client. When the owner really set up
  the server anew, its line has to be removed.
- A damaged or incomplete server identity stops the start. It is not quietly made anew.

## For a server's owner

- When updating, **keep the `identity` folder**. Without it players will have to remove the entry about the server.
- **Do not give `server.key` to anyone.** Whoever has it can pose as the server.

## Flood protection

| Limit | Value |
|---|---|
| a new connection | until the address sends the cookie back, the server stores nothing for it |
| greetings from one IP address / from all | 30 / 400 per second |
| connections from one IP address | `connections_per_address`, 16 by default |
| connections being set up | 128 |
| time to set up | 12 s; retries after 0.3 s, then less and less often |
| messages from a player | 200 per second; whoever constantly exceeds it **is disconnected** |
| of these, window events / key presses | 20 / 30 per second (40 / 60 at once); the excess is ignored |

## Two holes found by tests

Both let someone break another's connection with a datagram that could be sent with a forged address. A filter in front of
the library closes them ([`secure_transport.cpp`](../shared/secure_transport.cpp)); the tests in
[`test_secure.cpp`](../tests/test_secure.cpp) fail when the filter is off.

1. **A repeated greeting.** Whoever had overheard a player's greeting could send it again, cookie included. The library took
   that for reconnecting from the same port and dropped the working connection. Now a greeting does not reach a working
   connection. A side effect: a player who really reconnects from the same port has to wait until the server gives up the
   old connection (usually a few to a dozen or so seconds).
2. **Two extra bytes.** A correct record with extra bytes after it ended in an "internal error" of the library and the
   connection could not be used any further. Now only datagrams made of whole records get through, and unencrypted data and
   alerts on a working connection are rejected.

## Fuzzing

Six [programs](../tests/fuzz) (MSVC, libFuzzer and AddressSanitizer, also with the libraries' code) feed randomly changed
data everywhere something comes from someone else: datagrams before and during DTLS, ENet parsing on both sides, a player's
messages to a server with the whole `rp` gamemode, the server's messages to a client, server windows (RML, styles, data,
clicks) and scripts' SQL for MariaDB. [`tools\fuzz.bat`](../tools/fuzz.bat) runs them. They found (all fixed):

- **an escape from the SQL sandbox on MariaDB** (since M14): the reader took `1e-` for a number, while MariaDB sees the name
  `1e` and a `-- ` comment, so the rest of a string ran as SQL. On a test server a script read a platform table this way.
  The account database was out of reach thanks to the database user's permissions; SQLite is not affected;
- `mysql.5e0`, which the reader took for a name and a number, and MariaDB for a table of the `mysql` schema (checked on a
  server; permissions refused it);
- **reading before the start of a text in RmlUi** for bytes that are not UTF-8. The client now turns them into a
  replacement character before anything reaches a window;
- a `/tp` script error with a number out of range.

Long runs and numbers: [work plan, M15](roadmap.md#m15-odporność-obciążenie-paczki-2026-11-28) (in Polish). Fuzzing is not
proof there are no bugs. The FreeType font reader and the Windows picture decoders **were not fuzzed**.

## What this does not give

- **The first connection is taken on trust.** Whoever intercepts that very one can put in their own server. It can be
  checked by comparing the fingerprint from the server's console with the one the launcher shows. The launcher has no option
  yet to require a particular fingerprint.
- In DTLS 1.2 the server's certificate and the course of setting up the connection are in the open. The content, nicks and
  files are not.
- It is visible who connects to whom, how much and when they send.
- Encryption **does not stop a player's cheating**: a modified client speaks over the same link. That is what the server's
  authority is for. Movement has [limits](protocol.md#movement-checking) (without knowing walls and terrain), and
  [stats, death](lua.md#stats-and-death), [items](lua.md#items-and-containers) and the
  [world](lua.md#world-objects-zones-dimensions-and-time) are on the server's side: the server decides about using a place, not
  what the game sees. A client, however, sees everything the server tells it about (e.g. objects within showing range). The
  server does not know the game's own world (trees, buildings).
- **Appearance and nicks:** the server tells about an appearance only to someone it shows the player to (`view_distance`,
  dimension). The range of a nick and hiding it behind an obstacle is done by the **viewer's game**: a modified client will
  show a nick from that whole distance and through walls. What a player should not know the server must not send (e.g.
  `setPlayerNametag(player, false)`). The message holds only part numbers and an item name; the game loads only what its own
  tables point to, and animations from the client's list.
- A strong flood from many real addresses can fill the limits and make it harder for others to join.
- There has been no independent review of this code. The tests check what they describe, on one computer.

## Server windows on the client's side

This concerns the game and the `mdmp_ui_preview` preview.

- A modal window takes over the game's mouse and keyboard. The player can always hide it with **F10**; the server has no say
  in that. A hostile server's window can still **pretend to be anything**, e.g. the login window of another service. Do not
  type passwords from elsewhere on any server.
- A server can [listen to the keys](lua.md#keys) it asks for, including all letters at once: it then learns what you
  press **in the game window** while no server window takes typing (when one does, it hears only `F1`–`F12`). The client
  does not see keys from other programs and never sends them.
- A window gets the Windows clipboard only when the player pastes or copies text in a field. What you paste the server can
  get.
- To draw in the game, the client replaces entries in the method tables of DXGI and Direct3D
  ([how](ui.md#for-client-authors)).

- A window reads only files from the server's list. It will not open a file from the player's disk or an internet address and
  runs no scripts. Data from the server is shown as text, not as window code (the exception to avoid:
  [`data-rml`](ui.md#data)).
- A server can, however, send **any file** of an allowed type. FreeType reads fonts, the Windows decoders pictures, and RmlUi
  windows. A hostile server could use a bug in one of these libraries against a player, so **connect to servers you trust**,
  and keep the libraries up to date. Windows in RmlUi were [fuzzed](#fuzzing) (an hour after the fix without findings), but
  FreeType and the picture decoders were not.
- A hostile window can also hang or crash the client by size or nesting alone; there are limits only on files, data and the
  number of windows.

## Accounts and passwords

- Passwords are stored only as **Argon2id** (19 MiB, 2 passes, a separate random salt). A separate thread computes them.
- A password goes over the encrypted link from the login window to the core. **It does not reach Lua or the logs.** An
  account name is written to the log only when it belongs to a real account, because someone may have typed a password into
  it.
- Copies of a password in the server's memory are overwritten after use as far as possible; this is no guarantee (e.g.
  network buffers).
- Only someone who knows the password learns that an account is banned. An unknown account and a wrong password give the same
  answer and a similar time. Registration reveals that a name is taken.
- **Guessing:** from one address 20 attempts at once, then 6 a minute. For one account: 5 errors from one address, then 1 a
  minute; from all addresses together 50, then 10 a minute. Whoever has many addresses can still block logging in to
  someone's account for a while. The counters reset after a server restart.
- Only one player can be logged in to an account at a time.
- The account database (`data/core.db`) is separate; scripts' SQL cannot open it, and resources' files do not leave their
  folders. Committed writes are on disk (`synchronous=FULL`). **Back it up** and protect it: password hashes can be guessed
  at after the file leaks.
- **What there is not:** changing and recovering a password, a second factor, deleting accounts, requiring strong passwords
  beyond length.

- On [MariaDB](database.md) instead of files there are two databases and two users. The server does not start when the
  scripts' user can see the account database. The connection by default requires TLS with a verified certificate. Scripts'
  SQL is [checked and put together anew](database.md#sql-sandbox-on-the-server); this is the platform's own check, without
  an independent review, so **give the database user rights to its own database only**. The database passwords are in plain
  text in the settings file.

## Money, trade and administration in `rp`

These are the rules of the example [gamemode](gamemode.md), not of the core: another mode has to take care of this itself.

- **Money** changes only in transactions, together with a ledger entry. Cash and bank have to agree with the ledger;
  `/salda` and a check every few minutes will detect a coin from nowhere (e.g. through a bug in a new resource). This is
  **detection**, not undoing: who and when has to be read from `rp_ledger`, `rp_bank_log` and `rp_trades`.
- **Trade:** "Accept" counts only for the offer the player's window showed (version number), and the exchange is one
  transaction. This does not protect against cheating in conversation (e.g. a promise of something "later").
- **Administration:** permissions and level are checked on every action, not only when the panel opens. The level (who can
  act on whom) comes from the `moderator` and `admin` groups. **An admin account is full power**: protect its password.
  Commands in the server console do not go through these rules and do not reach `rp_admin_log`.
- A transfer and the treasury take names and amounts from a player; the server checks them and asks the database who the
  recipient is.

## Changes to other people's code

- [`third_party/enet/enet.h`](../third_party/enet/enet.h): an added `ENetTransport`, through which all of the host's
  datagrams pass (marked with an `MDMP:` comment).
- `third_party/mbedtls`: no code changes; parts not needed for building removed
  ([description](../third_party/mbedtls/MDMP.md)). Support for the 4.1 LTS line lasts until March 2029. Security fixes have
  to be carried over from new releases by hand.
- [`third_party/rmlui`](../third_party/rmlui/MDMP.md) and [`third_party/freetype`](../third_party/freetype/MDMP.md): no code
  changes, only the needed parts copied.
