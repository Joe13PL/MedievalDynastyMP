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

}  // namespace mdmp::game
