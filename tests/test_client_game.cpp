// The client's side of the game without the game: the way into a world and out of it (client/game/entry.h), the catalogue
// of features (client/game/features.h), the queues between the network and the game thread (client/game/commands.h), the
// keys the server hears about (client/game/keys.h), the marks over places of the world (client/game/marks.h) and which
// tree, plant or stone the player means by looking (client/game/resource_index.h).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../client/game/commands.h"
#include "../client/game/entry.h"
#include "../client/game/features.h"
#include "../client/game/keys.h"
#include "../client/game/marks.h"
#include "../client/game/resource_index.h"
#include "../shared/game_builds.h"

using mdmp::SpawnPlace;
using mdmp::game::Entry;
using mdmp::game::FeatureSwitches;
using Kind = mdmp::game::Entry::Action::Kind;

namespace {

int g_checks = 0, g_failures = 0;
#define CHECK(x)                                                         \
    do {                                                                 \
        g_checks++;                                                      \
        if (!(x)) {                                                      \
            g_failures++;                                                \
            std::printf("FAILED line %d: %s\n", __LINE__, #x);           \
        }                                                                \
    } while (0)

SpawnPlace Place(const char* map, float x = 0) {
    SpawnPlace p;
    p.map = map;
    p.hasPlace = x != 0;
    p.x = x;
    return p;
}

// A pretend game: where it is, and how long. Each Step is 100 ms.
struct Game {
    enum class Where { Menu, Loading, World };
    Entry entry;
    uint64_t now = 100000;
    Where where = Where::Menu;
    uint64_t since = 0;    // when it got where it is (the menu has been there for a while)
    bool rules = true;
    std::vector<Entry::Action> done;

    void Go(Where to) {
        where = to;
        since = now;
    }
    Entry::Action Step() {
        now += 100;
        Entry::Situation s;
        s.now = now;
        s.mainMenu = where == Where::Menu;
        s.menuFor = s.mainMenu ? now - since : 0;
        s.inWorld = where == Where::World;
        s.rulesInPlace = rules;
        Entry::Action a = entry.Step(s);
        if (a.kind != Kind::None || !a.why.empty()) done.push_back(a);
        return a;
    }
    // Steps for so long, and says the actions taken meanwhile.
    std::vector<Entry::Action> Run(uint64_t ms) {
        const size_t from = done.size();
        for (uint64_t t = 0; t < ms; t += 100) Step();
        return {done.begin() + static_cast<std::ptrdiff_t>(from), done.end()};
    }
};

bool Only(const std::vector<Entry::Action>& actions, Kind kind) { return actions.size() == 1 && actions[0].kind == kind; }

void TestIntoTheWorld() {
    Game g;
    CHECK(g.Run(10000).empty());  // nothing is asked: the game stays in its menu
    g.entry.Ask(1, Place("valley", 500));
    auto a = g.Run(200);
    CHECK(Only(a, Kind::JoinMap) && a[0].map == "valley");  // the menu has been there long enough
    CHECK(g.Run(500).empty());  // asked once
    g.Go(Game::Where::Loading);
    CHECK(g.Run(8000).empty());
    g.Go(Game::Where::World);
    CHECK(g.Run(900).empty());  // the character settles first
    a = g.Run(300);
    CHECK(Only(a, Kind::Arrive) && a[0].epoch == 1 && a[0].place.x == 500);
    CHECK(g.Run(5000).empty());

    // another place on the same map: straight away, without leaving the world
    g.entry.Ask(2, Place("valley", 900));
    a = g.Run(200);
    CHECK(Only(a, Kind::Arrive) && a[0].epoch == 2 && a[0].place.x == 900);
}

void TestJustLoaded() {
    Game g;
    g.since = g.now;  // the menu appeared just now
    g.entry.Ask(1, Place("oxbow"));
    CHECK(g.Run(3300).empty());
    CHECK(Only(g.Run(300), Kind::JoinMap));
}

void TestRulesFirst() {
    Game g;
    g.rules = false;
    g.entry.Ask(1, Place("valley"));
    auto a = g.Run(10000);
    CHECK(a.size() == 1 && a[0].kind == Kind::None && a[0].why.find("rules are not all in place") != std::string::npos);
    g.rules = true;
    CHECK(Only(g.Run(200), Kind::JoinMap));
}

// Another map goes by way of the main menu; that is not the player leaving.
void TestAnotherMap() {
    Game g;
    g.entry.Ask(1, Place("valley"));
    g.Run(200);
    g.Go(Game::Where::World);
    g.Run(1500);
    g.entry.Ask(2, Place("oxbow", 7));
    auto a = g.Run(300);
    CHECK(Only(a, Kind::ReturnToMenu) && a[0].why.find("another map") != std::string::npos);
    CHECK(g.entry.Switching());
    CHECK(g.Run(5000).empty());  // asked once while the game takes its time
    CHECK(Only(g.Run(16000), Kind::ReturnToMenu));  // and again when it does not leave
    g.Go(Game::Where::Loading);
    CHECK(g.Run(2000).empty());
    g.Go(Game::Where::Menu);
    CHECK(g.Run(3300).empty() && !g.entry.Left() && !g.entry.Switching());
    a = g.Run(400);
    CHECK(Only(a, Kind::JoinMap) && a[0].map == "oxbow");
    g.Go(Game::Where::World);
    a = g.Run(1500);
    CHECK(Only(a, Kind::Arrive) && a[0].epoch == 2 && a[0].place.x == 7);
    CHECK(!g.entry.Left() && g.entry.JoinedMap() == "oxbow");
}

// Asked for another map while the first one is still loading.
void TestChangedWhileLoading() {
    Game g;
    g.entry.Ask(1, Place("valley"));
    g.Run(200);
    g.Go(Game::Where::Loading);
    g.entry.Ask(2, Place("backwood"));
    CHECK(g.Run(3000).empty());
    g.Go(Game::Where::World);
    CHECK(Only(g.Run(300), Kind::ReturnToMenu));
    g.Go(Game::Where::Menu);
    auto a = g.Run(4000);
    CHECK(Only(a, Kind::JoinMap) && a[0].map == "backwood");
}

void TestPlayerLeaves() {
    Game g;
    g.entry.Ask(1, Place("valley"));
    g.Run(200);
    g.Go(Game::Where::World);
    g.Run(1500);
    g.Go(Game::Where::Menu);  // the player chose "Menu główne"
    auto a = g.Run(300);
    CHECK(Only(a, Kind::Left) && g.entry.Left());
    g.entry.Ask(2, Place("valley"));  // too late
    CHECK(g.Run(10000).empty());
    // a world entered after that is left at once, also soon after another way back
    g.Go(Game::Where::World);
    CHECK(Only(g.Run(100), Kind::ReturnToMenu));
    CHECK(g.Run(5000).empty());
    g.Go(Game::Where::Menu);
    g.Run(500);
    g.Go(Game::Where::World);
    CHECK(Only(g.Run(100), Kind::ReturnToMenu));
}

void TestServerGone() {
    Game g;
    g.entry.Ask(1, Place("valley"));
    g.Run(200);
    g.Go(Game::Where::World);
    g.Run(1500);
    g.entry.ServerGone();
    auto a = g.Run(300);
    CHECK(Only(a, Kind::ReturnToMenu) && a[0].why == "no server");
    g.Go(Game::Where::Menu);
    CHECK(g.Run(8000).empty());  // nothing to tell a server that is gone, and no way back in
    CHECK(g.entry.Left());

    // gone before the game was ever taken anywhere
    Game h;
    h.entry.Ask(1, Place("valley"));
    h.entry.ServerGone();
    CHECK(h.Run(10000).empty());

    // gone while the world is loading: back once the world is there
    Game i;
    i.entry.Ask(1, Place("valley"));
    i.Run(200);
    i.Go(Game::Where::Loading);
    i.entry.ServerGone();
    CHECK(i.Run(3000).empty());
    i.Go(Game::Where::World);
    CHECK(Only(i.Run(100), Kind::ReturnToMenu));
}

// A world the player went into on their own (automatic entry off): nothing is done there.
void TestOwnWorld() {
    Game g;
    g.Go(Game::Where::World);
    g.Run(1000);
    g.entry.Ask(1, Place("valley"));
    CHECK(g.Run(10000).empty());
}

void TestFeatures() {
    // the client switches every feature a server can name, and nothing a server cannot name
    std::set<std::string> shared, mine(std::begin(mdmp::game::kSwitchable), std::end(mdmp::game::kSwitchable));
    for (const mdmp::Feature& feature : mdmp::kFeatures) shared.insert(feature.name);
    CHECK(shared == mine && shared.size() == std::size(mdmp::kFeatures) && shared.size() == std::size(mdmp::game::kSwitchable));
    for (const mdmp::game::FeatureBlock& block : mdmp::game::kFeatureBlocks)
        CHECK(mine.count(block.feature) && block.owner[0] && block.function[0]);
    for (const char* feature : mdmp::game::kSwitchable) CHECK(mdmp::IsFeature(feature) && std::string(feature).size() <= mdmp::kMaxFeatureName);

    FeatureSwitches switches;
    for (const char* feature : mdmp::game::kSwitchable) CHECK(*switches.Blocked(feature) && !switches.On(feature));
    CHECK(switches.Blocked("saving") == nullptr);  // what is not in the catalogue cannot be switched at all
    const auto* hud = switches.Blocked("hud");
    const auto* inventory = switches.Blocked("inventory");
    switches.Apply({"hud", "inventory", "noclip"});
    CHECK(*hud);  // the blocks move when the game is looked at
    switches.Settle(false);
    CHECK(!*hud && !*inventory && *switches.Blocked("sprint") && switches.On("hud") && !switches.On("sprint"));
    // turned off while a screen is open: the book is closed by the function that opens it, so it waits
    switches.Apply({});
    switches.Settle(true);
    CHECK(*hud && !*inventory && !switches.On("inventory"));  // the keeper empties it already
    switches.Settle(false);
    CHECK(*inventory);
    // turned on while a screen is open: at once
    switches.Apply({"inventory"});
    switches.Settle(true);
    CHECK(!*inventory);

    CHECK(FeatureSwitches::Missing({"hud", "animals"}).empty());
    const auto missing = FeatureSwitches::Missing({"hud", "flying", "noclip"});
    CHECK(missing.size() == 2 && missing[0] == "flying" && missing[1] == "noclip");
}

void TestQueue() {
    mdmp::game::BoundedQueue<int> small(3);
    CHECK(small.Push(1) && small.Push(2) && small.Push(3) && !small.Push(4));
    const auto all = small.TakeAll();
    CHECK(all.size() == 3 && all[0] == 1 && all[2] == 3);
    CHECK(small.TakeAll().empty() && small.Push(5));

    // one thread puts, another takes: everything arrives, in order
    mdmp::game::BoundedQueue<int> queue(8);
    constexpr int kCount = 20000;
    std::thread producer([&] {
        for (int i = 0; i < kCount;)
            if (queue.Push(i)) i++;
            else std::this_thread::yield();
    });
    int expected = 0;
    bool ordered = true;
    while (expected < kCount)
        for (int value : queue.TakeAll()) ordered = ordered && value == expected++;
    producer.join();
    CHECK(ordered && expected == kCount);
}

// The server's keys out of the game window's messages (client/game/keys.h).
void TestKeys() {
    // every key a server can name is one of Windows' keys, each its own; Escape and F10 are not among them
    std::set<int> seen;
    for (const char* name : mdmp::kKeys) {
        const int key = mdmp::game::VirtualKey(name);
        CHECK(key != 0 && seen.insert(key).second && std::string(name).size() <= mdmp::kMaxKeyName);
    }
    CHECK(!seen.count(VK_ESCAPE) && !seen.count(VK_F10) && std::size(mdmp::kKeys) <= mdmp::kMaxKeys);
    CHECK(mdmp::game::VirtualKey("f2") == VK_F2 && mdmp::game::VirtualKey("f12") == VK_F12 && mdmp::game::VirtualKey("f") == 'F');
    CHECK(mdmp::IsFunctionKey("f1") && !mdmp::IsFunctionKey("f") && !mdmp::IsKey("f10") && !mdmp::IsKey("escape"));

    mdmp::game::KeyWatch watch;
    const long long held = 1LL << 30;
    auto took = [&] {
        std::string out;
        for (const auto& e : watch.Take()) out += (out.empty() ? "" : " ") + e.key + (e.down ? "+" : "-");
        return out;
    };
    watch.OnMessage(WM_KEYDOWN, 'T', 0, false);
    CHECK(took() == "");  // nothing is wanted yet
    watch.Set({"t", "f2", "enter", "escape", "nonsense"});
    watch.OnMessage(WM_KEYDOWN, 'T', 0, false);
    watch.OnMessage(WM_KEYDOWN, 'T', held, false);  // repeated by Windows
    watch.OnMessage(WM_KEYDOWN, 'W', 0, false);     // not wanted
    watch.OnMessage(WM_KEYDOWN, VK_ESCAPE, 0, false);
    watch.OnMessage(WM_KEYUP, 'T', 0, false);
    watch.OnMessage(WM_KEYUP, 'T', 0, false);
    CHECK(took() == "t+ t-");
    // a window takes the typing: only F keys; a release goes also then
    watch.OnMessage(WM_KEYDOWN, 'T', 0, true);
    watch.OnMessage(WM_KEYUP, 'T', 0, true);
    watch.OnMessage(WM_KEYDOWN, VK_RETURN, 0, true);
    watch.OnMessage(WM_KEYDOWN, VK_F2, 0, true);
    watch.OnMessage(WM_KEYUP, VK_F2, 0, true);
    CHECK(took() == "f2+ f2-");
    watch.OnMessage(WM_KEYDOWN, VK_RETURN, 0, false);
    watch.OnMessage(WM_KEYUP, VK_RETURN, 0, true);
    CHECK(took() == "enter+ enter-");
    // the window loses the keyboard while keys are held; Windows then sends their releases elsewhere
    watch.OnMessage(WM_KEYDOWN, 'T', 0, false);
    watch.OnMessage(WM_KEYDOWN, VK_F2, 0, false);
    watch.OnMessage(WM_ACTIVATEAPP, 1, 0, false);  // got it: nothing
    watch.OnMessage(WM_KILLFOCUS, 0, 0, false);
    watch.OnMessage(WM_KEYUP, 'T', 0, false);
    CHECK(took() == "t+ f2+ t- f2-");
    watch.OnMessage(WM_KEYDOWN, 'T', 0, false);
    watch.OnMessage(WM_ACTIVATEAPP, 0, 0, false);
    CHECK(took() == "t+ t-");
    // let go while Alt is held
    watch.OnMessage(WM_KEYDOWN, 'T', 0, false);
    watch.OnMessage(WM_SYSKEYUP, 'T', 0, false);
    CHECK(took() == "t+ t-");
    // the mouse buttons, only while the game has the mouse: with a window open they click the window
    CHECK(mdmp::game::VirtualKey("mouse1") == VK_LBUTTON && mdmp::game::VirtualKey("mouse2") == VK_RBUTTON);
    watch.Set({"t", "mouse1", "mouse2"});
    watch.OnMessage(WM_LBUTTONDOWN, 0, 0, false);
    watch.OnMessage(WM_LBUTTONDBLCLK, 0, 0, false);  // still held
    watch.OnMessage(WM_LBUTTONUP, 0, 0, false);
    watch.OnMessage(WM_LBUTTONUP, 0, 0, false);
    watch.OnMessage(WM_RBUTTONDOWN, 0, 0, true);    // a window's click
    watch.OnMessage(WM_RBUTTONUP, 0, 0, true);
    watch.OnMessage(WM_RBUTTONDBLCLK, 0, 0, false);  // a second click comes as this
    watch.OnMessage(WM_KILLFOCUS, 0, 0, false);
    CHECK(took() == "mouse1+ mouse1- mouse2+ mouse2-");
    // given up while held: forgotten, without a release
    watch.OnMessage(WM_KEYDOWN, 'T', 0, false);
    watch.Set({"f2"});
    watch.OnMessage(WM_KEYUP, 'T', 0, false);
    CHECK(took() == "");
    // nobody takes them: new presses are dropped, and no release comes without its press
    watch.Set({"t"});
    for (int i = 0; i < 100; i++) {
        watch.OnMessage(WM_KEYDOWN, 'T', 0, false);
        watch.OnMessage(WM_KEYUP, 'T', 0, false);
    }
    int downs = 0, ups = 0;
    for (const auto& e : watch.Take()) (e.down ? downs : ups)++;
    CHECK(downs == ups && downs > 0 && downs <= 64);
}

void TestMarks() {
    using mdmp::game::Mark;
    std::map<uint32_t, Mark> marks;
    marks[1] = {1, 100, 0, 0, 250, "near", "Take"};
    marks[2] = {2, 50, 0, 0, 0, "sign", ""};  // nearer, but never used
    marks[3] = {3, 200, 0, 0, 250, "farther", "Open"};
    marks[4] = {4, -80, 0, 0, 250, "behind", "Push"};
    // behind the camera: whatever has a negative x; one place comes out as no number
    std::vector<float> asked;
    const auto screen = [&asked](float x, float, float, float* sx, float* sy) {
        asked.push_back(x);
        if (x == 200) {
            *sx = std::nanf("");
            *sy = 0;
            return true;
        }
        *sx = x * 2 + 0.4f;
        *sy = 99.6f;
        return x >= 0;
    };
    // the nearest that can be used, seen or not: the one behind
    auto view = mdmp::game::ViewMarks(marks, 0, 0, 0, true, screen);
    CHECK(view.target == 4);
    CHECK(view.data == "{\"marks\":[{\"x\":200,\"y\":100,\"label\":\"near\",\"near\":false},"
                       "{\"x\":100,\"y\":100,\"label\":\"sign\",\"near\":false}],\"prompt\":\"Push\",\"tags\":[],\"hint\":\"\"}");
    // what is told while placing a building goes with it, whatever may be used
    CHECK(mdmp::game::ViewMarks({}, 0, 0, 0, false, screen, {}, "", "[Enter] Postaw").data ==
          "{\"marks\":[],\"prompt\":\"\",\"tags\":[],\"hint\":\"[Enter] Postaw\"}");
    marks.erase(4);
    view = mdmp::game::ViewMarks(marks, 0, 0, 0, true, screen);
    CHECK(view.target == 1 && view.data.find("\"label\":\"near\",\"near\":true") != std::string::npos);
    // out of everything's reach; and a character that may not use anything (dead)
    CHECK(mdmp::game::ViewMarks(marks, 0, 500, 0, true, screen).target == 0);
    view = mdmp::game::ViewMarks(marks, 0, 0, 0, false, screen);
    CHECK(view.target == 0 && view.data.find("\"prompt\":\"\"") != std::string::npos);
    // a fallback (a finished building's) is the target only when no other place is in reach, even when nearer
    {
        std::map<uint32_t, Mark> two;
        two[1] = {1, 0, 0, 0, 500, "", "Dom", true};
        two[2] = {2, 100, 0, 0, 230, "", "Skrzynia"};
        CHECK(mdmp::game::ViewMarks(two, 0, 0, 0, true, screen).target == 2);
        CHECK(mdmp::game::ViewMarks(two, -200, 0, 0, true, screen).target == 1);
    }
    // only the nearest are drawn, the nearest of them last
    std::map<uint32_t, Mark> many;
    for (uint32_t i = 1; i <= 40; i++) many[i] = {i, static_cast<float>(i), 0, 0, 0, std::to_string(i), ""};
    view = mdmp::game::ViewMarks(many, 0, 0, 0, true, screen);
    size_t drawn = 0;
    for (size_t at = view.data.find("\"label\""); at != std::string::npos; at = view.data.find("\"label\"", at + 1)) drawn++;
    CHECK(drawn == mdmp::game::kMarksDrawn && view.data.find("\"label\":\"25\"") == std::string::npos);
    CHECK(view.data.find("\"label\":\"24\"") < view.data.find("\"label\":\"1\""));
    // the server's words are data, whatever they hold
    const std::string typed = R"(a"b\c)", escaped = R"("a\"b\\c")", control = R"("\u0001")";  // not inside CHECK
    CHECK(mdmp::game::JsonText(typed) == escaped && mdmp::game::JsonText(std::string(1, 1)) == control);
    CHECK(mdmp::game::NoMarks().target == 0 &&
          mdmp::game::NoMarks().data == "{\"marks\":[],\"prompt\":\"\",\"tags\":[],\"hint\":\"\"}");
}

void TestNameTags() {
    using mdmp::game::NameTag;
    const auto screen = [](float x, float, float, float* sx, float* sy) {
        *sx = x;
        *sy = 10;
        return x >= 0;  // behind the camera
    };
    // x, y, z, words, colour, range, whether the camera sees the place
    const std::vector<NameTag> tags = {
        {300, 0, 0, "Far Away", 0x112233, 250, true},    // further than it is to be seen from
        {200, 0, 0, "Ola <b>\"Nowak\"", 0xA0c0FF, 250, true},
        {100, 0, 0, "Jan Kowal", 0, 250, true},
        {50, 0, 0, "Hidden", 0xFFFFFF, 250, false},      // something stands between
        {-60, 0, 0, "Behind", 0xFFFFFF, 250, true},
        {70, 0, 0, "", 0xFFFFFF, 250, true},             // no words
    };
    const std::string drawn = mdmp::game::ViewTags(tags, 0, 0, 0, screen);
    // the nearest last, so that it is drawn over the others; the words are data, whatever they hold
    CHECK(drawn == "[{\"x\":200,\"y\":10,\"text\":\"Ola <b>\\\"Nowak\\\"\",\"color\":\"#a0c0ff\"},"
                   "{\"x\":100,\"y\":10,\"text\":\"Jan Kowal\",\"color\":\"#000000\"}]");
    CHECK(mdmp::game::TagInRange(tags[2], 0, 0, 0) && !mdmp::game::TagInRange(tags[0], 0, 0, 0));
    CHECK(mdmp::game::TagInRange(tags[0], 100, 0, 0));
    std::vector<NameTag> many;
    for (int i = 1; i <= 50; i++) many.push_back({static_cast<float>(i), 0, 0, std::to_string(i), 0, 1000, true});
    const std::string most = mdmp::game::ViewTags(many, 0, 0, 0, screen);
    size_t count = 0;
    for (size_t at = most.find("\"text\""); at != std::string::npos; at = most.find("\"text\"", at + 1)) count++;
    CHECK(count == mdmp::game::kTagsDrawn && most.find("\"text\":\"33\"") == std::string::npos);
    // with the places of the world, in one window
    const auto view = mdmp::game::ViewMarks({}, 0, 0, 0, true, screen, tags);
    CHECK(view.target == 0 && view.data.find("\"tags\":[{\"x\":200") != std::string::npos);
}

}  // namespace

