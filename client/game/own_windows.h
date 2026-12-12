// The client's own windows, built in: no server sends them (client/game/game_ui.h, ShowOwn).
#pragma once

namespace mdmp::game {

// Over the whole screen once there is no server any more, with the mouse and keyboard taken from the game: the
// multiplayer world is left for the main menu, and the game has to be closed (docs/roadmap.md, S5). Its one action is
// "quit". The sizes are fixed so that tests know where the button is.
inline constexpr const char* kDisconnectedDoc = "mdmp:disconnected";
inline constexpr const char* kDisconnectedPath = "mdmp/disconnected.rml";
inline constexpr const char* kQuitAction = "quit";
inline constexpr const char* kDisconnectedRml = R"RML(<rml>
<head>
<title>Disconnected</title>
<style>
body { width: 100%; height: 100%; background-color: #0b0806; font-size: 18dp; color: #e8dcc0; }
#box { position: absolute; left: 50%; top: 320dp; width: 640dp; height: 300dp; margin-left: -322dp;
       background-color: #1e1812; border: 2dp #8a6d3b; }
#text { position: absolute; left: 32dp; top: 24dp; width: 576dp; }
h1 { font-size: 28dp; margin-bottom: 16dp; }
p { margin-bottom: 12dp; }
.other { font-size: 15dp; color: #b0a58c; }
button { position: absolute; left: 32dp; top: 228dp; width: 320dp; height: 40dp; line-height: 40dp; padding: 0dp;
         background-color: #6b4f24; }
button:hover { background-color: #8a6d3b; }
</style>
</head>
<body>
<div id="box">
  <div id="text">
    <h1>Rozłączono z serwerem</h1>
    <p>Zamknij grę i uruchom ją ponownie, żeby znowu dołączyć albo grać samemu. Do tego czasu zapis i wczytywanie
       zostają zablokowane.</p>
    <p class="other">Disconnected from the server. Close the game and start it again to join again or to play alone.
       Saving and loading stay blocked until then.</p>
  </div>
  <button data-action="quit">Zamknij grę / Close the game</button>
</div>
</body>
</rml>
)RML";

// For the authors of a server's windows, shown when the server turns the feature "uierrors" on: what went wrong with its
// windows (what RmlUi could not read, a file or data it refused). In a corner, over the others, and it takes no input; the
// data are {"total": problems so far, "lines": [the latest different ones]}.
inline constexpr const char* kProblemsDoc = "mdmp:problems";
inline constexpr const char* kProblemsPath = "mdmp/problems.rml";
inline constexpr const char* kProblemsRml = R"RML(<rml>
<head>
<title>Problems</title>
<style>
body { width: 100%; height: 100%; font-size: 14dp; color: #ffd0d0; }
.problems { position: absolute; left: 12dp; top: 12dp; width: 640dp; padding: 8dp 12dp; background-color: #2a0b0be8;
            border: 1dp #c04040; }
.title { font-weight: bold; color: #ffffff; margin-bottom: 6dp; }
.line { margin-bottom: 3dp; word-break: break-word; }
</style>
</head>
<body data-model="server">
<div class="problems">
  <div class="title">Błędy okien serwera: {{ total }} (cały dziennik w client.log)</div>
  <div class="line" data-for="line : lines">{{ line }}</div>
</div>
</body>
</rml>
)RML";

// The marks over places of the world the server told of and the names over the other players' heads
// (client/game/marks.h), under every other window; they take no input. The data are {"marks": [{"x", "y" (pixels),
// "label", "near"}], "prompt": what the interaction key does now, "tags": [{"x", "y", "text", "color"}]}.
inline constexpr const char* kMarksDoc = "mdmp:marks";
inline constexpr const char* kMarksPath = "mdmp/marks.rml";
inline constexpr const char* kMarksRml = R"RML(<rml>
<head>
<title>Places</title>
<style>
body { width: 100%; height: 100%; font-size: 15dp; color: #f4ecd8; font-effect: outline(1dp #000000d0); }
.at { position: absolute; width: 0px; height: 0px; }
.pin { position: absolute; left: -7dp; top: -7dp; width: 10dp; height: 10dp; border: 2dp #f0d090; border-radius: 7dp;
       background-color: #00000070; }
/* over the pin: a place at the very bottom of the screen still says what it is, clear of the prompt */
.label { position: absolute; left: -150dp; top: -30dp; width: 300dp; text-align: center; }
.near .pin { background-color: #f0b040; border-color: #ffffff; }
.prompt { position: absolute; left: 50%; bottom: 120dp; width: 480dp; margin-left: -240dp; text-align: center;
          font-size: 19dp; }
.key { color: #ffd070; font-weight: bold; }
/* what the player is told while placing a building, over the prompt */
.hint { position: absolute; left: 50%; bottom: 160dp; width: 720dp; margin-left: -360dp; text-align: center;
        font-size: 19dp; color: #ffe7a8; }
/* a name stands over its point, centred */
.tag { position: absolute; left: -150dp; bottom: 0px; width: 300dp; text-align: center; font-size: 16dp; font-weight: bold; }
</style>
</head>
<body data-model="server">
<div data-for="mark : marks">
  <div class="at" data-class-near="mark.near" data-style-left="mark.x + 'px'" data-style-top="mark.y + 'px'">
    <div class="pin"></div>
    <div class="label">{{ mark.label }}</div>
  </div>
</div>
<div data-for="person : tags">
  <div class="at" data-style-left="person.x + 'px'" data-style-top="person.y + 'px'">
    <div class="tag" data-style-color="person.color">{{ person.text }}</div>
  </div>
</div>
<div class="prompt" data-if="prompt != ''"><span class="key">[E]</span> {{ prompt }}</div>
<div class="hint" data-if="hint != ''">{{ hint }}</div>
</body>
</rml>
)RML";

// The four directions of a blow, as in Mount & Blade, under every other window; they take no input. Shown while a weapon of
// blows is out: the direction the mouse chose lights up (from the right, from the left, from above, the thrust), and
// the block says which side it holds. The data are {"dir": "right" | "left" | "overhead" | "thrust", "block": bool, "mounted": bool}; from above is not shown on a horse.
inline constexpr const char* kBlowsDoc = "mdmp:blows";
inline constexpr const char* kBlowsPath = "mdmp/blows.rml";
inline constexpr const char* kBlowsRml = R"RML(<rml>
<head>
<title>Blows</title>
<style>
body { width: 100%; height: 100%; font-size: 14dp; color: #d8cdb0; font-effect: outline(1dp #000000d0); }
.compass { position: absolute; left: 50%; top: 58%; width: 200dp; height: 120dp; margin-left: -100dp; }
.cell { position: absolute; width: 88dp; height: 30dp; line-height: 30dp; text-align: center; background-color: #0b080660;
        border: 1dp #6b5a3a80; }
.up { left: 56dp; top: 0dp; }
.down { left: 56dp; top: 90dp; }
.left { left: 0dp; top: 45dp; }
.right { left: 112dp; top: 45dp; }
.mid { position: absolute; left: 82dp; top: 45dp; width: 36dp; height: 30dp; line-height: 30dp; text-align: center;
       font-size: 12dp; color: #b0a58c; }
.on { background-color: #6b4f24e0; border: 2dp #ffd070; color: #ffffff; font-weight: bold; }
.block .on { background-color: #2a4a6be0; border-color: #9fd0ff; }
</style>
</head>
<body data-model="server">
<div class="compass" data-class-block="block">
  <div class="cell up" data-if="!mounted" data-class-on="dir == 'overhead'">z góry</div>
  <div class="cell left" data-class-on="dir == 'left'">z lewej</div>
  <div class="mid">{{ block ? 'BLOK' : '' }}</div>
  <div class="cell right" data-class-on="dir == 'right'">z prawej</div>
  <div class="cell down" data-class-on="dir == 'thrust'">pchnięcie</div>
</div>
</body>
</rml>
)RML";

// The sight of a bow, shown while it is drawn: a V with its point in the middle of the view, under every other window.
// It takes no input.
inline constexpr const char* kSightDoc = "mdmp:sight";
inline constexpr const char* kSightPath = "mdmp/sight.rml";
inline constexpr const char* kSightRml = R"RML(<rml>
<head>
<title>Sight</title>
<style>
body { width: 100%; height: 100%; }
.arm { position: absolute; top: 50%; width: 3dp; height: 16dp; margin-top: -1dp; background-color: #f4e2c2e0;
       border: 1dp #000000a0; transform-origin: 50% 0%; }
.a { left: 50%; margin-left: -2dp; transform: rotate(145deg); }
.b { left: 50%; margin-left: -2dp; transform: rotate(-145deg); }
</style>
</head>
<body data-model="server">
<div class="arm a"></div>
<div class="arm b"></div>
</body>
</rml>
)RML";

}  // namespace mdmp::game
