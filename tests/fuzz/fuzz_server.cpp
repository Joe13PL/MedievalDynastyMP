// What a player's client can send once it is in (shared/protocol.h), into a server that runs the whole Roleplay
// gamemode. Two players are in the world, the first of them an administrator, and a third client stays at the login
// window. A case is a row of things they do. Found: whatever AddressSanitizer sees, and any error of a script.
//
// One server lives across cases, so a case may only fail after others. The last ones are kept: when something is found
// they are written to fuzz-history.bin, and MDMP_FUZZ_REPLAY=<that file> runs them again in order.
//
// The limits on how fast a client may talk are not what is looked at here: they are filled up before every message.
#include "../../server/server.cpp"

#include <sanitizer/asan_interface.h>

#include <deque>
#include <fstream>

#include "../rp_harness.h"
#include "fuzz_common.h"

namespace mdmp {
// What the tests may do that nobody else may: hand the server messages without a network.
struct FuzzAccess {
    static void Give(Server& server, ENetPeer* peer, const std::vector<uint8_t>& data) {
        ENetEvent event{};
        event.type = ENET_EVENT_TYPE_RECEIVE;
        event.peer = peer;
        event.packet = enet_packet_create(data.data(), data.size(), 0);
        server.HandleEvent(event);
    }
    static void Hand(Server& server, PlayerId id, const std::vector<uint8_t>& data) {
        Server::Session* s = server.Find(id);
        if (!s) return;
        s->messages = Bucket(200, 400);
        s->uiEvents = Bucket(20, 40);
        s->keyPresses = Bucket(30, 60);
        s->uses = Bucket(5, 10);
        s->excess = Bucket(20, 600);
        Give(server, s->peer, data);
    }
    // somebody who has said nothing yet; whoever gets in this way is let go again at once
    static void Stranger(Server& server, const std::vector<uint8_t>& data) {
        ENetPeer* spare = &server.host_->peers[server.host_->peerCount - 1];
        if (spare->state != ENET_PEER_STATE_DISCONNECTED) return;
        spare->data = nullptr;
        server.pending_[spare] = Server::Pending{enet_time_get()};
        Give(server, spare, data);
        server.pending_.erase(spare);
        PlayerId came = 0;
        for (const auto& [id, s] : server.sessions_)
            if (s->peer == spare) came = id;
        if (came) server.RemovePlayer(came, "fuzz");
        spare->data = nullptr;
    }
    static std::vector<std::string> Shown(Server& server, PlayerId id) {
        std::vector<std::string> out;
        if (Server::Session* s = server.Find(id))
            for (const auto& [doc, path] : s->shown) out.push_back(doc);
        return out;
    }
    static std::vector<std::string> Keys(Server& server, PlayerId id) {
        std::vector<std::string> out;
        if (Server::Session* s = server.Find(id))
            for (const auto& [key, owners] : s->keys) out.push_back(key);
        return out;
    }
    // every place the scripts have put into the world (their numbers start at 1 and are never used twice)
    static std::vector<uint32_t> Objects(Server& server) {
        std::vector<uint32_t> out;
        for (uint32_t id = 1; id < 600; id++)
            if (server.Object(id)) out.push_back(id);
        return out;
    }
    // the character is somewhere else, as if it had walked there
    static void StandAt(Server& server, PlayerId id, float x, float y, float z) {
        Server::Session* s = server.Find(id);
        if (!s) return;
        s->player.state.x = x;
        s->player.state.y = y;
        s->player.state.z = z;
        s->player.hasPos = true;
        s->check.Clear(enet_time_get());
        s->check.Place(x, y, z, 0, enet_time_get());
    }
    static uint32_t PolicyRevision(Server& server, PlayerId id) {
        Server::Session* s = server.Find(id);
        return s ? s->policyRevision : 0;
    }
    static uint32_t Revision(const Server& server) { return server.revision_; }
    static std::string SomeFile(const Server& server, uint32_t which) {
        if (server.blobs_.empty()) return {};
        auto it = server.blobs_.begin();
        std::advance(it, which % server.blobs_.size());
        return it->first;
    }
    static void Forgive(Server& server) { server.attempts_ = std::make_unique<Server::Attempts>(); }
};
}  // namespace mdmp

