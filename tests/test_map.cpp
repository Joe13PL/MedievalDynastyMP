// The map's own content (server/resources/rp_mapa, made by tools/map_editor.py): a map file in data/rp_mapa/ is read when
// the gamemode starts and becomes the game's buildings and furniture in every player's world, ground cleared of the
// game's things, the start of new characters, a named place, a place where nothing is built and a sign with [E]; what
// cannot be read is left out and told; /mapa wczytaj reads it again; a file of another map places nothing.
#include <cstring>

#include "rp_harness.h"

namespace {

// rp_gathering's catalog of the game's things (as tools/make_items.py writes it): pines and sticks
const char* const kLayers = R"JSON({"format":1,"cell":20000,"layers":[
{"layer":"T_Pine_C","use":"fell","label":"Świerk","regrow":0,"forever":false},
{"layer":"T_Stick_C","use":"pick","label":"Patyk","regrow":3,"forever":false,
 "items":{"spring":[["stick",1,1]],"summer":[["stick",1,1]],"autumn":[["stick",1,1]],"winter":[["stick",1,1]]}}]})JSON";
// two pines in the cleared rectangle, one beside it; a stick that is removed alone and one beside it; a stick under the
// building (its half sizes and 1 m more) and one beyond
const char* const kSquare = R"JSON({"format":1,"objects":{
"0":[1000,0,0, 1100,100,0, 3000,0,0],
"1":[5000,5000,0, 5200,5000,0, 8250,0,0, 8500,0,0]}})JSON";

std::string MapFile(const char* map, bool second) {
    std::string objects =
        R"({"id":1,"type":"building","row":"House1","x":8000,"y":0,"z":0,"yaw":0,"hx":150,"hy":150,"built":"all"},)";
    if (second) objects += R"({"id":2,"type":"building","row":"Well","x":-8000,"y":3000,"z":0,"yaw":45,"built":"frame"},)";
    objects += R"(
{"id":3,"type":"furniture","row":"Lantern","x":300,"y":-300,"z":1000,"yaw":90},
{"id":4,"type":"clear","x":1000,"y":0,"hx":300,"hy":300,"yaw":0},
{"id":5,"type":"remove","x":5010,"y":5000},
{"id":6,"type":"spawn","x":500,"y":500,"z":1000,"yaw":90},
{"id":7,"type":"place","x":0,"y":0,"z":1000,"radius":2000,"name":"Osada"},
{"id":8,"type":"protect","x":-5000,"y":0,"radius":1000},
{"id":9,"type":"marker","x":600,"y":500,"z":1000,"label":"Tablica","prompt":"Czytaj","text":"Witaj na mapie!"},
{"id":10,"type":"tower","x":0,"y":0},
{"id":11,"type":"building","x":0,"y":0,"z":0},
{"id":12,"type":"furniture","row":"SimpleChest","x":0,"y":0,"z":0,"layer":"szkic"}]})";
    return std::string(R"({"format":1,"map":")") + map +
           R"(","layers":[{"id":"base","server":true},{"id":"szkic","server":false}],"objects":[)" + objects;
}

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

bool Enter(World& w, Player& p, const std::string& nick, const std::string& account, const char* first) {
    if (!w.Join(p, nick)) return false;
    if (!Account(w, p, "register", account)) return false;
    p.client.UiEvent(kCharacters, "create", {{"firstname", first}, {"lastname", "Mapowy"}});
    if (!Dressed(w, p)) return false;
    if (!w.Until([&] { return p.Shows(kCharacters, std::string(first) + " Mapowy"); })) return false;
    p.client.UiEvent(kCharacters, "pick1");
    return w.Until([&] { return p.Open(kHud); });
}

size_t Furniture(const Player& p, bool furniture) {
    size_t n = 0;
    for (const auto& [id, b] : p.buildings) n += b.furniture == furniture;
    return n;
}
const mdmp::Building* Row(const Player& p, const std::string& row) {
    for (const auto& [id, b] : p.buildings)
        if (b.row == row) return &b;
    return nullptr;
}
bool Gone(const Player& p, const char* layer, int x, int y) { return p.gone.count({layer, x, y}) != 0; }
const mdmp::WorldPlace* Sign(const Player& p, const std::string& label) {
    for (const auto& [id, place] : p.places)
        if (place.label == label) return &place;
    return nullptr;
}

