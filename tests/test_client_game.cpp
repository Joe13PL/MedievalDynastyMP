// The client's side of the game without the game: the way into a world and out of it (client/game/entry.h), the catalogue
// of features (client/game/features.h) and the queues between the network and the game thread (client/game/commands.h).
#include <cstdio>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../client/game/commands.h"
#include "../client/game/entry.h"
#include "../client/game/features.h"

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

}  // namespace

int main() {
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
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
