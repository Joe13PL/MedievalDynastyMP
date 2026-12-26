# Protocol (version 24)

One ENet packet = one message: a `u8` type and the content, little-endian. Definitions:
[`shared/protocol.h`](../shared/protocol.h). Under ENet everything goes in DTLS 1.2 ([security](security.md)); the largest
ENet datagram is 1200 bytes.

| Channel | Kind | Content |
|---|---|---|
| 0 | reliable, ordered | entry, rules, file list, commands and UI events |
| 1 | unreliable, unordered | player movement and snapshots of the others |
| 2 | reliable, ordered | file data, so that downloading does not hold events up |

## Entry

Whether, when and where a player enters the world is decided by the gamemode. A server without a running gamemode lets
nobody in, and when the gamemode is stopped (a restart is not a stop), it kicks everyone.

| Step | Message | Notes |
|---|---|---|
| 1 | client: `Hello` (magic, protocol version, nick, client version, SHA-256 of the game file or an empty text) | 10 s to send it |
| 2 | server: `Reject` or `Welcome` (identifier, player limit, server name) | after checking the nick and bans, scripts can refuse (`onPlayerConnect`) |
| 3 | server: `Policy` (number, game features **switched on**), client: `PolicyAck` (number, features it cannot switch) | on entry and after every change |
| 4 | server: `Manifest`, client: files, `AssetsReady` | to scripts: `onPlayerReady` |
| 5 | the gamemode's windows (`UiShow`), e.g. login, still in the game's main menu | |
| 6 | server: `EnterWorld` (entry number, map from the list, optionally place and direction) | `spawnPlayer` in Lua |
| 7 | client: `Spawned` (entry number), when the character is in the world at the given place | to scripts: `onPlayerSpawn` |

