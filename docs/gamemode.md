# Roleplay gamemode (`rp`)

An example of a whole game mode, the default in `server.cfg` (`gamemode rp`). All its rules are in Lua
([`server/resources/`](../server/resources)); the C++ server knows nothing about them. There is now login, characters,
returning to the same place, a HUD, chat, needs and death, an inventory, things on the ground, a well, named places,
shared time, [crafting](#crafting), [gathering](#gathering), [building](#building), factions, [money](#money)
(bank, merchant, [trade](#trade) between players), [jobs](#jobs) and [administration](#administration)
([plan](roadmap.md)). Its windows and messages are in Polish; this document gives their labels with the meaning.

**It requires accounts** (`accounts` in `server.cfg` must not be `off`). Characters are in the scripts' database
(`data/game.db`), accounts in the server's separate database (`data/core.db`). Both are worth backing up.

## The player's path

1. The player connects, the game **loads the world at once** and they land in the **lobby**: a dimension of their own,
   where nobody sees them, they see nobody and they cannot reach anything in the world (the server enforces this). The
   lobby is at the map's spawn or wherever `lobbyValley` (`lobbyOxbow`, `lobbyBackwood`) says. There they get the login
   window (it appears when the game finishes loading). **Enter** logs in, „Załóż konto” (Create account) registers (a
   name of 3–24 characters without Polish letters, a password of at least `password_min_length`).
2. After logging in they pick one of their characters (at most 3, the most recently played on top) or create a new one:
   first and last name of 2–16 letters each, Polish ones included. Capitalisation is corrected, and last names differing
   only in it are the same last name. After creating, the [appearance](#appearance-and-name-tag) window opens.
3. The character leaves the lobby where it last was, and a new one (or one last seen on a different map than the
   server's) at the map's spawn (`startValley`, `startOxbow`, `startBackwood`; for Valley it is the new-game start, for
   the others empty, so the game decides).
4. In the world you see the HUD (character, number of players, time, surroundings), the chat, the
   [need bars](#needs-and-death) and the markers of [places](#world).

The position is saved every `saveSeconds` seconds, when the player leaves (also through "Main menu" in the game) and
when the server stops. After a server crash at most the last dozen or so seconds of the way are lost. Only what the
server accepted is saved.

## Appearance and name tag

A new character is made in a creator as in single player: on the right a window in the `kit` style, on the left the
character drawn by the game's own creator, which changes at once (dragging with the mouse turns it). The tabs:
**Ogólne** (General: sex, age, skin tone, complexion, voice), **Kształt** (Shape: face, eyes, nose, mouth, ears),
**Włosy** (Hair: hairstyle, brows, facial hair and their colours), **Oczy** (Eyes: irises, make-up), **Skóra** (Skin:
scars, moles, freckles, lips) and **Ubranie** (Clothes). The camera shows the face or the whole figure, depending on the
tab. „Losuj” (Random) picks everything at once, „Gotowe” (Done) or `Esc` saves.

As in single player, **the face and body are chosen once**. In the world `/wyglad` works like a barber: only hair, brows
and facial hair, and others see the change after „Gotowe”. Whoever leaves the creator before finishing (or has a
character from before this creator) goes through it when picking the character, before entering the world. The choices
are in [`looks.lua`](../server/resources/rp_characters/looks.lua) and only those can be picked; the face ranges were
measured in the game. **Ubranie** (Clothes) is the outfit the character starts in, as in single player: the game's
clothes (a shirt or tunic, trousers, shoes; for a woman also a dress). A new character gets them once, as items in the
[inventory](#inventory), already worn. Later they are changed in the inventory like any clothes. Others see the face,
hairstyle and facial hair from the creator ([what they do not see](lua.md#character-creator)).

The character's first and last name stand above its head, visible from `nametagRange` (15 m; 0 switches it off). A
member of a [faction](#factions) has it in the faction's colour: Straż (Guard) blue, Gildia Kupiecka (Merchants' Guild)
gold, Bractwo Drwali (Woodcutters' Brotherhood) green.

## Movement

`rp_policy` sets the [movement limits](lua.md#movement-checking): with the `sprint` feature 800 cm/s, without it 500,
upwards 1000, downwards 6000. The server pulls back a character that is too fast, and whoever collects `kickAfter` (30)
corrections within a minute is kicked. `setting rp_policy.movement log` only logs (e.g. while picking limits after
switching mounts on).

## Needs and death

In the lower right corner there are three bars: **Zdrowie** (Health), **Sytość** (Food) and **Nawodnienie** (Water)
(0–100). In the world food and water go down (by default over 120 and 90 minutes from full to zero). When one of them is
empty, health drains (from full in 20 minutes, twice as fast with both empty); when both are above half, health comes
back. At zero the character **dies**: it falls where it stood, and a window gives the cause. After `respawnSeconds`
(10 s) the button „Odródź postać” (Respawn) moves it to the map's spawn with health 100 and food and water at least 50.
A character that died and left the server is still dead on return.

A dead character does not speak and cannot use `/me`, `/do`, `/k`, `/sz`; out of character (`/b`, `/o`) one can still
write. Food and water come back with food and drink from the [inventory](#inventory). Food and water are given by the
starter set, other players, the [merchant](#money) and (water) the [well](#world). The times are changed with
`setting rp_needs.hungerMinutes 240` and so on; 0 switches them off.

## Combat

A weapon from the game in hand (a quick slot or „Weź do ręki” (Take in hand) in the inventory) arms the character
(`rp_combat`). Combat goes in **four directions**: the held **left mouse button** takes a swing to the side the mouse
moves to (right: a blow from the right, left: from the left, up: from above, down: a thrust), releasing it strikes. The
**right** button raises the weapon to block on the side the mouse moved to: the opponent's swing is visible, so the block
has to be set against their blow (against a blow from their right, a block on your left). The right button during your
own swing is a feint. Who a blow hits is decided by the server, at the spot where the attacker saw the others
([combat in Lua](lua.md#combat)). How much it takes is computed by `rp_combat` with the game's numbers:

- the weapon's damage (`DT_WeaponDamage`, 0 to 1; an iron sword 0.8) × `damage` (40): a sword takes 32 of 100 health;
- further targets hit by one blow get a part of the previous one (the game's weapon `next`, usually 0.5); at most
  `targets` (3);
- armour (`DT_Armors`) protects against the kind of blow (cut, pierce, blunt) where it is worn: head (the better of
  helmet and hood) 15%, torso 45%, legs 25%, feet 10%, hands 5%; a cuirass (0.6 against cuts) takes 27% off a sword
  blow;
- a blow from above takes 1.2 times more (`overhead`), a thrust 1.1 times (`thrust`);
- a block on the right side, facing the blow, takes away as much as the game says about the hit player's weapon
  (`BlockDamageReduction`, sword 0.95); a blow received without a block interrupts the hit player's swing and blow;
- a hit wears the weapon (`weaponWear`, 1); at health 0 the character dies („zabity przez: …”, killed by).
- it hits [animals](#animals-and-hunting) the same way (without armour and block).

Without the [catalog from the game](#all-the-items-from-the-game) the only weapons are this gamemode's axe and sword, and
only the cuirass protects. A catalog made before this version has no weapons or armour: make it again (step 4).

**This is this gamemode's rule.** The numbers are from the game, but how single player adds them up we do not know.
`setting rp_combat.enabled false` switches combat off, `swingMs` (900) is the shortest gap between blows, `windupMs`
(350) the shortest swing, and `strikeMs` (250) the time from releasing the button to the hit.

### Bow

A bow from the game (`Bow`; the catalog adds the short, long and recurve ones) in hand arms the character for shooting:
**the held left button draws the bow**, releasing it looses an arrow in the direction the camera looks (also up and
down). It takes the arrow from the inventory (stone and iron are in the gamemode's catalog, bronze and copper in the
[catalog from the game](#all-the-items-from-the-game); poisoned ones are not counted yet, because the game's poison has
not been worked out; `/daj` gives them, no merchant sells them); without arrows you cannot shoot: „Nie masz strzał.”
(You have no arrows.). The arrow flies in an arc (gravity 980 cm/s²), its path is computed by the **server**, and others
see it as the game's arrow model, which sticks into what it hit and disappears after 10 seconds. The right button does
nothing with a bow (you cannot block with a bow).

- Strength depends on the draw: below `drawMinMs` (350) the arrow does not leave, a full draw is `drawMs` (1200). The
  speed is `arrowSpeed` (4500 cm/s) × strength, so a weakly drawn bow reaches less far and hits weaker.
- Damage: the game's bow damage (`DT_WeaponDamage`: 0.2 / 0.4 / 0.3) × `arrowDamage` (150) × strength × the arrow's
  multiplier (stone 1, iron 1.4, bronze 1.25, copper 1.15); armour protects as against a piercing blow, an arrow taken
  on a block (a weapon in block, facing the shooter) takes only `arrowBlock` (0.5) of what it would take.
- The gap between shots is `shotMs` (1200). An arrow hits players, [animals](#animals-and-hunting) and horses.

### Horse

The `rp_riding` resource: `/kon` calls the player's horse (it stands where it was left, and when farther than
`callRange` it appears beside them) and **mounts** it when it stands within 4 m; `/kon` or `/zsiadz` dismounts. The
rider **sits on the horse in other players' games** (the game's rider animations, as fast as the horse: standing, walk,
trot, gallop), and the horse goes where the rider does (`mountPlayer`, `getPlayerMount`,
[Lua](lua.md#horses-and-arrows)).

- **The game's horse under your own rider:** the rider's client makes a horse of the game (`SpawnHusbandryAnimal` at the
  world's nearest building), mounts it through the native path of the riding plugin (the controller's
  `BeginMountingActor`) and rides it from the keyboard (W, A, S, D, mouse, the game's gallop): the camera and hands are
  the rider's, and the position sent to the server is the horse's. The server's horse (seen by others) goes where the
  rider does; it is not drawn for the rider. From the saddle one fights with sword and bow: in first person the bow is
  drawn with the same game animation as on foot, in third person the torso turns with the camera, and the arrow flies
  from the string towards the crosshair. Dismounting (`/kon`, `/zsiadz` or the game's dismount key, X) takes the horse
  out of the game. Written up in [plan-v2](plan-v2.md#jazda-z-gry-badania-2026-12-11-i-12). The rider is checked by the
  server with the limit `ridingSpeed` (1300 cm/s by default; the game's horse gallops at 1076), after dismounting the
  usual limits return.
- **The camera on horseback:** as on foot: the mouse looks around, **P** switches between first and third person. The
  horse is turned with A and D, and W leads it straight on, regardless of where the rider looks.
- **Sword from the horse (first and third person):** a swing on press, the blow on release, block on the right button;
  the direction from the mouse movement: from the left, from the right or a thrust (no blow from above), and the
  direction indicator on screen highlights the chosen one. The cuts are diagonal: from the right from up right down to
  the left, from the left mirrored; seen from outside the torso twists and bends with the cut. Between blows the sword
  hangs low at the side. Other players see the same cuts, thrust and block on the rider. The rider's own blows and shots
  pass by their own horse. After dismounting the client switches the character's movement and camera back on (otherwise
  the character stands still and P does not go into third person).
- **A blow from the horse:** the swing and blow work as on foot. Strength grows with the speed at which rider and target
  pass or rush at each other: at a gallop (`GALLOP` 700 cm/s) by `rideBonus` (0.5), at most one and a half times that;
  someone riding alongside at the same pace gets nothing extra. The blade reaches past the horse's side: a blow from the
  right 45° further to the right, from the left to the left, and each 40 cm farther than from the ground (server).
- **A shot from the horse:** the same as from the ground, the arrow leaves from a seated height. The draw is shown by
  the hands alone: from the ground the bow is raised by the game's aiming pose (`StartAiming`), from the horse (where
  the rider animation has no weapon poses) in first person the rider's own hands draw it.
- The horse has health (3 × `healthScale`), it can be killed with a blow and an arrow; killed, it throws the rider, lies
  for `carcassMinutes` and disappears. The horse disappears when its owner leaves the game.

**Not there yet:** fist fighting, block stance and flinching on others (only the blow is visible), the blow of female
characters with the villager skeleton, armour wear and the game's combos; the game's bow-drawing animation on other
players (the shooter makes a thrust move). How the draw from the saddle and a sword thrust look on another player has not
been checked in the game.

## Temperature and clothes

Above the bars you see the **air temperature** and, when needed, a warning. The temperature is the game's: a curve for
the season and the kind of day, by the world's time (in summer about 22–35°C, in spring 13–23°C, in autumn 10–20°C, in
winter −5 to 0°C). The [seasons from the game](#all-the-items-from-the-game) (`seasons.json`) are needed; without them
the weather does nothing.

**Clothes** are put on in the [inventory](#inventory) („Załóż” (Put on), „Zdejmij” (Take off)). There are six places:
head, hood with a collar, torso, gloves, legs and shoes; a new thing replaces the old one in the same place. The body
shows the game's clothes as in single player, for yourself (in first person too) and for others; where there is nothing,
the body is bare (a taken-off shirt uncovers the torso). The character starts in the clothes chosen in the
[creator](#appearance-and-name-tag) (`starterClothes`: when the creator chose nothing; empty switches starting clothes off). The
item's details show how it protects **against cold and against heat** (the game's numbers times 100). What is worn stays
in the inventory (takes a slot and weighs), and what is given away, dropped or sold stops being worn. The server
remembers the outfit after leaving and after a restart. A **cuirass** (`cuirass`, the gamemode's own item, e.g.
`/daj <player> cuirass`) has its own model made in Blender: worn, it shows on the character, for yourself and others
([clothes and armour from Blender](clothes.md)). It takes the torso, so it takes off the shirt: under it the body is bare.
A **leather backpack** (`backpack`, at the merchant for 60 coins or `/daj <player> backpack`) is worn on the back (the
**Plecy** (Back) place): it shows on the character, with straps over the shoulders, and while worn the character carries
20 kg more (`holds` in `items.lua`). Taking it off does not remove what is already in the inventory, but nothing more
fits. Model: "Vintage Leather Adventurer's Backpack", Mobashir Tahsin, CC BY 4.0
(`rp_inventory/models/plecak-CREDITS.txt`). The game's backpacks are also worn on the back, but for now without a model
and without extra capacity.

| State | When (without clothes) | Effect |
|---|---|---|
| fine | 15–28°C | nothing |
| cold | below 15°C | food goes down twice as fast |
| freezing | more than 10° below the limit | in addition health drains (from full in 30 minutes); health does not come back |
| hot | above 28°C | water goes down twice as fast |
| heat | more than 10° above the limit | in addition health drains; health does not come back |

Clothing moves both limits: the lower one is 15 − 32 × cold protection, the upper 28 + 5 × heat protection (warm things
and armour have it negative). Summing the warmest things of the game's categories:

| Set | Lower limit | Upper limit |
|---|---|---|
| basic clothes (0.18 / 0.18) | about 9°C | about 29°C |
| simple clothes (0.42 / 0.05) | about 2°C | 28°C |
| winter clothes (0.63 / −0.20) | about −5°C: enough for the whole winter | 27°C |
| warm clothes (1.03 / −0.29) | about −18°C | about 27°C |
| iron armour (0.11 / −0.92) | about 11°C | about 23°C: heat on a summer noon |

**This is this gamemode's rule.** The protection and temperature values are from the game, but the formula single player
uses for how it feels and its effects is unknown. All the numbers are `rp_needs` settings (`comfortLow`, `comfortHigh`,
`coldPerProtection`, `heatPerProtection`, `severeDegrees`, `exposureMinutes`); `temperature` = `false` switches the
weather off.

**Not there yet:** warming and cooling food, rain soaking clothes, a campfire that warms, and a roof over your head.

## Inventory

`I` opens a window with what the character carries, its weight and the number of slots (by default 100 slots and 30 kg);
**Esc** closes it. The categories (Jedzenie (Food), Narzędzia (Tools), Ubrania (Clothes), Surowce (Materials), Różne
(Misc)) are as in the game. On the left are the **places on the body** (head, hood, torso, gloves, legs, feet, back): a
click takes off what is there, or puts on the selected piece of clothing. Below the list are **eight quick slots**, as
in the game: select a thing (food, clothing, a tool and anything that can be held) and click a slot; a click with
nothing selected empties it. A slot remembers the kind of thing (saved in the database, one slot per kind) and is always
visible on the bar at the bottom of the screen, with the count; greyed out when the character has none. The keys **1–8**
use a slot: food and drink are consumed, clothing is put on or taken off, a tool is taken out or put away. During
[work](#work) the slot keys do nothing.

With a thing selected:

- **Użyj** (Use; food and water): one piece disappears, and food or water goes up. Without the
  [catalog from the game](#all-the-items-from-the-game): bread +25 food, apple +8 food and +7 water, a portion of water
  +35 water.
- **Daj** (Give): to someone standing within 3 m, a chosen number of pieces. Both get a chat message. The receiver must
  have room and be able to carry them.
- **Wyrzuć na ziemię** (Drop): the chosen number of pieces lies where the character stands, with a marker. Anyone who
  comes near picks them up with `E` (the whole pile at once). When two reach for one at the same time, one gets it.
- **Weź do ręki / Schowaj** (Take in hand / Put away): the character takes the thing out with the game's animation, and
  others see it in its hand (everything except coins). When the character no longer has it (eats, drops, gives, sells or
  trades it) or dies, the hand is empty. The same after rejoining the server. It is only the picture: the left button
  hits nothing with it.

Every new character gets a starter set once: 3 breads, 2 apples, 3 portions of water and 20 coins. Things stay with the
character after death and after a server restart, and things on the ground stay there after a restart. A dead character
does nothing with them and receives nothing.

### All the items from the game

The gamemode itself knows only a few items (bread, apple, water, wood, torch, axe, coins). It gets **all the game's
items**, recipes, buildings, the world to gather from and the seasons from **catalogs** made from a copy of the game.

**A server from a package has them at once:** `tools\package.bat` makes the catalogs from the `gamedata\` folder (steps
1–3 below, once) and adds them to the server packages (names with `-z-danymi-gry`, "with game data"); after unpacking
everything works, with no further steps. The catalogs are **the game's content**: they are not in the repository, and
such packages are for your own servers, not for public distribution (`tools\package.bat public` makes packages without
them).

Doing it yourself (e.g. after a game update or for another map):

1. Start the game and load any world (names will be in the game's language).
2. `python -I tools\export_data.py gamedata` reads the tables and temperature curves (`_curves.json`) from the running
   game's memory (read only).
3. For [gathering](#gathering): in the game, enter the world of the map the server has, and run
   `python -I tools\export_world.py gamedata valley` (or `oxbow`, `backwood`).
4. `python -I tools\make_items.py gamedata server` writes `server\data\rp_inventory\items.json` (items),
   `server\data\rp_crafting\recipes.json` ([recipes](#crafting)), `server\data\rp_gathering\<map>\` (the world to
   [gather](#gathering) from), `server\data\rp_building\buildings.json` ([buildings](#building)),
   `server\data\rp_furniture\furniture.json` ([furniture](#furniture)), `server\data\rp_farming\crops.json`
   ([crops](#farming)) and `server\data\rp_world\seasons.json` ([seasons and weather](#world)). It also writes
   `server\data\rp_skills\skills.json` ([skills](#skills-and-technologies)). After updating MDMP from a version
   without experience and weather, redo steps 2–4: old catalogs teach nothing and lock nothing, and their clothes
   protect against nothing.
5. Start the server (or `restart rp_inventory`, `restart rp_skills`, `restart rp_crafting`, `restart rp_gathering`,
   `restart rp_building`, `restart rp_furniture`, `restart rp_farming`, `restart rp_world`). In the log: `the game's
   item catalog: ... items`, `the game's recipes: ...`, `the world's catalog of valley: ... layers`, `the game's
   buildings: ...`, `the game's field plants: 9`, `the game's skills: 6` and `the game's seasons: ... kinds of days`.

With the catalog every item has the game's weight, name, description and price, and in addition, as in single player:

- **Food and drink** give food, water and health according to the game (salty food increases thirst). Poisonous things
  (e.g. rot) cannot be eaten: there is no poison yet.
- **Portions:** a waterskin holds 4 sips, buckets 10; after the last one it is empty. The well fills (or tops up) a
  waterskin or a bucket, and without them gives a portion of water.
- **Spoilage:** each season food loses the part of its freshness the game gives (a season is `daysPerSeason` world days,
  3 by default); spoiled food turns into what the game says (e.g. rot), in the pocket too. Days are counted by the
  server while it runs (`dayMinutes`).
- **Tool wear:** tools have the game's durability. A woodcutter's work wears the axe, a guard's watch the torch
  (`woodWear`, `watchWear`, 5 each), the one in hand first; broken ones disappear. How much a single hit wears in single
  player is not established: these numbers are the gamemode's rules.
- **Carrying on the shoulder:** wood (logs) can be taken on the shoulder, one (inventory window: „Weź na ramię” (Take on
  shoulder), „Odłóż z barku” (Put down)), as in The Forest. Others see the log on the shoulder and the character holding
  it with a hand, while walking too. The load stays in the inventory (weighs the same) but takes the hands: nothing can
  be taken in hand, one cannot work (`rp_ui`: gathering, sowing, chopping) or run (`rp_policy`). **One can build**: a
  log on the shoulder is wood from the inventory, so „Dołóż” (Add) and „Buduj” (Build) take it to the site. The wood
  leaving the inventory (dropping, giving, selling, adding to a construction site), death and stopping the resource take
  it off the shoulder. The item has `carry = true` in the catalog.
- The gamemode's bread, apple, wood, torch and axe keep their names, and take the rest from the game. The windows show
  condition, portions and freshness, and the merchant pays accordingly less for worn and stale ones.
- When the game has an item with a name taken by the gamemode (its `torch` beside our `torch`, which is its simple
  torch), it is called `game.torch` here.

[Clothes](#temperature-and-clothes) are worn. Not there yet: effects of potions and alcohol, poison, durability of the
waterskin and bucket themselves (portions count).

The server decides everything ([items](lua.md#items-and-containers)): the window only asks. A meal is saved in the
same transaction that takes the food, so killing the server at a bad moment does not eat bread without the food value.
A pile is a separate container saved in the same transaction that takes the things from the character.

## Crafting

`C` opens **crafting by hand** (in the game: Survival and Handicraft, e.g. a stone axe). The rest is made in
**workshops**: at the marker „[E] Pracuj: *name*” (Work). The window shows categories, recipes (a dot: you have
everything), ingredients (how much you have and need), the tool and the time. You give the number of pieces (up to
`maxBatch`, 20).

**The recipes are the game's** (with the [catalog](#all-the-items-from-the-game); without it there is nothing to make):
ingredients, result, time per piece, the kind of tool and how much of its durability a piece takes. Which categories a
workshop has is also the game's (read from the settings of its workshops, version 2.7.0.5; `workshops` in
`recipes.lua`).

**The server computes everything.** The client only asks for a recipe and a number of pieces. The server checks whether
it is a recipe of this place, whether the character lives and is at the workshop, and whether it has what is needed.
Then it measures the time. Each piece is a separate **transaction** after its time: the ingredients disappear, the tool
wears and the result appears, or nothing happens (e.g. when it does not fit). The time of the next piece starts only
when there is everything for it.

- Spoiled ingredients and tools do not count. Usually the oldest go first.
- An ingredient with portions (water in a bucket) goes by portions, from the opened one first. After the last an empty
  vessel remains. **An assumption:** "1" in the game's recipe is one portion here; how single player counts it is not
  confirmed.
- Tool: first the one in hand, then the most worn. A broken one leaves what the game says.
- Work is interrupted by „Przerwij” (Stop), closing the window, death and walking away: farther than `workshopRange`
  (4 m) from the workshop, and for work by hand farther than `handRange` (3 m) from where it started (checked when a
  piece's time passes).

**Workshops are placed by the server owner** in the setting `workshopsValley` (`workshopsOxbow`, `workshopsBackwood`):
`kind x y z; ...`, where `/pozycja` shows `x y z`. In Valley four stand at the spawn by default: a workbench, a fire, a
bread oven and a tailoring table. Kinds: `smithy` (workbench), `anvil`, `forge`, `campfire`, `cauldron`, `stove`,
`salting`, `drying`, `quern`, `millstone`, `threshing`, `barn`, `spinning`, `loom`, `tailoring`, `carpenter`,
`woodworking`, `pottery`, `hunting`, `fishing`, `herbalist`, `brewing`, `juice`, `wine`, `well`.

**Locked recipes** are those the game locks behind technology (e.g. most clothes). They are on the list marked
„(schemat)” (blueprint). To make them you need as many [technology points](#skills-and-technologies) as the game
says, and **buy the blueprint** for its price in coins („Kup schemat”, Buy blueprint). The coins disappear and go into
the ledger in the same transaction that saves the blueprint. A bought one stays with the character. The setting `locks`
= `false` switches the locks off.

**Unlike single player:** a workshop is a marker in the world, not furniture built by a player (building is N8). There
are no work animations.

## Skills and technologies

`K` shows six **skills** (Wydobycie (Extraction), Łowiectwo (Hunting), Rolnictwo (Farming), Dyplomacja (Diplomacy),
Przetrwanie (Survival), Produkcja (Production)) with level and experience, and **technology points** of four kinds
(Budownictwo (Building), Przetrwanie (Survival), Rolnictwo (Farming), Produkcja (Production)).

- **For what:** for every piece made in [crafting](#crafting) and for [gathering](#gathering), as much as the game
  gives for the recipe and world layer. Gathering by hand teaches Survival (2), mining and felling Extraction (deposit
  2, tree 6–10 for the whole: felling, limbing and cutting at once).
- The reward is saved **in the same transaction** as what the work gives: without the item there is no experience.
- **Levels:** thresholds and names are the game's (`skills.json`; without it, own ones, 100 more per level). Assumed:
  the game's number is the experience needed for that one level, counted from zero after the previous one; not checked
  in single player. The chat announces a new level.
- The setting `rate` multiplies experience and points (e.g. 5 for a server where it should go faster).
- **Levels give nothing yet:** single player's skill trees are not there yet. Hunting, Farming and Diplomacy grow only
  from a few recipes, because hunting and talking are not there yet; Farming grows from
  [field work](#farming). The gamemode's jobs (courier, woodcutter, guard) teach nothing.

## Work

Every work that takes time (gathering, felling and mining, building, field, the woodcutter's wood) shows a **bar in the
bottom middle** with what the character is doing and how many seconds are left. For that time the character **stands**:
it does not walk or jump, but looks around. **Backspace** stops. When felling, mining and doing the woodcutter's wood the
character holds a tool in hand and **swings it as in the game** (the same blow and sound). Whoever does the work watches
the time and rules on their side (the server); `rp_ui` provides only the bar and immobilisation:
`exports.rp_ui:startWork(player, kind, caption, seconds [, swings [, with_load [, activity]]])` (`false` while work of
another kind goes on or the character has something on the shoulder and `with_load` is not `true`; building passes
`true`), `endWork(player, kind)`, and Backspace is the event `rp:workCancelled` (`source` the player, argument kind).
`activity` is what [others see](#activities-seen-by-others): without it a swing of the tool when `swings`,
otherwise work with the hands; `false` nothing. Stopping `rp_ui` releases everyone.

## Activities seen by others

Others see what a character does with an animation from the game itself (third person). The server sends only the
activity's name ([`setPlayerActivity`](lua-reference.md#appearance-name-tag-item-in-hand-creator)); which animations those
are the client knows ([`shared/activities.h`](../shared/activities.h)).

- **Work:** gathering by hand is work with the hands (`craft`), felling and mining is a swing of the tool from the hand
  (`swing`). When building, a character with a hammer in hand swings it, without one works with the hands. In
  [crafting](#crafting) each workshop has its own animation: anvil, forge with bellows, cauldron, fire, oven, loom,
  spinning wheel, tailoring table, quern, threshing, carpentry, wicker, pottery, herbalist, brewery, well (the rest: work
  with the hands).
- **`/siad`** sits the character on the ground; Backspace or `/siad` again stands it up. One cannot sit down dead, while
  working or with a load on the shoulder. New work stands a sitting character up by itself.
- **`/gest word`** shows one of the game's gestures for 5 seconds (at most one a second): `czesc`, `pa`, `dzieki`,
  `brawo`, `dobrze`, `tak`, `nie`, `przepraszam`, `pomocy`, `tutaj`, `zamna`, `chron`, `czekaj`, `zejdz`, `atak`,
  `walcz`, `ranny`, `glodny`, `pic`, `ladnie`, `kocham`, `kamien`, `papier`, `nozyce`, `psiakrew`, `taniec`, `szal`,
  `kura`, `akuku` (Polish letters and capitals do not matter). `/gest` alone lists them.
- **`/czynnosc name`** (permission `rp.activity`, the admin has it) shows any activity from the list on your own
  character, to see how it looks on others; `/czynnosc` alone takes it off.

A lasting activity (work, sitting, sleep, dancing) plays in a loop while the character stands. When the character walks,
the walk is seen, and after stopping the activity returns. Sleep first lies down, then lies. A gesture and a hit (`hurt`)
play once. Checked in the game on the bot's character: work with the hands, anvil, sleep, woodcutter, hit, dancing,
sitting, waving and an axe swing. **A player does not see these animations on their own character** (neither in first
nor in third person): only other characters show them.

Keys: `swing` (the tool in hand), `craft`, `cook`, `campfire`, `stove`, `forge`, `anvil`, `tailor`, `loom`, `spin`,
`thresh`, `quern`, `carpenter`, `wicker`, `pottery`, `brew`, `herbs`, `well`, `lumberjack`, `sit_ground` (on the
ground), `sit` (on a stool), `sleep`, `hurt`, and the gestures `emote_thanks`, `emote_goodjob`, `emote_bravo`,
`emote_lovely`, `emote_love`, `emote_sorry`, `emote_hello`, `emote_goodbye`, `emote_help`, `emote_here`, `emote_follow`,
`emote_protect`, `emote_stay`, `emote_aside`, `emote_attack`, `emote_fight`, `emote_yes`, `emote_no`, `emote_hurt`,
`emote_hungry`, `emote_thirsty`, `emote_rock`, `emote_paper`, `emote_scissors`, `emote_damn`, `emote_party`,
`emote_partyhard`, `emote_chicken`, `emote_peekaboo`. New keys need a new client (protocol 19).

## Gathering

When a player looks closely at a stick, stone, mushroom, herb, berry bush, sapling, tree or rock (within `reach`, 3 m),
they see „[E] Zbierz: *name*” (Gather), „[E] Zetnij: *tree*” (Fell) or „[E] Wydobywaj: Skała” (Mine: Rock). With the
[world catalog from the game](#all-the-items-from-the-game); without it there is nothing to gather.

- **By hand** (sticks, stones, mushrooms, herbs, berries, saplings): `pickSeconds` (2 s). What and how much it gives, as
  the game says, for the [world's season](#world); what is not there this season cannot be gathered. The setting
  `season` (`auto`) lets you pin it to one season (`spring`, `summer`, `autumn`, `winter`).
- **Tree:** an **axe** is needed (the one in hand first), `fellSeconds` (12 s); it wears it by `fellWear` (10). The
  character takes it in hand and chops, and the felled tree **falls over** (everyone nearby sees it) and soon
  disappears. Branches, feathers, bark and saplings are received at once, and the **logs lie beside the stump**, each
  separately (they are heavy), to be picked up with `E`.
- **Rock (deposit):** with a **pickaxe**, `mineSeconds` (6 s), stone and limestone; the deposit does not run out, the
  pickaxe wears (`mineWear`).
- For the whole work the character [stands](#work); **Backspace**, death and (if the player's game let them walk off)
  moving farther than `moveAway` (1.5 m) interrupt it. The result, the tool wear and the "gathered" record are **one
  transaction**; when two reach for the same, one gets it.
- **What was gathered disappears for everyone** (also after rejoining and a server restart) and **grows back** after as
  many seasons as the game says (a season = `daysPerSeason` world days from `rp_inventory`): sticks and stones after 3,
  berries and herbs after 1, mushrooms after 4, trees after 7.

**What stands where is known by the server** (the world catalog): the client points at a target and only asks. The server
does nothing for a request about something that is not there. The numbers of logs and branches are the game's; times and
tool wear are the gamemode's rules.

**Unlike single player:** a tree falls after a time, not by the number and place of blows; there is no stump (so no
digging it out with a shovel), no processing of the lying trunk nor carrying logs on the shoulder; gathering by hand has
no animation, and other players do not see the swinging.

## Animals and hunting

In the woods around Rozstaje live **roe deer, red deer, boars and hares** (`rp_hunting`). They are the game's animals,
but not its own AI: each is a server character ([`createNpc`](lua.md#server-characters-npcs)) that everyone sees as the
game's animal ([`setNpcCreature`](lua-reference.md#characters-driven-by-the-server-npcs)). What it does is decided by a script twice a second,
and it walks over the [map's terrain](lua.md#map-terrain) (`walkNpcTo`):

- **grazes** (5–20 s) and **walks** around its spot (up to 18 m from it);
- **roe deer, red deer and hare run** 40–60 m from anyone who comes closer than the game says (`FirstReactionDistance`:
  25 m, hare 15 m; the setting `fear` in per cent); wounded ones always run;
- **a boar tolerates nobody closer than 5 m** nor whoever wounded it: it runs up and **bites** every `biteMs` (2 s); a
  bite takes the game's damage × `bite` (boar 0.35 × 40 = 14 health). It gives up when the target is farther than 40 m,
  dead or 20 s have passed;
- **wolves** hunt people from 15 m (0.25 × 40); by default there are none (`wolves` 0).

**Hunting.** A [weapon](#combat) in hand hits an animal like a person, according to its size (without armour and block).
Health is the game's number × `healthScale` (50): roe deer 65, red deer 80, boar 70, hare 1, so a sword (32) kills a roe
deer in three blows. A dead animal **lies on its side** where it fell; whoever killed it learns hunting (12, as in the
game).

**Butchering.** `E` at a dead one („[E] Oprawić”, Butcher) with a **knife** in the inventory (the one in hand first):
`skinSeconds` (6 s) of [work](#work), the knife wears by `skinWear` (2). It gives what the game says
(`DT_ListOfAnimals`): roe deer 10 meat, 4 skins and a deer skull, red deer 12, 6 and a skull, boar 21 meat and 5 skins,
hare 2 meat and 2 furs, wolf 10 meat and 4 furs; plus hunting (3). The result, knife wear and learning are **one
transaction**; one person butchers at a time. Meat, skin, fur and a stone knife are in the gamemode even without the
[catalog from the game](#all-the-items-from-the-game) (the skull only with it); the merchant sells the knife and buys
what hunting gives.

**How many there are and where.** Each has its spot in a ring `near`–`far` (60–250 m) around `centre` (empty: for the
valley, Rozstaje; for other maps it must be given). Numbers: `does` (6), `bucks` (3), `boars` (3), `hares` (6), `wolves`
(0). An unbutchered one lies `carcassMinutes` (15 min), and `respawnMinutes` (10 min) after it disappears a new one
comes, at least 50 m from people. Changing the settings (other than those of butchering, bites and fear) starts the
herds anew.

**Without the map's terrain there are no animals**: they would not know where one can walk (the server says so in the
log). The terrain is the file `data/terrain/<map>.bin`, made like the
[catalog from the game](#all-the-items-from-the-game) from the owner's copy of the game (`tools/make_items.py`); the
valley's server package has it.

**Unlike single player:** animals have no death or attack animation (a boar bites while running), do not avoid each
other, do not move in herds behind a leader and neither hear nor smell: they see people at a distance. An arrow hits an
animal like a person ([bow](#bow)), and a body cannot be carried.

## Building

**B** opens a list of the game's buildings in groups (houses, workshops, survival, storage, farming and animals), with
what is needed: the game's technology (points only, no blueprint), the materials in total and how much room it takes.
With the [game's building catalog](#all-the-items-from-the-game); without it there is nothing to build.

- **The spot** is chosen with **the game's own building ghost**: it shows in green or red whether the ground allows it
  (with the reason: an obstacle, too uneven ground, water ...). **R** turns, **Enter** places, **Backspace** cancels
  (also **B** again). Placing costs nothing: a **construction site** appears (the foundation only).
- **The server checks** what it knows: technology, the limit of a character's buildings (`maxPerPlayer`, 5) and of the
  server's, the distance from other buildings (`spacing`, 1 m) and [protected places](#resources) (`protectValley`: spawn,
  bank, merchant, well, workshops). **The terrain and world obstacles are judged by the player's game**, because the
  server has no map ([why](protocol.md#buildings-and-furniture)).
- **Trees, stones and plants** under a building disappear for everyone and cannot be gathered while the building stands.
- **Building** piece by piece: **E** at the site opens a window with the parts. First the **foundation and frame**, then
  walls, doors, windows, gables and the roof, each part with the game's materials, a **hammer** and time (`partSeconds`,
  3 s). You must stand at the building; walking away and death interrupt.
- **Materials can be brought a bit at a time** (as in the game): the frame of bigger buildings weighs more than a
  character can carry (up to 38 kg with a capacity of 30 kg). „Dołóż” (Add) leaves at the site what you have of the
  needed things; when the set is complete, „Buduj” (Build) puts up the part. What is put in stays (also after a server
  restart), on demolition it is lost. Each adding and building is **one transaction** (on building also the hammer's
  wear of `hammerWear` and the technology points, `techPerPart`, 2 per part).
- **From nothing:** sticks and stones are gathered by hand (`E`), from them by hand (`C`) a **stone axe**, the axe fells
  trees (wood), and from wood and sticks a **wooden hammer** (`C`). **Boards** are made with the axe at the workbench.
  **Linen cloth** (a stall) is sold by the merchant: without farming it cannot be made.
- **Technology:** as in the game, more expensive buildings require points (building from building and gathering,
  production from crafting, survival from gathering, farming from [field work](#farming)). `farmingTechnology` says
  which points **farm buildings** ask for (farming by default; without fields, e.g. without their catalog, building).
  `technology false` opens everything at once.
- **Anyone can build** (also help others), only the owner or the administration can **demolish** (a button in the window,
  with confirmation, or `/rozbierz`). The materials of a demolished one are lost.
- **Household members**: the owner in the building's window (**E** at the sign, „Domownicy” (Household)) invites
  characters standing nearby (`inviteReach`, 10 m; at most `maxMembers`, 8) and removes them; the invited one gets a
  message. A member places furniture in the building and opens its chests; they do not demolish the building, take
  others' furniture or change the members.
- **„Zamknij dla obcych”** (Close to strangers): in a closed building only the owner, members and administration build
  and work (the building's workshop); „Otwórz dla wszystkich” (Open to all) goes back to normal. Members and closing
  survive a server restart.
- Finished houses have **the game's doors** (they open when you walk into them, also when another player enters).
- **A finished building is a workshop** of what its craftsman makes in the game: **E**, then a button in „Pracuj w tym
  budynku” (Work in this building). Anyone can work in it. The building menu says so when choosing. With the data of
  game 2.7.0.5:

  | Building | Works as |
  |---|---|
  | Smithy | anvil, workbench, furnace |
  | Kitchen | bread oven, cauldron, fire |
  | Sewing house | tailoring table, loom, spinning wheel |
  | Workshop | joiner's table |
  | Woodshed | carpenter's table |
  | Barn | barn table, threshing floor, quern |
  | Windmill | millstone |
  | Tavern | brewer's station, juice press, wine barrel |
  | Well | well sweep |
  | Herbalist's hut | herbalist's table |
  | Fishing hut | fishing hut, drying rack |
  | Hunting lodge | drying rack |

  The assignment is computed from the catalog (the game's production tables: what the building's craftsman makes, and in
  which of the gamemode's workshops those things are made; as few as possible are chosen). Exceptions are in
  `rp_building/names.lua` (`WITHOUT`: the smith's ash is made on a fire, but the smithy is not a kitchen). Crafting works
  in the whole building and up to `buildReach` from it.

**Unlike single player:** there is no animation of hammering or carrying logs; there are no upgrades (higher levels),
wall changes, repairs or destruction yet (buildings do not wear), and ownership means the owner and members,
not the game's residents. The anvil, oven or loom are not seen inside until you
place them as [furniture](#furniture).

## Furniture

**B**, then the **Meble** (Furniture) button: beds, chests, fires and hearths, workshops, tables and seats, light,
decorations. With the [game's furniture catalog](#all-the-items-from-the-game); the menu has only furniture whose
materials can be obtained (gathering, merchant and recipes). Skin and linen thread, like the cloth, are sold by the
merchant: without hunting and farming they cannot be obtained. Workshops that in the game come with a building (anvil,
oven, loom ...) have the gamemode's cost (`rp_furniture/costs.lua`).

- **The spot** is chosen by **the game's own furniture ghost**: it follows your gaze over the ground and floor, in green
  or red. **R** turns, **Enter** places, **Backspace** cancels.
- "Floor" furniture (bed, chest, most workshops) stands only **in your finished building**; fires, tables and benches
  also outdoors; what in the game stands only on the ground, only outdoors (not in [protected places](#resources)).
- **The server checks** materials, technology, the limit (`maxPerPlayer`, 60), reach (`reach`, 7 m), whose building it
  is and whether it is finished. Placing takes the materials in one transaction.
- **Chest** (**E**): a window with your things and the contents; you put in and take out as many pieces as you want. It
  is opened by the owner, in a building also its [members](#building), and the server's staff. `chestCapacity` (150 kg)
  and slots from the catalog.
- **Bed** (**E**, „Tu się odradzam”, Respawn here): after death you return to where you stood then, instead of the map's
  spawn.
- **Workshops** (fire, workbench, anvil, oven, loom ...): **E**, „Pracuj” (Work): that workshop's crafting window.
  Anyone can work, only the owner can take the furniture.
- **Taking back** (**E**, „Zabierz” (Take), with confirmation) returns the materials (`refund`). A chest can only be
  taken empty.
- **A building with furniture inside cannot be demolished** (also `/rozbierz`): furniture first. Staff: `/usunmebel`
  removes the nearest piece of furniture (things from a chest stay in the database).

**Unlike single player:** furniture is not animated yet (no sitting, no sleeping, fire does not warm and gives no light
from the game), **there is no wall-mounted furniture** (shelves, hanging lamps, wall decorations), a chest is not seen
open, and the menu has no decorations from things that cannot be obtained on the server (furs, trophies, iron, copper).

## Farming

On the game's own fields: 2 × 2 m squares, ploughing, fertiliser, sowing, plants growing with the seasons and harvest.
With the [game's crop catalog](#all-the-items-from-the-game) (`rp_farming/crops.json`); without it there is no farming.

- **Marking out:** **B**, then the **Pole** (Field) button. The game's field ghost: **Enter** marks the first corner,
  then the second, **Backspace** cancels. The game lets you point at the second corner a few metres from the character;
  for a bigger field walk on meanwhile. A side from 2 (4 m) to `maxSide` squares (8, that is 16 m), in total up to
  `maxSquares` (36). The field lies along the world's axes. Whether the ground is suitable is judged by the player's game
  (green or red ghost); the server watches the size, limits (`maxPerPlayer` 2, `maxPerServer` 100), the distance from
  other fields, buildings and protected places. One cannot build on a field. Plants and stones under a field disappear,
  as under a building.
- **Work:** stand at a square and press **E**. What it does depends on the square:

  | Square | Work | Needs | Time |
  |---|---|---|---|
  | unploughed | ploughing | hoe | `ploughSeconds` (3 s) |
  | unploughed, fertiliser in hand | fertilising | bag and fertiliser | `fertilizeSeconds` (1 s) |
  | fertilised | ploughing | hoe | 3 s |
  | ploughed | sowing | bag and seeds | `sowSeconds` (1 s) |
  | ripe | harvest | sickle or scythe | `harvestSeconds` (2 s) |

  After one square the work **goes on by itself** to the next ones in reach (`workReach`, 3 m) that ask for the same (in
  sowing with the same seed). Walking away and death interrupt it. The tool wears by `workWear`.
- **What to sow:** what you hold in hand; otherwise what is chosen in the field's window; otherwise the only seed you
  have for this season. When you have several, the window itself asks you to choose. Seeds per square: `seedsPerSquare`
  (1).
- **The field's window** (**E** at the sign in the field's corner): the farmer, the size, what is in how many squares,
  your seeds with their sowing and harvest seasons and **Usuń pole** (Remove field; the owner or administration, with
  confirmation; what grows is lost).
- **Growing:** by one stage with every season of the [world](#world), by the game's plan. Ripe crops must be harvested
  in that season: a season later they wither and the square goes back to unploughed. Harvest: the game's amounts, with
  fertiliser `fertilizerBonus` (50%) more.

  | Crop | Sown in | Harvested in |
  |---|---|---|
  | Wheat | spring; autumn | autumn; summer |
  | Oats | spring | autumn |
  | Rye | autumn | spring |
  | Flax, onion | spring | summer |
  | Beetroot, poppy | spring | autumn |
  | Cabbage | spring; summer | summer; autumn |
  | Carrot | spring; winter | autumn; summer |

- **Seeds and tools:** the merchant sells a simple bag, fertiliser, grain and seeds and buys crops. A wooden hoe, a
  simple bag and a stone sickle can also be made by hand. Vegetables sometimes give a seed at harvest; grain is made
  from crops on the threshing floor (Barn).
- **Only the owner works** (`anyoneWorks true` lets anyone). Every square teaches Farming (`skillPerWork`, 1 experience;
  `techPerWork`, 0.5 technology points).
- The server keeps fields and what is in them in the database; everyone sees the same, after a restart too. Work, seeds,
  tool wear and the new state of the square are **one transaction**.

**Unlike single player:** there is no animation or "show" work (a square changes after a time), no orchards or hops, the
ground does not lose fertility and there is no crop rotation, and the game's tools (hoe, bag) are not used with the
mouse, only with the **E** key.

## World

- **Time** is one for everyone and flows: by default a day lasts 48 real minutes (`dayMinutes`), a new world starts at
  8:00. The time is shown on the HUD, and the game's sky matches it. The server saves the time every minute and on
  stopping.
- **Well** (in Valley a few steps from the spawn): „[E] Nabierz wody” (Draw water) fills a waterskin or bucket (with the
  [catalog from the game](#all-the-items-from-the-game)), and without them gives a portion of water, every `wellSeconds`
  seconds.
- **Days:** the server counts world days while it runs; food freshness, regrowth and the calendar depend on them.
- **Seasons:** spring, summer, autumn and winter, each `daysPerSeason` days (an `rp_inventory` setting, 3 by default),
  then the next year. Every player's game shows the world's season (snow, autumn leaves, mushrooms), and the HUD e.g.
  „Jesień, dzień 2 · rok 1 · deszcz” (Autumn, day 2 · year 1 · rain). The season also changes what
  [gathering](#gathering) gives. The administration moves it with `/pora` (to the first day of the nearest such season).
- **Weather:** every day the server draws a kind of day from those the game has for this season (10 per season), with
  its probabilities and from the year the game allows them. The result is saved, so a restart does not change it, and it
  is the same for everyone. Without `seasons.json` (the [catalog from the game](#all-the-items-from-the-game)) seasons
  change, but every day is the first one, without rain.
- **Temperature:** depends on the season, kind of day and hour; it acts on characters
  ([clothes](#temperature-and-clothes)).
- **Named places:** the HUD shows „Okolica: …” (Surroundings; in Valley „Rozstaje” around the spawn).
- Places are in the `rp_world` settings for each map separately; Oxbow and Backwood have none yet.

## Money

Cash is **coins in the inventory** (the item `coin`): they can be dropped, given or traded like anything else. The places
in Valley (a few to a dozen or so metres from the spawn, `E`):

- **Bank:** deposit and withdrawal, a transfer to a first and last name (also to someone not on the server), recent
  operations, and for a faction member the **treasury**: everyone pays in, only the leader pays out.
- **Merchant** sells bread (6), apples (3), portions of water (2), wood (8), torches (4) and axes (15), and buys wood
  (4), bread (2), apples (1), torches (1) and axes (6). He buys cheaper than he sells, so nothing can be earned by trading
  with him.

The window closes when the character walks away (more than 4.5 m) or dies. The server checks this on every request.

**The money ledger.** Every coin that comes into being (starter set, pay for work, selling to the merchant, `/daj`) or
disappears (buying from the merchant) goes into the `rp_ledger` table **in the same transaction**. So always:

> cash in all containers (on the ground too) + all bank accounts = the sum of the ledger.

`/salda` checks it live, and every `auditMinutes` the server checks by itself and logs a difference if one arose. A
resource that creates or destroys coins **must** add
`exports.rp_inventory:ledgerStatement(kind, amount, character, description)` to the transaction, otherwise `/salda` will
show it. On a world from before this stage the first run records the coins found as "opening" (once only).

## Trade

Two characters standing side by side (up to 4 m): `/handel number` (`/gracze` shows the numbers), the other `/handel
tak` (yes) or `/handel nie` (no). Each side adds things from their inventory (coins too), then both click **Gotowe**
(Ready), and finally **Akceptuję wymianę** (Accept the trade).

- **Every change of an offer withdraws both sides' consent.** The buttons count only for the offer the window was just
  showing, so it cannot be swapped at the last moment.
- A trade is **one transaction**: it happens whole or not at all (e.g. when someone would lack room or carrying
  capacity, or something got eaten meanwhile).
- When something from an offer disappears from the inventory, the offer shrinks and must be confirmed anew.
- Walking away, death, leaving the server, `Esc` and `tradeSeconds` (5 min) end the trade without an exchange.
- Successful trades are recorded in the `rp_trades` table.

## Factions

Straż (`straz`, the Guard), Gildia Kupiecka (`kupcy`, the Merchants' Guild) and Bractwo Drwali (`drwale`, the
Woodcutters' Brotherhood), each with three ranks ([`factions.lua`](../server/resources/rp_factions/factions.lua)). A
character belongs to at most one; the highest rank leads. The first leader is set by the administration
(`/ustawfrakcje number straz`).

| Command | Who | What it does |
|---|---|---|
| `/frakcje`, `/frakcja` | anyone | list of factions; your rank and members in the world |
| `/f text` | member | faction chat (a living character, not muted) |
| `/zapros number` | leader | invitation; valid for `inviteSeconds` (60 s) |
| `/dolacz`, `/opusc` | invited, member | join, leave |
| `/awansuj number`, `/zdegraduj number` | leader | promote, demote only those below, at most up to the rank under their own |
| `/wydal number` | leader | removal from the faction |

A member's name tag above the head has the [faction's colour](#appearance-and-name-tag). Membership stays after a restart. Only
characters in the world can be managed.

## Jobs

One task at a time; the HUD and `/praca` show it, and `/praca stop` drops it. After a task of a job you must wait
`cooldownSeconds` (30 s) for the same one, also after rejoining the server.

| Job | Where | What to do | Pay |
|---|---|---|---|
| courier | "Courier board" | carry a parcel to the given place within 3 minutes (`E` at the place) | 8 coins + 1 for every 2 m from the board |
| messenger | "Herald" | visit all places in the given order within 5 minutes | 20 coins + 1 for every 3 m of the route |
| woodcutter | "Woodyard" | stay at the woodyard for 15 s (axe in hand) | 3 wood (the merchant buys it) |
| guard (Straż only) | "Post" | stay at the post for 60 s (torch in hand) | 12 coins |

Leaving timed work interrupts it, and death interrupts every task. Whether a player is close enough to a place is checked
by the server. When the pay for a parcel does not fit, the task waits to be handed in again.

## Administration

The administration is accounts in the groups **`moderator`** and **`admin`**. The first admin is given in the server's
console: `group Account add admin`. The groups get their [permissions](lua.md#accounts-permissions-bans) at the first start
(later the console or `/uprawnienie` changes them):

- **moderator:** panel, kicking, muting, bans up to `modBanMinutes` (a week), teleport, healing, announcements, journal
  and money checks;
- **admin:** everything (`rp.*`), also longer and permanent bans, bans of accounts not on the server, lifting bans, IP
  bans, items and money, factions, groups and permissions, the spawn point and time.

**Nobody acts on someone equal or higher** (a moderator cannot touch a moderator or an admin). `F4` or `/admin` opens the
panel: player list, teleport, healing, muting, kicking, ban and the last journal entries. The panel and the commands
check permissions at every use. Every action goes into `rp_admin_log` and into the server's log.

| Command | Does |
|---|---|
| `/kick number reason`, `/ban number\|account minutes reason` (0 = forever), `/banip number minutes reason` | kicks, bans |
| `/unban account\|address`, `/bany` | lifts a ban, shows bans |
| `/mute number minutes [reason]`, `/unmute number` | mute (chat, `/me`, `/f` and the rest); stays after a restart |
| `/tp number`, `/tp x y z`, `/tphere number`, `/pozycja` | teleport (the living only) and your position |
| `/heal [number]`, `/ozyw number` | full health and needs; bringing back a dead character |
| `/daj number item amount`, `/ustawfrakcje number faction\|brak [rank]` | things and coins (in the ledger); faction (`brak` = none) |
| `/przedmiot part of name` | item names for `/daj` (with the catalog there are over 600) |
| `/grupa account dodaj\|usun group`, `/uprawnienie group [name dodaj\|usun]` | groups and permissions (`dodaj` = add, `usun` = remove) |
| `/punktstartu` | new and respawned characters start where you stand (on this map, after a restart too) |
| `/czas hour [minute]`, `/ogloszenie text` | world time; a message to everyone |
| `/pora wiosna\|lato\|jesien\|zima` | moves the world to the first day of that season (spring, summer, autumn, winter; permission `admin.world`) |
| `/rozbierz` | removes the nearest building within 20 m (permission `admin.buildings`) |
| `/dziennik`, `/salda` | last journal entries; money check |

## Chat

`T` opens the input line, **Enter** sends, **Esc** closes. While the line is open the game gets no keys or mouse.

| Command | Who sees | How it looks |
|---|---|---|
| (plain text) | within `sayRange` (20 m) | `Jan Kowalski mówi: …` (says) |
| `/k text` | `shoutRange` (60 m) | `Jan Kowalski krzyczy: …` (shouts) |
| `/sz text` | `whisperRange` (3 m) | `Jan Kowalski szepcze: …` (whispers) |
| `/me action` | `actionRange` (20 m) | `* Jan Kowalski …` |
| `/do description` | `actionRange` | `* … (( Jan Kowalski ))` |
| `/b text` | `sayRange` | `(( Jan Kowalski: … ))` (out of character) |
| `/o text` | everyone | `(( OOC Jan Kowalski: … ))` |
| `/gracze` | the asker only | characters in the world and their numbers |
| `/wyglad` | the asker only | [barber](#appearance-and-name-tag) |
| `/pomoc` | the asker only | list of commands |

The faction, trade, job and administration commands are described in their sections; `/pomoc` shows them too. The chat is
only for players with a character in the world. A message has at most 200 characters; the server does not let through
more than `floodMessages` (5) in 5 seconds.

**Your own commands:** any resource calls `addCommandHandler("name", function)`. The chat passes everything that starts
with `/` to [`executeCommand`](lua.md#entering-the-world-and-client-rules), so a new command works at once.

## Resources

| Resource | Does | Settings (`meta.xml`) |
|---|---|---|
| `rp` | the gamemode: switches on the others through `<include>` | |
| `rp_policy` | players' [game features](lua.md#game-features) and [movement](#movement) | `features` (by default `sprint`), `movement`, `walkSpeed`, `sprintSpeed`, `riseSpeed`, `fallSpeed`, `kickAfter` |
| `rp_auth` | login and registration window; the script never sees passwords | |
| `rp_characters` | characters, their appearance and name tag, entering the world, saving the position | `maxCharacters` (1–3), `saveSeconds` (5–600), `nametagRange` (cm), `startValley`, `startOxbow`, `startBackwood`; appearance in `looks.lua` |
| `rp_ui` | HUD and the [work bar](#work) | `title` |
| `rp_needs` | health, food, water, [weather](#temperature-and-clothes), death and respawn | `hungerMinutes`, `thirstMinutes`, `starveMinutes`, `regenMinutes`, `respawnSeconds`, `saveSeconds`, `temperature`, `comfortLow`, `comfortHigh`, `coldPerProtection`, `heatPerProtection`, `severeDegrees`, `exposureMinutes` |
| `rp_inventory` | inventory: places on the body, quick slots, eating, drinking, portions, spoilage, tools, handing over, things on the ground and in hand; [catalog from the game](#all-the-items-from-the-game) | `slots`, `capacity` (kg), `giveRange` (cm), `maxPiles`, `daysPerSeason`, `spoilSeconds`, `starterKit` (`item:amount ...`), `starterClothes` (`item ...`) |
| `rp_combat` | [combat](#combat): four directions, [bow](#bow), weapon in hand, armour, block, death | `enabled`, `damage`, `swingMs`, `windupMs`, `strikeMs`, `overhead`, `thrust`, `targets`, `weaponWear`, `rideBonus`, `arrowSpeed`, `drawMs`, `drawMinMs`, `shotMs`, `arrowDamage`, `arrowBlock` |
| `rp_skills` | [skills and technologies](#skills-and-technologies), the `K` window, bought blueprints | `rate` |
| `rp_crafting` | [crafting](#crafting): the game's recipes, by hand and in workshops | `workshopsValley` (`kind x y z; ...`, likewise for `Oxbow`, `Backwood`), `workshopRange`, `handRange` (cm), `maxBatch`, `locks` |
| `rp_gathering` | [gathering](#gathering) what grows and lies in the game's world | `season`, `pickSeconds`, `fellSeconds`, `mineSeconds`, `fellWear`, `mineWear`, `reach`, `moveAway` (cm) |
| `rp_hunting` | [animals and hunting](#animals-and-hunting): roe deer, red deer, boars, hares, butchering with a knife | `enabled`, `centre` (`x y`), `near`, `far` (cm), `does`, `bucks`, `boars`, `hares`, `wolves`, `healthScale`, `bite`, `biteMs`, `fear` (%), `respawnMinutes`, `carcassMinutes`, `skinSeconds`, `skinWear`, `reach`, `moveAway` (cm) |
| `rp_riding` | [horse](#horse): `/kon`, `/zsiadz`, a rider on a horse, a horse dies from a blow and an arrow | `enabled`, `callRange` (cm), `healthScale`, `carcassMinutes`, `ridingSpeed` (cm/s) |
| `rp_building` | [building](#building): the game's buildings, the `B` window, construction sites; names and groups in `names.lua` | `technology`, `farmingTechnology`, `maxPerPlayer`, `maxPerServer`, `partSeconds`, `hammerWear`, `techPerPart`, `spacing` (cm), `buildReach` (cm, 500), `inviteReach` (cm, 1000), `maxMembers` (8), `protectValley` (`x y radius; ...`, likewise for `Oxbow`, `Backwood`) |
| `rp_furniture` | the game's [furniture](#furniture): placing, chests, beds, workshops; costs in `costs.lua` | `technology`, `farmingTechnology`, `maxPerPlayer`, `maxPerServer`, `reach`, `spacing` (cm), `refund`, `chestCapacity` (kg) |
| `rp_farming` | [farming](#farming): the game's fields, ploughing, sowing, growth, harvest | `maxSide`, `maxSquares`, `maxPerPlayer`, `maxPerServer`, `anyoneWorks`, `ploughSeconds`, `fertilizeSeconds`, `sowSeconds`, `harvestSeconds`, `workWear`, `seedsPerSquare`, `fertilizerPerSquare`, `fertilizerBonus`, `skillPerWork`, `techPerWork`, `workReach` (cm) |
| `rp_mapa` | the [server's map](mapy.md) from the map editor: the game's buildings and furniture, clearing, spawn, places, building bans, markers; `/mapa` | `file`, `setStart` |
| `rp_world` | time, [seasons and weather](#world), named places, well | `dayMinutes`, `startHour`, `wellSeconds`, `wellValley` (`x y z`), `placeValley` (`x y z radius name`) and likewise for `Oxbow`, `Backwood` |
| `rp_factions` | factions and ranks | `inviteSeconds`; factions in `factions.lua` |
| `rp_economy` | bank, merchant, trade, ledger | `bankValley`, `shopValley` (`x y z`, likewise for `Oxbow`, `Backwood`), `tradeRange` (cm), `tradeSeconds`, `auditMinutes`; prices in `shop.lua` |
| `rp_jobs` | jobs (they wear tools: `woodWear`, `watchWear`) | `boardValley`, `heraldValley`, `woodyardValley`, `watchValley` (`x y z`), `stopsValley` (`x y z name; ...`), `courierPay`, `courierSeconds`, `messengerPay`, `messengerSeconds`, `woodSeconds`, `woodYield`, `watchSeconds`, `watchPay`, `watchFaction`, `cooldownSeconds` |
| `rp_admin` | panel, penalties, teleport, spawn point, journal | `modBanMinutes` |
| `rp_chat` | chat and commands | `sayRange`, `shoutRange`, `whisperRange`, `actionRange`, `floodMessages` |

Settings are changed in `server.cfg` (`setting rp_policy.features sprint hud`) or in the console (`set`). A change of
`saveSeconds` takes effect after `restart rp_characters`.

The default places of the bank, merchant and jobs in Valley are points a few to a dozen or so metres from the spawn.

**For other resources:** `exports.rp_characters:getCharacterName(player)` returns the name of the character in the world
or `false` (`getCharacterId` its number in the database, `findPlayer(number)` a player by the number from `/gracze`,
`keyOfName(name)` the name as the database compares it, `respawn(player)` moves the character to the map's spawn,
`setStart(map, place)` changes the spawn, `setNametagColor(player, "#rrggbb" | nil)` the name tag's colour); the event
`rp:characterEntered` (`source` is the player, the argument the name) says a character has entered the world.
`exports.rp_chat:notice(player, text [, "faction"|"admin"])` adds a line to their chat, and
`exports.rp_chat:mayTalk(player, kind, text)` asks before your own chat whether it is allowed. The event
`rp:chatMessage` (`source` the player; kind, text) can be vetoed with `cancelEvent(reason)`, which is how muting works,
and in `rp:help` a resource adds its commands to `/pomoc`. `exports.rp_ui:setPlace(player, name)` sets „Okolica: …” on
the HUD, `setTask(player, text)` the task under it, `startWork`/`endWork` the [work bar](#work).
`exports.rp_factions:getFaction(player)` gives `{ key, name, rank, rankName, leader }` or `false`.
`exports.rp_economy:audit(player)` checks the money, `exports.rp_economy:grant(player, amount, who, description)` adds
coins (with a ledger entry). `exports.rp_inventory`: `describeItems()`, `ledgerStatement(...)`, `changed(player)`
(refresh after changing things: the window and the hand), `heldItem(player)` (the item taken in hand or `false`),
`newPile(x, y, z, dimension, item, amount)` and `pileDone(number, ok)` (a thing on the ground made in your own
transaction), `stackState(stack)`, `stackWorth(stack)` (0 = spoiled), `showInHand(player, game_item | false)` (something
in hand for a while, e.g. a work tool). `exports.rp_needs:heal(player)`, `revive(player)`;
`exports.rp_world:setTime(hour, minute)`, `getCalendar()`
(`{ season, seasonName, day, year, worldDay, weather, rain }`), `setSeason("winter")`. A character's inventory is the
container `rp:character:<number from getCharacterId>`: other resources give and take things through
`inventoryTransaction`. `exports.rp_gathering:cover(name, x, y, halfX, halfY, yaw)` hides everything of the game's world
on that rectangle (and it cannot be gathered), `uncover(name)` brings back what nobody gathered;
`exports.rp_building:demolishNear(player)` demolishes the nearest building, and `reserve(owner, areas)` forbids building
on circles `{ x, y, radius }` and rectangles `{ x, y, hx, hy, yaw }` (replaces that owner's areas).
`exports.rp_needs:mealStatement(player, { hunger, thirst })` gives a statement for that transaction, and after it
`exports.rp_needs:ate(player, number, meal)` feeds the character.

**Restarting parts during the game:** `restart rp_chat` (or `rp_ui`, `rp_characters`) recreates the windows and keys for
players who are in the world; the character stays the same (for `rp_characters`: the most recently played). The chat
starts anew.

## The small example: `welcome`

[`welcome`](../server/resources/welcome/main.lua) is the shortest gamemode: it lets you in at once and shows one window
(`F2`). Start it with `gamemode welcome` in `server.cfg` or in the server's console; changing it in the console also stops
the resources that only `rp` switched on. The [`login`](../server/resources/login/main.lua) resource shows accounts
alone beside it.
