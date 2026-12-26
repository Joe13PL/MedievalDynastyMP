# Game versions

The client reaches into the game by the names of its classes and functions, so a game update can break it. That is why
it guards the version in two places.

| Tested version | SHA-256 of `Medieval_Dynasty-Win64-Shipping.exe` |
|---|---|
| 2.7.0.5 (Steam) | `a69d5bd1ebede84e06e905463531593473dcf8461c75ec10ebed80ae07335d60` |

The list is in [`shared/game_builds.h`](../shared/game_builds.h).

## Launcher

Before loading the client it computes the sum of the running game's file. When it is not on the list, it **does not
load the client** and says why. `--any-game` (or `anygame=1` in `launcher.cfg`) loads it anyway. The save blocks work
then too: when they cannot be applied, the client does not enter a server.

## Server

In `rp` the setting `rp_policy.gameBuilds` is the list of sums that may join (separated by spaces, empty = any):

```
setting rp_policy.gameBuilds a69d5bd1ebede84e06e905463531593473dcf8461c75ec10ebed80ae07335d60
```

The server's log shows a player's sum on entry (`[join] ... game <sum>`). The bot and the window preview have no game
(`none`), so with a non-empty list they are rejected. In your own gamemode `onPlayerConnect` does the same (its fourth
argument).

**It is only the client's word.** It protects against a game after an update and an old client, not against someone who
changed the client.

## After a game update

1. Build the client and run the tests (`tools\build.bat`).
2. With a copy of your saves, check in the game: joining a server, the save and load block (the `Esc` menu), windows,
   movement, other players (a bot) and disconnecting.
3. Only then add the new sum and version number (from the main menu) to `shared/game_builds.h`.
