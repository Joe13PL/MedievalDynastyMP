# Your own release: update feed, server list, launcher

**The original project is no longer developed and runs neither an update feed nor a server list.** The packages of its
last release do not update themselves and know no list. Whoever wants to publish their own version with updates has to
set these up and adapt the launcher, as below. The licence terms: [NOTICE](../NOTICE) (you share the multiplayer's
code, you need not share gamemodes, the link to the original repository stays).

It is also possible to play without these steps: you hand out the client package and players type the server's address
into the launcher (or you write it into `servers.txt` before handing it out).

## What you need

- Windows, Visual Studio 2022 Build Tools (C++ x64) with CMake and Ninja, Python 3;
- [Zig](https://ziglang.org/) for the Linux server (`tools\build_linux.bat`);
- for a feed: any file hosting over HTTPS or HTTP; for a list: a computer with an open UDP port.

## 1. Your own signing key (required for updates)

[`launcher/update_key.h`](../launcher/update_key.h) holds the public key of the original's author. A launcher built
with that file unchanged **will reject your updates**, so first build the project (`tools\build.bat`) and make your own
key:

```
build\mdmp_update_tool.exe keygen C:\Users\YOU\mdmp-signing.key launcher\update_key.h
```

Keep the private file to yourself only and back it up: whoever has it can install any program on your players'
computers, and without it no launcher you have handed out will take the next update. Commit the new `update_key.h` to
the repository and build again.

## 2. Settings: `tools/release.local.cfg` (not committed to the repository)

```
key C:/Users/YOU/mdmp-signing.key
ssh user@your-server                      # where publish_update.py uploads (login with an SSH key)
remote /var/www/mdmp-update               # the feed's folder on that server
update_url https://your-address/          # where launchers get updates: up to 4 lines, tried in order
server your-address:7777 Server name      # servers on the launcher's list (several lines allowed)
list your-address:7782                    # optional: a public server list (below)
```

`update_url`, `server` and `list` go into the client package (`aktualizacje.txt`, `servers.txt`, `lista.txt`), and
`list` also into the `server.cfg` of the server packages. They are part of the release, so the addresses can be changed
by an ordinary update. Without `update_url` the launcher does not update itself.

## 3. Releasing

1. Commit your changes (the release number is the commit's time). The version shown to players is set by
   `kClientVersion` in [`shared/protocol.h`](../shared/protocol.h); when the protocol changes, update the server and the
   client together.
2. `tools\package.bat public` builds, tests and makes the packages in `release\` (without game content).
3. `python tools\publish_update.py` signs the client package and uploads it over SSH; it replaces `latest.txt` last. On
   plain hosting: `python tools\publish_update.py --no-upload`, then copy the contents of `release\feed\` (first
   `files\`, `latest.txt` last).
4. `build\mdmp_update_tool.exe check https://your-address/` checks the feed the way the launcher does.

The launcher never goes back to older numbers: a mistake is fixed with a new release.

If you publish your own version, also change the name and description so that it does not pass itself off as the
original, and keep the link to https://github.com/Joe13PL/MedievalDynastyMP ([NOTICE](../NOTICE)).

## A feed over HTTPS on your own Linux server

Any file server will do. If you have none, [`tools/feed/`](../tools/feed/) holds a small server of one folder
(`mdmp-feed.py`, a systemd service and renewal of a Let's Encrypt certificate for an IP address):

```
scp tools/feed/* YOUR_SERVER:/tmp/mdmpfeed/
ssh YOUR_SERVER "sh /tmp/mdmpfeed/install.sh YOUR_IP_ADDRESS FOLDER_SERVED_ON_PORT_80"
```

The folder on port 80 must already be served to the internet (that is where Let's Encrypt checks the address), and port
443 must be open. The file server reads `/opt/mdmp-update` (see `mdmp-feed.service`).

## Server list

`mdmp_list` (in both server packages) is a separate program: it keeps in memory the servers with `public 1`, checks
each with a query of its own and gives the list to launchers, over an encrypted protocol, on a single UDP port. On
Linux:

```
cp /opt/mdmp-server/linux/mdmp-list.service /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now mdmp-list
journalctl -u mdmp-list -n 5
```

Then in the servers' `server.cfg`: `public 1` and `list YOUR_ADDRESS:7782` with the public address (not `127.0.0.1`),
and the same address in `release.local.cfg`, so that the launchers know about it. Limits: 8 servers from one address,
500 in total.

## Server backups

[`mdmp-backup.py`](../server/linux/mdmp-backup.py) copies the SQLite databases live together with the server's key and
keeps the last 14 in `/var/backups/mdmp`. To enable a daily backup:

```
cp /opt/mdmp-server/linux/mdmp-backup.service /opt/mdmp-server/linux/mdmp-backup.timer /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now mdmp-backup.timer
```

Restoring: stop the server and use `mdmp-backup.py --restore FILE --state DATA_FOLDER`.