void TestGameBuilds() {
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "mdmp_test_game_build.bin";
    std::ofstream(file, std::ios::binary | std::ios::trunc) << "abc";
    CHECK(mdmp::FileSha256(file) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    // longer than what is read at a time
    std::ofstream(file, std::ios::binary | std::ios::trunc) << std::string((1 << 20) + 5, 'a');
    CHECK(mdmp::FileSha256(file).size() == 64);
    std::ofstream(file, std::ios::binary | std::ios::trunc) << "";
    CHECK(mdmp::FileSha256(file) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    std::error_code ec;
    std::filesystem::remove(file, ec);
    CHECK(mdmp::FileSha256(file).empty());
    CHECK(mdmp::FindTestedGame(mdmp::kTestedGames[0].sha256) == &mdmp::kTestedGames[0]);
    CHECK(!mdmp::FindTestedGame("") && !mdmp::FindTestedGame(std::string(64, '0')));
    for (const mdmp::GameBuild& build : mdmp::kTestedGames) {
        const std::string hash = build.sha256;
        CHECK(hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos);
    }
}

void TestResources() {
    using mdmp::game::ResourceGrid;
    using mdmp::game::ResourceSpot;
    ResourceGrid grid;
    // layer 0: a tree with a trunk; 1: a plant; 2: a layer nobody may use
    grid.Add({200, 10, -200, 0, 1});
    grid.Add({120, -40, -170, 1, 7});
    grid.Add({90, 0, -170, 2, 3});
    grid.Add({-300, 0, -170, 1, 8});               // behind
    grid.Add({150, 200, -170, 1, 9});              // beside
    grid.Add({150, 0, -1000100, 1, 10});           // taken out by the game: not kept
    grid.Add({2500, 0, -170, 0, 2});               // another cell, far
    CHECK(grid.Size() == 6);
    const auto reach = [](const ResourceSpot& s) { return s.layer == 2 ? 0.0f : 300.0f; };
    const auto any = [](const ResourceSpot&) { return true; };
    // looking straight ahead from 170 above the ground: the plant is nearer the line than the tree is, but further back
    const ResourceSpot* hit = grid.Pick(0, 0, 0, 1, 0, 0, 300, reach, any);
    CHECK(hit && hit->layer == 0 && hit->index == 1);  // 10 beside beats 40 beside
    // looking down at the plant brings it nearer than the tree behind it
    hit = grid.Pick(0, -40, 0, 0.62f, 0, -0.78f, 300, reach, any);
    CHECK(hit && hit->layer == 1 && hit->index == 7);
    // what cannot be meant is passed over, and what is no longer there
    hit = grid.Pick(0, 0, 0, 1, 0, 0, 300, reach, [](const ResourceSpot& s) { return s.index != 1; });
    CHECK(hit && hit->index == 7);
    // turned round: only what is behind
    hit = grid.Pick(0, 0, 0, -1, 0, 0, 400, [](const ResourceSpot&) { return 400.0f; }, any);
    CHECK(hit && hit->index == 8);
    CHECK(!grid.Pick(0, 0, 0, 0, 1, 0, 300, reach, any));  // nothing that way within a hand's width of the line
    CHECK(!grid.Pick(0, 0, 900, 1, 0, 0, 300, reach, any));  // far below the camera
    // reach is each kind's own
    CHECK(!grid.Pick(2000, 0, 0, 1, 0, 0, 300, reach, any));
    CHECK(grid.Pick(2000, 0, 0, 1, 0, 0, 600, [](const ResourceSpot&) { return 600.0f; }, any)->index == 2);
    // all at one place, also across a cell's edge, within the centimetre's rounding
    grid.Add({999.6f, 0, 0, 1, 20});
    grid.Add({1000.4f, 0, 0, 2, 21});
    int found = 0;
    grid.At(1000, 0, [&](const ResourceSpot& s) { found += s.index == 20 || s.index == 21 ? 1 : 100; });
    CHECK(found == 2);
    grid.Clear();
    CHECK(grid.Size() == 0 && !grid.Pick(0, 0, 0, 1, 0, 0, 300, reach, any));
    // its prompt shows when no place of the server's is at hand, and only to the living
    const mdmp::game::OnScreen nowhere = [](float, float, float, float*, float*) { return false; };
    std::map<uint32_t, mdmp::game::Mark> places{{5, {5, 5000, 0, 0, 100, "Studnia", "Nabierz wody"}}};
    auto view = mdmp::game::ViewMarks(places, 0, 0, 0, true, nowhere, {}, "Zbierz: Patyk");
    CHECK(view.target == 0 && view.data.find("\"prompt\":\"Zbierz: Patyk\"") != std::string::npos);
    view = mdmp::game::ViewMarks(places, 4950, 0, 0, true, nowhere, {}, "Zbierz: Patyk");
    CHECK(view.target == 5 && view.data.find("\"prompt\":\"Nabierz wody\"") != std::string::npos);
    view = mdmp::game::ViewMarks(places, 0, 0, 0, false, nowhere, {}, "Zbierz: Patyk");
    CHECK(view.data.find("\"prompt\":\"\"") != std::string::npos);
}

int main() {
    TestGameBuilds();
    TestIntoTheWorld();
    TestJustLoaded();
    TestRulesFirst();
    TestAnotherMap();
    TestChangedWhileLoading();
    TestPlayerLeaves();
    TestServerGone();
    TestOwnWorld();
    TestFeatures();
    TestQueue();
    TestKeys();
    TestMarks();
    TestNameTags();
    TestResources();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
