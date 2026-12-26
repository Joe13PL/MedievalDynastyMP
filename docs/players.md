# MDMP: player's guide

An unofficial multiplayer for Medieval Dynasty. **The launcher changes nothing in the game's folder**: it starts the
game through Steam and loads the client (`mdmp_client.dll`) into it. For the start-up it adds one setting to `Game.ini`
to skip the company logos, and then removes it.

The launcher and the server's windows are in Polish; this guide gives the Polish labels with their meaning.

## Before your first game

- Back up your single-player saves (`%LOCALAPPDATA%\Medieval_Dynasty\Saved\SaveGames`). In multiplayer the client
  blocks saving and loading, but a copy does no harm.
- Unpack the whole client package into one folder.
- The program has no paid publisher certificate, so on the first run Windows may show "Windows protected your PC"
  (SmartScreen): "More info" → "Run anyway". Do that only with a package from a source you trust.
- An antivirus may report the loading of a DLL into the game: that is exactly how this client works. Run only packages
  from a place you trust, and compare the package's SHA-256 sum with the one given at the download.

## Playing

Close the game if it is running, then start **`mdmp_launcher_gui.exe`**:

**Updates:** the launcher updates itself only when the publisher of your version runs an update feed (there is then an
`aktualizacje.txt` beside the launcher). The original project is no longer developed and runs no feed: newer versions,
if any appear, come from whoever publishes them. Unpack the package into an ordinary folder (not `Program Files`).

1. Choose a server. The **Serwery** (Servers) tab shows the servers from the package (`servers.txt`), those from the
   public list (when the publisher runs one), favourites and recently played, with the number of players and the ping.
   A green mark: running; red: not answering; yellow: a different version or a different key. A new address is typed
   in the **Po adresie** (By address) tab.
2. Type a **nick** and press **Graj** (Play). The game starts through Steam, and the box at the bottom shows what the
   launcher is doing.

The **Dane** (Data) tab shows and removes the window files downloaded from servers. The launcher keeps your nick,
favourites and recent servers beside itself in `launcher.ini`.

The game enters the server by itself, skipping the videos. The server shows the login and the character.

**Without the window** (or when the window does not work) there is a console launcher:

```
mdmp_launcher.exe --server ADDRESS:PORT --name YourNick
```

You can also write this into `launcher.cfg` beside the launcher (`server=...` and `name=...`) and start it with a
double click.

- **F10** hides and restores the server's windows (an emergency exit).
- After entering a multiplayer world the client **stays in the game until it is closed**. To play solo or to connect
  again, close the game and start it anew.
- The first connection remembers the server's key (the launcher with a window says whether the key matches). If the
  client later says this is not the same server, do not connect until the owner confirms they changed it.
- The client's log: `%LOCALAPPDATA%\MDMP\client.log`.

## What you can do on a Roleplay server

You create your account and character in the server's windows. `/pomoc` (help) in the chat shows the commands.

| Key | What |
|---|---|
| **T** | chat (`/me`, `/do`, shouting and whispering: `/pomoc`) |
| **E** | use: gathering (sticks, stones, plants; trees with an axe, rocks with a pickaxe), butchering hunted animals (with a knife), workshops, chests, beds, merchant, bank, well |
| **I** | inventory: eating and drinking, clothes, taking into the hand, quick slots, giving and dropping things |
| **1–8** | quick slots (the bar at the bottom): eats, puts on or takes into the hand; you pin the slots in the inventory |
| **Backspace** | interrupts work (gathering, felling, building, field); while working the character stands still |
| **C** | crafting by hand (a stone axe and a wooden hammer to start with) |
| **K** | skills and technologies |
| **left mouse button** | with a weapon in hand: strike (sword, axe, spear, knife and the game's other melee weapons) |
| **right mouse button** | with a weapon in hand: block, facing the blow |
| **B** | building the game's houses and workshops; the **Meble** (Furniture) button: beds, chests, fires, workshops, tables and decorations; the **Pole** (Field) button: marking out a field |

- **Building:** you choose the spot with a ghost of the building (**R** turns, **Enter** places, **Backspace** cancels).
  Then at the site (**E**) you bring the materials, a bit at a time. A hammer is needed. A finished forge, kitchen,
  sewing house and other craft buildings work like workshops: **E** at the building and **Pracuj** (Work).
- **Furniture** is placed with a ghost, looking at where it should stand. Beds, chests and most workshops only in your
  finished house; fires, tables and benches also outdoors. At a bed you can choose to return there after death.
  Furniture can be taken back (the materials return).
- **Household members:** the owner of a building (from the construction site on) invites characters standing nearby
  (up to 10 m) in the building's window (**E** at the sign, **Domownicy** (Household)) and can remove them. Members
  place furniture in the building and open its chests. **Zamknij dla obcych** (Close to strangers) leaves the building
  work and the building's workshop to the owner and the members only.
- The **leather backpack** (at the merchant) is worn on the back and gives 20 kg more carrying capacity.
- **Farming:** **B**, **Pole** (Field), then **Enter** on the first and the second corner (a field from 4 × 4 m; you
  point at the second corner a few metres from where you stand, for a bigger field walk on meanwhile). On a square of
  the field, **E**: ploughing (hoe), with fertiliser in hand fertilising, sowing (a bag and seeds, in the right season),
  harvest (sickle or scythe). The work moves on to the neighbouring squares by itself; walking away stops it. What
  grows and when is shown in the field's window (**E** at the sign in its corner). Harvest ripe crops in the same
  season, or they are lost. A hoe, a bag and a sickle to start with you make by hand (**C**), or you buy the bag at the
  merchant, who also sells grain and seeds.
- **Combat:** take a weapon into your hand (**I** or a quick slot). The server works out hits and damage with the
  game's numbers; armour protects where you wear it, and a block with a weapon takes most of a blow. At zero health the
  character dies.
- **Hunting:** in the woods around Rozstaje there are roe deer, red deer, hares and boars. Roe deer and hares run away
  when you come near; a boar attacks when you come too close or wound it. You butcher a killed animal with **E** with a
  knife in the inventory (the merchant sells a stone knife): meat, a skin or fur, and a skull from red and roe deer.
- **Sitting and gestures:** `/siad` sits on the ground (stand up with Backspace or `/siad` again). `/gest czesc` waves;
  `/gest` alone lists all gestures (pa, dzieki, brawo, tak, nie, taniec and others).
- **What others see:** your work (with your hands, with a tool, at the anvil, loom, furnace and other workshops),
  sitting and gestures, with the game's animations. You do not see these animations on your own character.
- **Not there yet:** bows and fist fighting, wolves and the game's other animals (elk, wisent, bears), talking to NPCs,
  orchards, quests, wall-mounted furniture.

## Reporting bugs

After a bug, **before you start the game again** (a new start overwrites the log), open the launcher, the **Dane**
(Data) tab and press **Zbierz logi** (Collect logs). A `MDMP-zgloszenie-….zip` appears on the desktop with the client's
log, the launcher's journal, the versions and the dates of the game's last crashes. It holds no passwords, typed text
or game saves, and the Windows user name in paths is masked. Attach it to your report and write what happened.

## Game version

The client is tested only with chosen versions of the game. With another one the launcher does not load it and prints
the sum of the game's file. Usually you have to wait for a new MDMP version. You can try anyway (`--any-game`), but the
game may crash.

## Source code and licence

MDMP is open source (AGPL-3.0 with the additions in the `NOTICE` file beside the programs). Source code and the
original project: https://github.com/Joe13PL/MedievalDynastyMP