The client hands `EnterWorld` and UI commands to the program only once it has the files. A map is only a name from the list
(`valley`, `oxbow`, `backwood`); the number the game knows it by is the client's. `Policy` lists features from the list in
[`shared/protocol.h`](../shared/protocol.h) ([description](lua.md#game-features)); everything not there is blocked in the
game for good. A client that cannot switch a feature that is on does not enter the world itself, and after its `PolicyAck`
the server kicks it. The client's acknowledgement **is not proof** (a cheater's client writes what it likes).

`Query` returns `Info` without joining the server (the launcher).

## Movement

Every `Move` carries the **entry number** it belongs to. A position counts in the world only from a player who confirmed
(`Spawned`) the **latest** `EnterWorld`; the server ignores earlier and late states, so after `spawnPlayer` old packets undo
nothing. While a player is not in the world, others do not see them and they get no positions of others. Another map the
client loads in the game through the main menu (this is not leaving the server).

The client sends a state at most every 30 ms (about 30 times a second, in the game: every few frames). `Move` and every
entry in `Snapshot` carry the **time of measurement by the sender's clock**; the server only makes sure it is not more than
2 s ahead of its clock and does not go back. It sends snapshots 30 times a second (`tick_rate`).

### Movement checking

The server accepts only movement the player's limits allow ([`movement.h`](../server/core/movement.h)): horizontally
`speed`, up `rise`, down `fall` (game units, cm/s; by default 800, 1000, 6000). **Only the server's clock** counts: from the
last accepted place the character could have gone as far as the limit allows in that time.

- At most a second of movement can be saved up, and after silence (nothing came) a second plus as long as the silence
  lasted, at most 5 s; this extra works for 750 ms, that is as long as it takes to deliver the delayed packets. So lag
  causes no correction, and the average speed still does not exceed the limit, however the client picks the moments of
  sending.
- A 60 cm slack (e.g. for a step) is given once: it goes into a debt that has to be worked off.
- After `spawnPlayer` with a place the first position has to be by it (300 cm and a second of travel); without a place the
  first position is accepted as it is. Movement after leaving to the menu counts from the last place in the world.
- **Movement past the limit** is not accepted: others do not see it. The server sends `Correct` (a new number, the last
  accepted place and direction), the client places the character there and goes on sending movement with that number. Old
  packets are lost. The next correction comes no sooner than after 500 ms while the client has not answered the previous
  one. A correction **forgives nothing**: counting goes on from the same place.
- A client that does not apply a correction for 10 s is reported to the gamemode (`ignored`), and the correction is sent
  again.
- What happens next is decided by Lua ([`onPlayerMoveViolation`](lua.md#movement-checking)): it can let the movement
  through or remove the player. `movement_check log` in `server.cfg` only writes it down, `off` does not check.
- In `Snapshot` the speed given by a client is cut to the limits.

**What this will not detect:** walking through walls and flying within the limits (the server does not know the world's
geometry), or fast movement all at once within the saved up reserve (e.g. a jump of about 8 m after standing still). The
key "I am on a mount" (flag `0x01`) does not change the limits.

Playback ([`interpolation.h`](../client/core/interpolation.h)):

- a player is drawn on the **sender's** time line, a little in the past, so uneven arrival of packets does not change the
  pace;
- a repeated or older state is skipped (it is only a sign of life);
- the clock difference is set by the fastest of the recent packets, and the reserve is the 95th percentile of gaps between
  states and network swings plus 12 ms (from 60 to 300 ms);
- the reserve changes slowly (playback at most 4% faster or slower);
- when data is missing, movement is extended by at most 100 ms, then the character stands.

Measurement in the game (`python -I tools\measure_motion.py`, a bot with `--follow 1`, the player stands still; the bot
walks around the player, so the trial server has `movement_check off`).

State flags: `0x80` the player has no character in the world now (menu, loading; others stop seeing them), `0x01` the
character is attached to a mount or another carrier.

## Life

`Life` (server) says whether the character is alive. The server sends "dead" after `killPlayer`, and "alive" before the
`EnterWorld` that brings it back. From death to the next `spawnPlayer` the server **does not listen to the movement** of
that player and does not show them to others. The client lays the character down (the game's ragdoll fall), keeps it so and
ignores its walking, and after "alive" stands it up. The server sends no stats (health, hunger ...) to the client: the
gamemode's windows show them. The client has no message that could change them.

## Own character

| Message | Content | Notes |
|---|---|---|
| server: `Frozen` | on, swings (`u8`; swings only when on) | `setPlayerFrozen`: the character stands (does not walk or jump, looks around), and with "swings" hits with the tool in hand, a blow of the game; after every change |
| server: `Carry` | a row of the game's item table (up to 64 bytes; empty: nothing) and a count (`u8`, 1) | `setPlayerCarry`: what your own character carries on the shoulder (logs); after every change |
| server: `Hand` | a row of the game's item table (up to 64 bytes; empty: nothing) | `setPlayerHeldItem`: what your own character is to take into its hand; after every change |
| server: `Wear` | a count (`u8`, 0–4) and that many paths of `.glb` files from the file list (`resource/file.glb`), then the game's clothes (`u8` whether there are any, `u8` count, 0–6, and that many row names) | `setPlayerClothing` and `setPlayerOutfit`: what your own character wears on the body; after every change |

These are commands to the client's game, not proof: freezing does not replace checking on the server's side, and the item in
hand exists in no container.

## Combat

| Message | Content | Notes |
|---|---|---|
| server: `Armed` | armed (`u8`: 0 no, 1 melee weapon, 2 bow, 3 bow without arrows – it cannot be drawn), shortest gap between blows (`u16`, ms, 200–10 000; 0 when not armed), shortest swing (`u16`, ms, 0–3000) | `setPlayerWeapon`: the left mouse button takes a swing and strikes, the right one raises the weapon to block (bow: the left one draws and looses an arrow, there is no block); after every change |
| client: `Swing` | phase (`u8`: 0 swing, 1 blow, 2 feint), direction (`u8`: 0 from the right, 1 from the left, 2 from above, 3 thrust), aiming height (`i16`, tenths of a degree, up positive, to ±900), aiming direction (`i16`, tenths of a degree, ±1800; 32767: where the character looks), where the arrow flies from (3 × `i16`, cm from the character's centre; first 32767: not given) | the server takes no target from the client; a blow goes no sooner than after the shortest swing; height, direction and origin serve only the bow (release of phase 1 looses the arrow); the origin counts only close to the character (up to 2 m sideways, from 1 m lower to 2.5 m higher), otherwise the arrow flies from in front of the face |
| client: `Guard` | raised (`u8`, 0–1), side (`u8`, as direction, as the defender sees it) | holds the weapon to block on this side or lowered it; a block during a swing interrupts the swing |
| server: `PlayerSwing` | player number (`u16`), phase (`u8`: 0 swing, 1 blow, 2 swing interrupted), direction (`u8`) | their character plays the swing or the blow, or lowers the weapon (third person) |
| server: `PlayerGuard` | player number (`u16`), raised (`u8`), side (`u8`) | their character holds the block or lowers it |
| server: `Arrow` | arrow number (`u32`), shooter (`u16`, player number), start (3 × `f32`), velocity (3 × `f32`, cm/s) | an arrow flew off; the client draws it on the server's curve (velocity, gravity `kArrowGravity` = 980 cm/s²) |
| server: `ArrowEnd` | arrow number (`u32`), how (`u8`: 0 lost, 1 stuck, 2 hit), place (3 × `f32`) | end of flight; a stuck one stays 10 s |
| server: `Ride` | sitting (`u8`, 0–1) | `mountPlayer` / `dismountPlayer`: the character sits on a horse (1) or no longer (0); the client then makes a horse of the game and mounts it by the game's own path, or dismounts and takes the horse away |
| client: `Ride` | only 0 (`u8`) | the character dismounted (the game's dismount key, or the horse could not be made); the server takes the rider off (`dismountPlayer`) and answers `Ride` 0 |
| server: `Terrain` | flags (`u8`: 1 hide the game's world), number of pieces (`u16`, up to 2048), that many times: a `.glb` path (text) and the piece's flags (`u8`: 1 with collision) | `setMapTerrain`: your own map terrain from the server's files (from protocol 24). It comes before entering the world; the client places the pieces, hides the game's world, and only then lets the character in. An empty list: the game's valley again (a world already hidden comes back only on entering the game again) |
| server: `Hurt` | blocked (`u8`), how much (`f32`, 0–1 000 000) | `showPlayerHurt`: your own character shows a hit (a flinch of the game or a blow taken on the weapon); the picture only |

A bow (`setPlayerWeapon { ranged, draw }`): the swing draws the bow, releasing looses an arrow if the draw lasted at least
`windup`; the power is draw time / `draw` (0.15–1), the arrow's speed is `ranged` × power (cm/s). A resource can hold back a
shot (`onPlayerShoot`, e.g. no arrows in the quiver). An arrow flying on a parabola (gravity, start just in front of the
shooter's face, in the direction of their look and the aiming height of `Swing`) is computed by the server every tick until
it hits a player, an animal or the ground, or flies 7 s / 120 m; a hit goes to `onPlayerSwing` (`ranged`, `power`,
`speed`). A block on the side of the shot stops the arrow. A rider: `look.mount` (`PlayerLook`, the animal's key) says that
the player sits on a server figure (`mountPlayer`) that copies their movement. The rider themself gets `Ride`: their client
rides a horse of the game (attached to it, so the position it sends is the horse's), and the server figure is not drawn for
them.

Who a blow reaches is computed by the **server**. A swing (`Swing` in phase 0) is accepted when: the character is in the
world and alive, has an accepted position, its movement is not being corrected, has a weapon, holds no block, no resource
holds it in place, no other swing or blow is going on, and at least 85% of the weapon's gap has passed since the previous
blow (at most 10 `Swing` messages per second with a reserve of 20). The blow (phase 1) goes at the moment of releasing the
button, but no sooner than after the weapon's shortest swing, and arrives `strike` ms later: only then does the server
compute who it reaches. A feint (phase 2) or a block interrupts the swing, and a script can interrupt a swing and a flying
blow (`stopPlayerSwing`). The attacker stands where the server last accepted them and looks that way. Hit is every living
player in the world and the same dimension whose centre was within the weapon's reach + 35 cm (half a body) + 15 cm of
slack, within the weapon's arc (widened by the body's width and 10° on each side) and at most 160 cm higher or lower,
**where the attacker saw them**: the server remembers positions of the last second and looks back by the attacker's latency
+ 300 ms (that is how far behind the client draws others), at most 600 ms. Whoever now stands farther than the reach + 3 m
is never hit. A block counts when the one hit holds the weapon raised **on the side of the blow** (a block on the left
against a blow from the right, on the right against a blow from the left, up against a blow from above, down against a
thrust) and faces the attacker (up to 70° sideways). The nearest hit, as many as the weapon allows, go to the resource that
gave the weapon (`onPlayerSwing`); how much a blow takes is decided by the script. Other players within view get
`PlayerSwing` (swing, blow, interruption) and `PlayerGuard`.

## World

| Message | Content | Notes |
|---|---|---|
| server: `ObjectAdd` | number, position, use range, whether "as a last resort", label, prompt | when an object comes into the showing range; an empty prompt = not usable |
| server: `ObjectRemove` | number | went out of range, disappeared, the dimension changed, the character died or is not in the world |
| client: `Interact` | number | a request to use it; the server checks it [like this](lua.md#world-objects-zones-dimensions-and-time) and only then tells the script |
| server: `Clock` | whether time belongs to the server, second of the day, game seconds per second; season (`u8`: 0–3 from spring, 255 = the game's calendar), kind of day (`u8`, 0–15), day of the season (`u16`) and year (`u16`) | after a change and every 30 s |
| server: `ResourceKinds` | the layers of the game world's resources: name, prompt, range | on entry and after a change; always the whole list |
| server: `Resources` | `0` from scratch, `1` take, `2` give back, `3` take felled; up to 400 times (layer, x, y) | the whole list of taken ones on entry (always `0`), then changes |
| client: `UseResource` | layer, x, y, z | a request for an object of the game's world; the server checks it [like this](lua.md#game-world-resources) |

The server looks at objects and zones every 200 ms. A player gets at most 64 objects at once (the nearest); once shown, one
disappears only 10% past the range, so that it does not blink at the border.

The client moves taken objects 10 km under the world (the game does so too; picture and collision disappear), and puts given
back ones back. Which object `E` concerns it chooses itself: it looks at the positions of objects of the listed layers,
loaded once into a grid, and takes the one in front of the camera. A server's place (an object from `ObjectAdd`) has
priority.

On `3` a client that has this tree within 150 m of the camera first tells the game to make a **falling tree** in its place
(the same as in single player), removes it after 9 s, and takes the standing one as with `1`. Blows of a swinging character
do not destroy trees in the client's game: the function by which a tool damages them is blocked along with combat.

The client draws markers above places (its own window under the server's windows, the position from the game camera's
projection, a frame late on fast turning) and chooses itself which place `E` concerns: the nearest in range. It listens to
the `E` key only when something is usable and no server window takes typing. The client sets time, season and weather with
the game's clock functions (`StopTimer`, `SetTimeAndWeather`: it also changes snow and leaves by itself). A `Clock` with a
season outside the range is rejected by the client as a whole.

## Buildings and furniture

| Message | Content | Notes |
|---|---|---|
| server: `Buildings` | `0` from scratch, `1` new or changed, `2` removed; up to 100 items: a number and (except removed) whether it is furniture, a name from the game's building or furniture table, position, rotation, mask of what is built (furniture: 0) | the whole list on entry, then changes; buildings and furniture together up to 4000 on a server |
| server: `Placing` | on, flags (1 furniture, 2 on the ground only, 4 field), name (empty when switching off) | `setPlayerPlacing`; also switched off by death, a new entry into the world and a refusal of the server |
| client: `Placed` | confirmed, name, x, y, z, rotation, width, length | end of placing: the game's ghost allowed placing or the player gave up (all zeros). A field: x, y is the corner, rotation 0, size in squares (2–16 each; the server takes the corner to the nearest 50 cm); outside fields the size is 0 |

The mask: bit 0 is the frame (beams on the foundation), bit `1 + s` is the module in slot `s` (walls, roof; up to 61). The
foundation stands from the start. The client places a building with the game's class from its row and hides (together with
collision and what the game hangs on the modules, e.g. doors) what the mask does not have yet.

The server accepts `Placed` only for its own `Placing` request for the same name. A confirmed one it checks: the character is
in the world, alive, in dimension 0, its movement not being corrected, the spot is within 30 m horizontally and 15 m
vertically of it, not too often. A refusal ends placing like giving up. **The ground, water and obstacles of the game's world
are judged by the client's game** (the server has no map), so a cheater could place a building in the air, in rock or in
water, but only near their character. This is the only exception to the rule that the server decides about everything that
counts; the rest (technology, limit, other buildings, protected places, materials) the gamemode checks on the server's side.

The client creates a **piece of furniture** with the game's class from the furniture table row, as built, and calls
`DisableGhost` (without this it looks like a white model). Placing furniture is the game's furniture ghost with two fixes for
the time of the ghost: parts of buildings nearby block the `Landscape` trace channel along which the game leads the ghost
(otherwise it would sink under the floor), and the rules from the server's row are written into the ghost (no material cost,
ground requirement by the flag). Everything is restored afterwards.

## Fields

| Message | Content | Notes |
|---|---|---|
| server: `Fields` | `0` from scratch, `1` new or changed, `2` removed; up to 16 fields: a number and (except removed) corner x, y, z, width, length and 3 bytes per square: state (0–5), seed (0–14), plant stage (0–127) | the whole list on entry, then changes; up to 500 fields and 20 000 squares on a server |
| server: `FieldPrompts` | 6 texts of the `E` key, by square state (up to 64 bytes; empty: nothing) | on entry and after a change |
| client: `UseField` | field number, square number (`u16`, from 0) | a request to work on a square |

A square is 2 × 2 m, a field lies along the world's axes: square `i * length + j`, `i` along x. A field's sides are 2 to 16
squares, and the corner lies on a 50 cm grid: the game gives no squares to a field narrower than 2 squares or with a corner
off the grid. The client places the game's field (`BP_Field`), writes into its square data what the server says and tells
the game to draw the soil and plants; which square `E` concerns it chooses itself (just in front of the character, otherwise
the one under it; a server's place has priority, a field over a world resource).

The server accepts `UseField` when: the character is alive, in the world, in dimension 0, its movement not being corrected,
the square exists, its state has a text, the square's centre is within 2.5 m + 1 m horizontally of the accepted position and
within 15 m vertically, not too often (the same square every 0.5 s). Only then does it ask the script (`onPlayerUseField`),
which checks the owner, tools, seeds and season. The marked out spot (ground, obstacles) was judged by the client, as with
buildings.

## Other players' appearance

| Message | Content | Notes |
|---|---|---|
| server: `PlayerLook` | player number, flags (has an appearance, female, face from the creator, dead animal), 7 part numbers (255 = none), with a face from the creator its choices, item in hand, item on the shoulder with count (`u8`, 0–1), activity (a key from [`shared/activities.h`](../shared/activities.h), up to 24 bytes; empty: nothing), animal (a key from [`shared/creatures.h`](../shared/creatures.h), up to 16 bytes; empty: a human; the "dead" flag only with an animal), the animal they sit on (a key as above, up to 16 bytes; empty: on foot), worn models (`u8` count, 0–4, and that many `.glb` paths), the game's clothes (`u8` whether there are any, `u8` count, 0–6, and that many row names), the text above the head, its colour and range | see below |

The server sends it only to someone it shows this player in `Snapshot`: when they see them for the first time, and then after
every change, while they see them. A change out of range arrives when they see each other again. A player about whose
appearance no script has said anything has no such message. A client rejects the whole message for an activity outside the
list. Limits (part up to 63, name and text up to 64 bytes, range up to 10000) are checked by both sides; a bad message is
rejected as a whole. There are no file names or game functions in it.

The client draws the text in the marker window above the character's head when it stands within its range and the camera
sees that spot (a ray of the game, asked every 150 ms). When a server window takes control, there are no texts.

## Character creator

| Message | Content | Notes |
|---|---|---|
| server: `Creator` | whether there is to be a preview, and if so: camera (a number from `kCreatorCameras`), body and 30 choice numbers (`kCreatorFields`) | `setPlayerCreator`; also disappears when the resource that showed it stops |

The choices are numbers with fixed bounds (age 18–100, strengths in tenths 0–10, flip 0–1, voice up to 15, the rest up to
63), checked by both sides. The client shows them with the game's own creator
([description](lua.md#character-creator)). **This is only the picture** on that player's screen; the client sends nothing of it
back.

## Keys

| Message | Content | Notes |
|---|---|---|
| server: `Keys` | all keys the server now wants to know about (`bindKey`) | after every change; names from the list in [`shared/protocol.h`](../shared/protocol.h), without `Esc` and `F10` |
| client: `Key` | name, pressed or released | only keys from the latest `Keys` |

The server ignores a key it did not ask for. It gives a press to scripts only when the key was not already pressed, and a
release only after a press; the limit concerns presses (30 per second, reserve 60), so no key stays "pressed" because of the
limit. The client sends no repeats of a held key, and when the game window loses the keyboard, it sends releases. When a
server window takes typing, it sends only `F1`–`F12`. As always: **what the client says is not proof**.

## Interface files

1. `Manifest`: a version number and a list (virtual path, SHA-256, size).
2. The client compares the list with its cache and asks (`FileRequest`) only for the missing contents.
3. The server sends `FileData` in 16 KB pieces; speed limit `download_kbps`, at most 256 KB of unacknowledged data per
   player.
4. The client checks the SHA-256 and sends `AssetsReady(version)`.
5. The client holds UI commands that came earlier until the files are complete.

On the player's disk a file is named by its SHA-256, so the server chooses no path there. A damaged file in the cache is
downloaded again.

## Security: state

There is: encryption and recognising a server by its key, connection limits ([details](security.md)), checking the length of
every field, a limit on the size of a message from a client (64 KB), rate limits (messages, UI events; whoever constantly
exceeds the message limit is disconnected), 10 s for `Hello`, unique nicks.

Movement is checked by limits ([above](#movement-checking)), not by the world's geometry. Other things from a client (e.g.
what it can switch) are not proof.