namespace {

using mdmp::FuzzAccess;
using mdmp::Msg;
using mdmp::Writer;

const char* const kAccounts[] = {"Fuzzer", "Druga", "Trzeci"};
const char* const kNicks[] = {"Fuzz", "Dwa", "Trzy"};

struct Room {
    std::unique_ptr<Player> players[3];
    std::unique_ptr<World> world;  // after the players: it goes first, and lets go of them
    uint32_t moveSeq[3] = {1000000, 1000000, 1000000};
    int number = 0;
};
Room g_room;
std::deque<std::string> g_history;
std::string g_historyFile = "fuzz-history.bin";

void WriteHistory() {
    std::ofstream out(g_historyFile, std::ios::binary | std::ios::trunc);
    for (const std::string& one : g_history) {
        const uint32_t size = static_cast<uint32_t>(one.size());
        out.write(reinterpret_cast<const char*>(&size), 4);
        out.write(one.data(), size);
    }
}

// Scripts must take anything a client says without an error.
void LookAtLog() {
    for (const std::string& line : g_log)
        if (line.find("[lua] ERROR") != std::string::npos || line.find("[lua] FATAL") != std::string::npos)
            fuzz::Finding("a script's error: " + line);
    g_log.clear();
}

void Step() {
    World& w = *g_room.world;
    w.server.Poll(0);
    w.lua->Tick(enet_time_get() + w.ahead);
    for (Player* p : w.players) p->Drain();
}

mdmp::PlayerId IdOf(int who) {
    const mdmp::Player* p = g_room.world->Named(kNicks[who]);
    return p ? p->serial : 0;
}

// the server and the player's own client agree on where the character is now
void Stand(int who, float x, float y, float z) {
    FuzzAccess::StandAt(g_room.world->server, IdOf(who), x, y, z);
    g_room.players[who]->Move(x, y, z, 0);
}

bool InWorld(int who) {
    const mdmp::Player* p = g_room.world->Named(kNicks[who]);
    return p && p->spawned && !p->spawning && p->dimension == 0;  // past rp's waiting room
}

// Brings a player to where it belongs: the first two into the world, the third to the login window.
bool Bring(int who, bool first) {
    World& w = *g_room.world;
    Player& p = *g_room.players[who];
    FuzzAccess::Forgive(w.server);
    w.server.Unban(kAccounts[who]);
    w.server.Unban("127.0.0.1");
    if (p.client.Joined()) {
        w.Leave(p);
    } else {
        p.client.Disconnect();
        w.players.erase(std::remove(w.players.begin(), w.players.end(), &p), w.players.end());
    }
    if (!w.Until([&] { return !w.Named(kNicks[who]); }, 20000) || !w.Join(p, kNicks[who])) return false;
    if (who == 2) return w.Until([&] { return p.Open(kLogin); });
    if (!Account(w, p, first ? "register" : "login", kAccounts[who])) return false;
    if (first) {
        p.client.UiEvent(kCharacters, "create", {{"firstname", who ? "Anna" : "Jan"}, {"lastname", who ? "Nowa" : "Testowy"}});
        if (!Dressed(w, p) || !w.Until([&] { return p.Shows(kCharacters, "\"name1\":\"" + std::string(who ? "Anna" : "Jan")); }))
            return false;
    }
    p.client.UiEvent(kCharacters, "pick1");
    if (!w.Until([&] { return InWorld(who); })) return false;
    if (who == 0) w.server.ChangeGroup(kAccounts[0], "admin", true);
    w.For(200);
    return true;
}

// money and things, so that there is something to bank, sell, use and trade
void Provide() {
    World& w = *g_room.world;
    for (int who = 0; who < 2; who++) {
        const std::string number = std::to_string(IdOf(who));
        for (const char* what : {"coin 5000", "bread 5", "apple 5", "water 2", "wood 20", "torch 1", "axe 1"}) {
            Press(*g_room.players[0], "t");  // typed by the administrator's own client
            w.For(30);
            g_room.players[0]->client.UiEvent(kInput, "send", {{"text", "/daj " + number + " " + what}});
            w.For(30);
        }
    }
    w.For(300);
}

void Build() {
    g_room.world.reset();
    for (auto& player : g_room.players) player.reset();
    std::error_code ec;
    fs::remove_all(g_root, ec);
    g_root = fs::temp_directory_path() / ("mdmp_fuzz_server_" + std::to_string(GetCurrentProcessId()) + "_" +
                                          std::to_string(++g_room.number));
    fs::remove_all(g_root, ec);
    fs::create_directories(g_root);
    g_log.clear();
    g_room.world = std::make_unique<World>("enforce");
    for (int who = 0; who < 3; who++) {
        g_room.players[who] = std::make_unique<Player>(kNicks[who]);
        if (!Bring(who, true)) {
            for (const std::string& line : g_log) std::fprintf(stderr, "%s\n", line.c_str());
            fuzz::Finding(std::string("the harness could not bring in ") + kNicks[who]);
        }
    }
    Provide();
    LookAtLog();
}

// ---- what is said ----

const char* const kValues[] = {"",       "0",        "1",          "2",       "5",         "100",        "-1",
                               "-0",     "2.5",      "1e308",      "1e-308",  "nan",       "inf",        "-inf",
                               "0x7FFFFFFFFFFFFFFF", " 5 ",        "99999999999999999999",             "2147483648",
                               "9223372036854775807", "-9223372036854775808", "4294967296",            "007",
                               "Fuzz",   "Dwa",      "Fuzzer",     "Druga",   "Jan Testowy", "Anna Nowa", "Jan",
                               "Anna",   "admin",    "moderator",  "valley",  "bread",     "apple",      "water",
                               "wood",   "torch",    "axe",        "coin",    "straz",     "kupcy",      "rada",
                               "all",    "*",        "%s%n%x",     "' OR 1=1 --",          "\\\"{}[]",  "<b>&x;</b>",
                               "Zażółć gęślą jaźń",  "\xff\xfe\x01",          "\xed\xa0\x80",           "..",
                               "3",      "4",        "coin 10",    "10",      "50",        "1000",       "5001",
                               "#1",     "#999",     "1,5",        "+5",      "true",      "null",       "[1]"};
const char* const kKeysOfValues[] = {"amount", "firstname", "lastname", "message", "minutes", "name",
                                     "password", "reason",  "target",   "text"};
const char* const kActions[] = {
    "login",   "register", "pick1",     "pick2",   "pick3",     "create",   "done",   "cancel",  "close",   "random",
    "next_body", "tab_",        "next_",  "prev_",    "ban",     "bring",     "goto_",    "heal",   "kick",    "mute",
    "unmute",  "revive",   "deposit",   "withdraw", "transfer", "treasury_deposit",      "treasury_withdraw",
    "select_", "use_",     "drop_",     "give_",   "hold_",     "unhold",  "slot_",  "body_",   "buy_",   "sell_",   "add_",    "remove_",
    "ready_",  "accept_",  "unready",   "respawn", "hello",     "send"};
const char* const kCommands[] = {"kick",   "ban",    "banip",  "unban",     "bany",       "mute",     "unmute",     "tp",
                                 "tphere", "heal",   "ozyw",   "daj",       "ustawfrakcje", "grupa",  "uprawnienie",
                                 "punktstartu",      "czas",   "ogloszenie", "salda",     "dziennik", "pozycja",    "admin",
                                 "wyglad", "me",     "do",     "k",         "sz",         "b",        "o",          "pomoc",
                                 "gracze", "handel", "frakcje", "frakcja",  "f",          "zapros",   "dolacz",     "opusc",
                                 "awansuj", "zdegraduj"};

std::string Value(fuzz::Input& in) {
    const uint8_t how = in.U8();
    if (how < 200) return in.Pick(kValues);
    if (how < 215) return std::to_string(in.U32() % 100000);
    if (how == 215) return std::string(2048, 'a');
    return in.Chunk(2100);
}

std::string Action(fuzz::Input& in) {
    if (in.U8() >= 230) return in.Chunk(80);
    std::string action = in.Pick(kActions);
    if (!action.empty() && action.back() == '_') {
        const uint8_t how = in.U8();
        action += how < 160 ? std::to_string(how % 24) : std::string(in.Pick(kValues));
        if (action.rfind("give_", 0) == 0) action += "_" + std::to_string(in.U8() % 8);
    }
    return action;
}

void UiEvent(int who, const std::string& doc, const std::string& action,
             const std::vector<std::pair<std::string, std::string>>& values) {
    Writer w(Msg::UiEvent);
    w.Str(doc);
    w.Str(action);
    w.U16(static_cast<uint16_t>(values.size()));
    for (const auto& [key, value] : values) {
        w.Str(key);
        w.Str(value);
    }
    FuzzAccess::Hand(g_room.world->server, IdOf(who), w.Data());
}

void Press(int who, const std::string& key, bool down);

// a line in the chat, as typed
void Say(int who, const std::string& text) {
    Press(who, "t", true);
    Press(who, "t", false);
    Step();
    UiEvent(who, kInput, "send", {{"text", text}});
    Step();
}

void Press(int who, const std::string& key, bool down) {
    Writer w(Msg::Key);
    w.Str(key);
    w.U8(down ? 1 : 0);
    FuzzAccess::Hand(g_room.world->server, IdOf(who), w.Data());
}

float Number(fuzz::Input& in) {
    static const float kNumbers[] = {0.0f,    -0.0f,   1.0f,     -1.0f,    100.0f,  1000.0f, 100000.0f, -100000.0f,
                                     1.0e7f,  1.0e8f,  -1.0e8f,  1.01e8f,  3.4e38f, 1.0e-45f};
    const uint8_t how = in.U8();
    if (how < 100) return in.Pick(kNumbers);
    if (how < 200) return static_cast<float>(static_cast<int16_t>(in.U16()));
    const uint32_t bits = in.U32();
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}

// What each window of the gamemode can send (its data-action names; "_" takes a number or a name behind it).
struct WindowActions {
    const char* window;
    std::vector<const char*> actions;
};
const WindowActions kWindows[] = {
    {"inventory.rml", {"select_", "use_", "drop_", "give_", "hold_", "unhold", "slot_", "body_", "category_", "close"}},
    {"bank.rml", {"deposit", "withdraw", "transfer", "treasury_deposit", "treasury_withdraw", "close"}},
    {"shop.rml", {"buy_", "sell_", "close"}},
    {"trade.rml", {"add_", "remove_", "ready_", "unready", "accept_", "cancel", "close"}},
    {"panel.rml", {"select_", "kick", "ban", "mute", "unmute", "heal", "revive", "bring", "goto_", "close"}},
    {"characters.rml", {"create", "pick1", "pick2", "pick3"}},
    {"look.rml", {"next_", "prev_", "tab_", "random", "done"}},
    {"input.rml", {"send", "close", "cancel"}},
    {"death.rml", {"respawn"}},
};
const char* const kGoods[] = {"bread", "apple", "water", "wood", "torch", "axe", "coin", "head", "torso", "legs", "hair",
                              "body", "age", "beard", "secondIris", "iris", "general", "skin", "clothes", "eyes",
                              "all", "food", "tools", "crafting", "misc"};

// one action of the window `doc`, as its buttons and fields send it
void ActIn(fuzz::Input& in, int who, const std::string& doc) {
    for (const WindowActions& window : kWindows) {
        if (doc.size() < std::strlen(window.window) || doc.compare(doc.size() - std::strlen(window.window), std::string::npos,
                                                                  window.window) != 0)
            continue;
        std::string action = window.actions[in.Below(static_cast<uint32_t>(window.actions.size()))];
        if (action.back() == '_') {
            const uint8_t how = in.U8();
            action += how < 100 ? std::to_string(how % 32) : how < 220 ? std::string(in.Pick(kGoods)) : Value(in);
            if (action.rfind("give_", 0) == 0) action += "_" + std::to_string(in.U8() % 8);
        }
        std::vector<std::pair<std::string, std::string>> values;
        if (std::strcmp(window.window, "characters.rml") == 0) values = {{"firstname", Value(in)}, {"lastname", Value(in)}};
        else if (std::strcmp(window.window, "input.rml") == 0) values = {{"text", Value(in)}};
        else
            for (const char* key : {"amount", "target", "minutes", "reason", "message", "name"})
                if (in.U8() % 2) values.emplace_back(key, Value(in));
        UiEvent(who, doc, action, values);
        return;
    }
    UiEvent(who, doc, Action(in), {});
}

// one action in one of the windows the player has open, not counting those that only show something
void ActInSome(fuzz::Input& in, int who) {
    std::vector<std::string> open;
    for (const std::string& doc : FuzzAccess::Shown(g_room.world->server, IdOf(who)))
        for (const WindowActions& window : kWindows)
            if (doc.find(window.window) != std::string::npos) open.push_back(doc);
    if (!open.empty()) ActIn(in, who, open[in.Below(static_cast<uint32_t>(open.size()))]);
}

void Do(fuzz::Input& in) {
    World& w = *g_room.world;
    mdmp::Server& server = w.server;
    const uint8_t what = in.U8() % 19;
    const int who = in.U8() % 8 < 4 ? 0 : (in.U8() % 4 ? 1 : 2);
    const mdmp::PlayerId id = IdOf(who);
    const mdmp::Player* player = id ? server.Get(id) : nullptr;
    switch (what) {
    case 0: {  // anything
        const std::string bytes = in.Chunk(70000);
        FuzzAccess::Hand(server, id, std::vector<uint8_t>(bytes.begin(), bytes.end()));
        break;
    }
    case 1:
    case 2:
    case 3: {  // something done in a window the player has open (now and then in one it has not)
        const std::vector<std::string> shown = FuzzAccess::Shown(server, id);
        const std::string doc = (shown.empty() || in.U8() >= 250) ? in.Chunk(230) : shown[in.Below(static_cast<uint32_t>(shown.size()))];
        const std::string action = Action(in);
        std::vector<std::pair<std::string, std::string>> values;
        for (int n = in.U8() % 6; n > 0; n--) {
            const std::string key = in.U8() < 230 ? std::string(in.Pick(kKeysOfValues)) : in.Chunk(70);
            values.emplace_back(key, Value(in));
        }
        UiEvent(who, doc, action, values);
        break;
    }
    case 4:
    case 5: {  // a line typed into the chat, mostly a command
        Press(who, "t", true);
        Press(who, "t", false);
        Step();
        std::string text;
        if (in.U8() < 220) {
            text = std::string("/") + in.Pick(kCommands);
            for (int n = in.U8() % 5; n > 0; n--) text += " " + Value(in);
        } else {
            text = in.Chunk(600);
        }
        UiEvent(who, kInput, "send", {{"text", text}});
        break;
    }
    case 6: {  // a key the server asked about, or any
        const std::vector<std::string> keys = FuzzAccess::Keys(server, id);
        const uint8_t how = in.U8();
        const std::string key = (keys.empty() || how >= 240) ? in.Chunk(20) : keys[how % keys.size()];
        Press(who, key, true);
        if (how % 3) Press(who, key, false);
        break;
    }
    case 7: {  // using a place of the world, mostly after standing next to it
        const std::vector<uint32_t> objects = FuzzAccess::Objects(server);
        const uint8_t how = in.U8();
        const uint32_t object = (objects.empty() || how >= 240) ? in.U32() : objects[in.Below(static_cast<uint32_t>(objects.size()))];
        if (const mdmp::core::WorldObject* o = server.Object(object); o && how % 8) {
            Stand(who, o->x, o->y, o->z);
            Step();
        }
        Writer message(Msg::Interact);
        message.U32(object);
        FuzzAccess::Hand(server, id, message.Data());
        break;
    }
    case 8: {  // movement
        const uint8_t how = in.U8();
        Writer message(Msg::Move);
        message.U32((how & 1) && player ? player->epoch : in.U32());
        message.U32((how & 2) ? ++g_room.moveSeq[who] : in.U32());
        message.U32((how & 4) ? enet_time_get() : in.U32());
        mdmp::MoveState state = player ? player->state : mdmp::MoveState{};
        if (how & 8) state.x = Number(in);
        if (how & 16) state.y = Number(in);
        if (how & 32) state.z = Number(in);
        if (how & 64) {
            state.vx = Number(in);
            state.vy = Number(in);
            state.vz = Number(in);
            state.yaw = Number(in);
        }
        state.flags = (how & 128) ? in.U8() : 0;
        message.State(state);
        FuzzAccess::Hand(server, id, message.Data());
        break;
    }
    case 9: {  // the rest of the protocol, with the right numbers or not
        const uint8_t how = in.U8();
        const bool right = (how & 128) == 0;
        if (how % 4 == 0) {
            Writer message(Msg::Spawned);
            message.U32(right && player ? player->epoch : in.U32());
            FuzzAccess::Hand(server, id, message.Data());
        } else if (how % 4 == 1) {
            Writer message(Msg::PolicyAck);
            message.U32(right ? FuzzAccess::PolicyRevision(server, id) : in.U32());
            // a client that says it cannot switch something is removed: tried now and then, not all the time
            const int count = in.U8() >= 250 ? 1 + in.U8() % 3 : 0;
            message.U16(static_cast<uint16_t>(count));
            for (int i = 0; i < count; i++) message.Str(in.Chunk(40));
            FuzzAccess::Hand(server, id, message.Data());
        } else if (how % 4 == 2) {
            Writer message(Msg::AssetsReady);
            message.U32(right ? FuzzAccess::Revision(server) : in.U32());
            FuzzAccess::Hand(server, id, message.Data());
        } else if (how & 64) {  // a swing, or the weapon held up or lowered: armed or not
            Writer message((how & 32) ? Msg::Guard : Msg::Swing);
            if (how & 32) message.U8(right ? in.U8() % 2 : in.U8());
            FuzzAccess::Hand(server, id, message.Data());
        } else {
            Writer message(Msg::FileRequest);
            const int count = 1 + in.U8() % 8;
            message.U16(static_cast<uint16_t>(count));
            for (int i = 0; i < count; i++) message.Str(right ? FuzzAccess::SomeFile(server, in.U8()) : in.Chunk(70));
            FuzzAccess::Hand(server, id, message.Data());
        }
        break;
    }
    case 10: {  // time passes
        for (int n = 1 + in.U8() % 8; n > 0; n--) {
            w.ahead += 500u * (1 + in.U8() % 32);
            Step();
        }
        break;
    }
    case 11: {  // somebody who has not said hello
        const uint8_t how = in.U8();
        std::vector<uint8_t> bytes;
        if (how % 3 == 0) {
            Writer message(Msg::Hello);
            message.U32((how & 16) ? in.U32() : mdmp::kMagic);
            message.U16((how & 32) ? in.U16() : mdmp::kProtocolVersion);
            message.Str((how & 64) ? in.Chunk(80) : std::string(in.Pick(kValues)));
            message.Str(in.Chunk(40));
            message.Str(in.Chunk(70));
            bytes = message.Data();
        } else if (how % 3 == 1) {
            Writer message(Msg::Query);
            message.U32((how & 16) ? in.U32() : mdmp::kMagic);
            bytes = message.Data();
        } else {
            const std::string any = in.Chunk(4000);
            bytes.assign(any.begin(), any.end());
        }
        FuzzAccess::Stranger(server, bytes);
        break;
    }
    case 12: {  // what happens to a character without its doing: hunger, harm, death
        static const char* const kStats[] = {"health", "hunger", "thirst"};
        const uint8_t how = in.U8() % 3;
        if (how == 0) server.SetStat(id, in.Pick(kStats), in.U8() % 120);
        else if (how == 1) server.Kill(id, std::string(in.Pick(kValues)));
        else server.SetWeapon(id, "rp_combat", {150, 120, 200, static_cast<uint8_t>(1 + in.U8() % 8)});  // armed by a script
        break;
    }
    case 13: {  // the two side by side, asking each other to trade: further than random words would get
        const mdmp::Player* first = server.Get(IdOf(0));
        if (!first) break;
        const float x = first->state.x, y = first->state.y, z = first->state.z;
        Stand(0, x, y, z);
        Stand(1, x + 50, y, z);
        Say(0, "/handel " + std::to_string(IdOf(1)));
        Say(1, in.U8() % 8 ? "/handel tak" : "/handel nie");
        break;
    }
    case 14: {  // an offer, and both agreeing to it as it stands (or to an older one)
        const int side = in.U8() % 2;
        for (int n = in.U8() % 4; n > 0; n--) {
            // a thing the window lists, mostly: their numbers grow as things are split and moved
            const std::string window = g_room.players[side]->Window("rp_economy:ui/trade.rml");
            std::vector<std::string> things;
            for (size_t at = 0; (at = window.find("\"id\":\"", at)) != std::string::npos; at += 6)
                things.push_back(window.substr(at + 6, window.find('"', at + 6) - at - 6));
            const uint8_t how = in.U8();
            const std::string item = things.empty() || how >= 230 ? std::to_string(how) : things[how % things.size()];
            UiEvent(side, "rp_economy:ui/trade.rml", "add_" + item, {{"amount", how % 3 ? std::string("1") : Value(in)}});
            Step();
        }
        Step();
        const uint8_t how = in.U8();
        for (const char* step : {"ready_", "accept_"})
            for (int each = 0; each < 2; each++) {
                // the version the window shows now, mostly: an agreement counts only for the offer as it stands
                std::string shown = TopValue(g_room.players[each]->Window("rp_economy:ui/trade.rml"), "version");
                shown.erase(std::remove(shown.begin(), shown.end(), '"'), shown.end());  // it is given as a text
                UiEvent(each, "rp_economy:ui/trade.rml", step + (how % 8 && !shown.empty() ? shown : std::to_string(how % 16)), {});
                Step();
            }
        break;
    }
    case 15:
    case 16: {  // going to a place, using it, and doing things in what opens
        const std::vector<uint32_t> objects = FuzzAccess::Objects(server);
        if (objects.empty()) break;
        const uint32_t object = objects[in.Below(static_cast<uint32_t>(objects.size()))];
        if (const mdmp::core::WorldObject* o = server.Object(object)) Stand(who, o->x, o->y, o->z);
        Step();
        Writer message(Msg::Interact);
        message.U32(object);
        FuzzAccess::Hand(server, IdOf(who), message.Data());
        Step();
        for (int n = 1 + in.U8() % 4; n > 0; n--) {
            ActInSome(in, who);
            Step();
        }
        break;
    }
    case 17:
    case 18: ActInSome(in, who); break;
    default: break;
    }
    Step();
}

void Case(const uint8_t* data, size_t size) {
    fuzz::Input in(data, size);
    for (int op = 0; op < 24 && !in.Empty(); op++) {
        Do(in);
        LookAtLog();
    }
    // answers of the database come back, windows settle
    for (int i = 0; i < 3; i++) Step();
    LookAtLog();
    for (int who = 0; who < 3; who++) {
        Player& p = *g_room.players[who];
        p.events.erase(p.events.begin(), p.events.size() > 400 ? p.events.end() - 400 : p.events.begin());
        const bool there = IdOf(who) && p.client.Joined();
        if (!there || (who == 2 && !p.Open(kLogin))) {
            if (!Bring(who, false)) {
                g_log.clear();
                Build();  // what was done to the accounts cannot be undone: a new server
                return;
            }
            LookAtLog();
        }
    }
}

}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    if (const char* name = std::getenv("MDMP_FUZZ_HISTORY")) g_historyFile = name;
    // (libFuzzer takes the death callback for itself once this returns, so it is the report's callback that is used)
    __asan_set_error_report_callback([](const char*) { WriteHistory(); });
    Build();
    if (const char* replay = std::getenv("MDMP_FUZZ_REPLAY")) {
        std::ifstream file(replay, std::ios::binary);
        uint32_t size = 0;
        int cases = 0;
        while (file.read(reinterpret_cast<char*>(&size), 4) && size < (1u << 24)) {
            std::string one(size, '\0');
            if (!file.read(one.data(), size)) break;
            std::fprintf(stderr, "replaying case %d (%u bytes)\n", ++cases, size);
            Case(reinterpret_cast<const uint8_t*>(one.data()), one.size());
        }
        std::fprintf(stderr, "replayed %d cases without a finding\n", cases);
        std::exit(0);
    }
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    g_history.emplace_back(reinterpret_cast<const char*>(data), size);
    if (g_history.size() > 300) g_history.pop_front();
    static int cases = 0;
    if (++cases % 4000 == 0) Build();
    Case(data, size);
    return 0;
}
