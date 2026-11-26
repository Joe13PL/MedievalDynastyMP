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

}  // namespace mdmp::game