void TestMap() {
    const fs::path data = g_root / "data";
    Write(data / "rp_gathering" / "valley" / "layers.json", kLayers);
    Write(data / "rp_gathering" / "valley" / "cell_0_0.json", kSquare);
    Write(data / "rp_mapa" / "valley.json", MapFile("valley", true));
    std::map<std::string, std::string> settings = {{"rp_needs.hungerMinutes", "0"}, {"rp_needs.thirstMinutes", "0"},
                                                   {"rp_inventory.starterClothes", ""}};
    World w("off", settings);
    CHECK(Count("the world's catalog of valley: 2 layers") == 1);
    CHECK(Count("the map valley: building 2, furniture 1, clear 1, remove 1, spawn 1, place 1, protect 1, marker 1; "
                "4 of the game's things cleared, 2 left out") == 1);
    CHECK(Count("object 10 (tower) left out: no such type") == 1);
    CHECK(Count("object 11 (building) left out: no row of the game's buildings") == 1);
    CHECK(Count("object 12") == 0);  // a draft: not the server's

    // ---- what a player's world holds ----
    Player p("mapowy");
    CHECK(Enter(w, p, "Mapek", "Kartograf", "Marek"));
    CHECK(w.Until([&] { return Furniture(p, false) == 2 && Furniture(p, true) == 1 && p.gone.size() == 4; }));
    const mdmp::Building* house = Row(p, "House1");
    CHECK(house && house->x == 8000 && house->built == 0x7FFFFFFFFFFFFFFFull);  // "all": every part there is
    const mdmp::Building* well = Row(p, "Well");
    CHECK(well && well->built == 1 && well->yaw == 45);  // "frame": the skeleton
    const mdmp::Building* lantern = Row(p, "Lantern");
    CHECK(lantern && lantern->furniture && lantern->z == 1000 && lantern->yaw == 90);
    CHECK(Gone(p, "T_Pine_C", 1000, 0) && Gone(p, "T_Pine_C", 1100, 100) && !Gone(p, "T_Pine_C", 3000, 0));
    CHECK(Gone(p, "T_Stick_C", 5000, 5000) && !Gone(p, "T_Stick_C", 5200, 5000));
    CHECK(Gone(p, "T_Stick_C", 8250, 0) && !Gone(p, "T_Stick_C", 8500, 0));

    // a new character starts at the map's start, standing (110 over the ground), in the named place
    const ClientEvent* entered = p.Last(Type::EnterWorld);
    CHECK(entered && entered->place.hasPlace && entered->place.x == 500 && entered->place.y == 500 &&
          entered->place.z == 1110 && entered->place.yaw == 90);
    CHECK(w.Until([&] { return p.Shows(kHud, "\"place\":\"Osada\""); }));
    // the sign: its label over it, and its text after E
    CHECK(w.Until([&] { return Sign(p, "Tablica") != nullptr; }));
    const mdmp::WorldPlace* sign = Sign(p, "Tablica");
    CHECK(sign && sign->prompt == "Czytaj" && sign->z == 1100);
    if (sign) p.client.Interact(sign->id);
    CHECK(w.Until([&] { return p.Heard("Witaj na mapie!"); }));

    // ---- /mapa: for the staff only; it says whether one may build where one stands ----
    CHECK(Chat(w, p, "/mapa"));
    CHECK(w.Until([&] { return p.Heard("Nie masz do tego uprawnień."); }));
    w.server.ChangeGroup("Kartograf", "admin", true);
    w.For(300);
    CHECK(Chat(w, p, "/mapa"));
    CHECK(w.Until([&] { return p.Heard("Mapa valley: 9 obiektów, 4 usuniętych rzeczy gry, pominięto 2; tu wolno budować."); }));
    p.Move(-5300, 0, 1110, 0);  // in the protected place
    w.For(600);
    CHECK(Chat(w, p, "/mapa"));
    CHECK(w.Until([&] { return p.Heard("tu nie wolno budować"); }));
    p.Move(8000, 300, 110, 0);  // beside the map's building: its ground is kept from players' buildings too
    w.For(600);
    CHECK(Chat(w, p, "/mapa"));
    CHECK(w.Until([&] { return p.Heard("Mapa valley: 9 obiektów, 4 usuniętych rzeczy gry, pominięto 2; tu nie wolno budować."); }));

    // ---- the editor saved the map again: /mapa wczytaj places what it says now ----
    Write(data / "rp_mapa" / "valley.json", MapFile("valley", false));
    CHECK(Chat(w, p, "/mapa wczytaj"));
    CHECK(w.Until([&] { return p.Heard("Mapa wczytana ponownie.") && Furniture(p, false) == 1 && !Row(p, "Well"); }));
    CHECK(Row(p, "House1") && Furniture(p, true) == 1 && p.gone.size() == 4);
    CHECK(Count("the map valley: building 1,") == 1);

    // ---- a file of another map places nothing, and what was placed goes ----
    Write(data / "rp_mapa" / "valley.json", MapFile("oxbow", true));
    CHECK(Chat(w, p, "/mapa wczytaj"));
    // (the gamemode, which needs it, stops too: the character is out of the world, so the sign is not told of)
    CHECK(w.Until([&] { return p.buildings.empty() && p.gone.empty(); }));
    CHECK(Count("the map file data/rp_mapa/valley.json is for oxbow, the server's is valley") == 1);
    CHECK(w.Until([&] { return p.Heard("Mapa niewczytana: plik mapy data/rp_mapa/valley.json jest dla mapy oxbow"); }));

    // ---- a map with a terrain of its own whose terrain is not there places nothing: its objects would stand on the
    // game's terrain (the terrain shown: tests/test_join.cpp, "a map's own terrain") ----
    {
        std::string own = MapFile("valley", true);
        own.insert(own.find('{') + 1, R"("terrain":{"resource":"mapa_proba","hideGameWorld":true,)"
                                      R"("manifest":{"chunks":[{"file":"terrain/c_0_0.glb"}],"water":{"file":"terrain/water.glb"}}},)");
        Write(data / "rp_mapa" / "valley.json", own);
    }
    CHECK(Chat(w, p, "/mapa wczytaj"));
    CHECK(w.Until([&] { return Count("the terrain of the map file data/rp_mapa/valley.json cannot be shown: there is no "
                                     "resource 'mapa_proba'; nothing of it is placed") == 1; }));
    CHECK(p.buildings.empty() && p.gone.empty());
    CHECK(w.Until([&] { return p.Heard("Mapa niewczytana: teren mapy z pliku data/rp_mapa/valley.json nie został pokazany"); }));

    // ---- a file that is not one ----
    Write(data / "rp_mapa" / "valley.json", "{ not json");
    CHECK(Chat(w, p, "/mapa wczytaj"));
    CHECK(w.Until([&] { return Count("the map file data/rp_mapa/valley.json cannot be read") == 1; }));

    // ---- with the file back it is all there again; a stop of the resource takes it all away ----
    Write(data / "rp_mapa" / "valley.json", MapFile("valley", true));
    p.Move(500, 500, 1110, 90);  // by the sign again: a sign is told of within its showRange (30 m)
    w.For(600);
    CHECK(Chat(w, p, "/mapa wczytaj"));
    CHECK(w.Until([&] { return Furniture(p, false) == 2 && p.gone.size() == 4 && Sign(p, "Tablica"); }));
    CHECK(w.lua->StopResource("rp_mapa"));
    // (the gamemode, which needs it, stops too: the character is out of the world, so the sign is not told of)
    CHECK(w.Until([&] { return p.buildings.empty() && p.gone.empty(); }));
    CHECK(w.lua->Errors() == 0);
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_root = fs::temp_directory_path() / ("mdmp_map_" + std::to_string(enet_time_get()) + "_" +
                                          std::to_string(reinterpret_cast<uintptr_t>(&g_checks)));
    fs::remove_all(g_root);
    fs::create_directories(g_root);
    enet_initialize();
    if (mdmp::testdb::TestServer().wanted) {
        std::string why = mdmp::testdb::TestServer().problem;
        if (!why.empty() || !mdmp::testdb::EmptyBoth(&why)) {
            std::printf("FAILED: the test database server: %s\n1 checks, 1 failed\n", why.c_str());
            return 1;
        }
    }
    std::printf("== the map's own content\n");
    TestMap();
    if (g_failures)
        for (size_t i = g_log.size() > 60 ? g_log.size() - 60 : 0; i < g_log.size(); i++)
            std::printf("  log: %s\n", g_log[i].c_str());
    enet_deinitialize();
    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
