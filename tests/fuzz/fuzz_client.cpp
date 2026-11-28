// A server a player joins is not theirs: whatever it sends goes into the client (client/core) and on into what the game
// would do with it: the window data (client/ui/json), the marks and names over the world (client/game/marks.h), the
// movement of the others (client/core/interpolation.h, gait.h). Files may only ever be written into the cache.
#include "../../client/core/client.cpp"

#include "../../client/core/gait.h"
#include "../../client/core/interpolation.h"
#include "../../client/game/marks.h"
#include "../../client/ui/json.h"
#include "fuzz_common.h"

namespace mdmp {
// What the tests may do that nobody else may: hand the client messages without a network.
struct FuzzAccess {
    static void Prepare(Client& c) {
        c.host_ = enet_host_create(nullptr, 1, net::kChannelCount, 0, 0);
        ENetAddress nobody{};
        net::SetIp(&nobody, "127.0.0.1");
        nobody.port = 9;  // the connection stays one that never comes about: nothing sent to it leaves
        c.peer_ = enet_host_connect(c.host_, &nobody, net::kChannelCount, 0);
        c.server_ = "fuzz:1";
        c.shownKey_ = std::make_shared<std::string>(std::string(64, 'a'));
    }
    static void Hand(Client& c, const std::vector<uint8_t>& message) { c.Handle(message.data(), message.size()); }
    static void End(Client& c) {
        enet_host_destroy(c.host_);
        c.host_ = nullptr;
        c.peer_ = nullptr;
    }
};
}  // namespace mdmp

namespace {

namespace fs = std::filesystem;
using Type = mdmp::ClientEvent::Type;

fs::path g_root;

struct Game {
    std::map<uint32_t, mdmp::game::Mark> marks;
    std::map<uint16_t, mdmp::Track> tracks;
    std::map<uint16_t, mdmp::PlayerLook> looks;
    std::map<uint16_t, mdmp::Gait> gaits;
    double now = 1000;
};

// What the DLL does with what the client hands it, without the game.
void Take(mdmp::Client& client, Game& game, fuzz::Input& in) {
    mdmp::ClientEvent e;
    while (client.NextEvent(&e)) {
        switch (e.type) {
        case Type::Policy: client.AckPolicy(e.number); break;
        case Type::EnterWorld:
            FUZZ_EXPECT(mdmp::FindMap(e.place.map) && mdmp::IsFinitePlace(e.place), "a way into the world that is none");
            client.Spawned(e.number);
            break;
        case Type::Correct: client.Corrected(e.number); break;
        case Type::UiShow: {
            const fs::path file = client.AssetFile(e.path);
            if (!file.empty())
                FUZZ_EXPECT(file.parent_path() == g_root / "cache" && mdmp::assets::IsHash(file.filename().string()),
                            "a file outside the cache: " + file.string());
            [[fallthrough]];
        }
        case Type::UiData: {
            mdmp::ui::Json value;
            std::string error;
            mdmp::ui::ParseJson(e.data, &value, &error);
            break;
        }
        case Type::ObjectAdd:
            if (game.marks.size() < 200)
                game.marks[e.object.id] = {e.object.id,       e.object.x,     e.object.y,      e.object.z,
                                           e.object.useRange, e.object.label, e.object.prompt};
            break;
        case Type::ObjectRemove: game.marks.erase(e.object.id); break;
        case Type::Look:
            FUZZ_EXPECT(mdmp::IsLook(e.look), "a look that is none");
            if (game.looks.size() < 200) game.looks[e.id] = e.look;
            break;
        case Type::Snapshot:
            for (const auto& player : e.players)
                if (game.tracks.size() < 200 || game.tracks.count(player.id))
                    game.tracks[player.id].Add(game.now, player.time, player.state);
            break;
        case Type::PlayerLeft:
            game.tracks.erase(e.id);
            game.looks.erase(e.id);
            break;
        default: break;
        }
    }
    // a frame of the game: where the others are shown, and what stands over the world
    game.now += in.U8();
    std::vector<mdmp::game::NameTag> tags;
    for (auto& [id, track] : game.tracks) {
        mdmp::MoveState state;
        if (!track.Sample(game.now, &state)) continue;
        mdmp::Gait& gait = game.gaits[id];
        gait = mdmp::PickGait(state, gait);
        mdmp::PlayRate(gait, state);
        const auto look = game.looks.find(id);
        if (look != game.looks.end() && !look->second.tag.empty())
            tags.push_back({state.x, state.y, state.z, look->second.tag, look->second.tagColor, look->second.tagRange});
    }
    const float scale = in.F32();
    const auto screen = [scale](float x, float y, float, float* sx, float* sy) {
        *sx = x * scale;
        *sy = y;
        return true;
    };
    const float px = in.F32(), py = in.F32();
    const mdmp::game::MarksView view = mdmp::game::ViewMarks(game.marks, px, py, 0, true, screen, tags);
    mdmp::ui::Json value;
    std::string error;
    // the client writes this JSON itself, from the server's words: it must always be one
    FUZZ_EXPECT(mdmp::ui::ParseJson(view.data, &value, &error), "the marks' data is not JSON: " + error + "\n" + view.data);
}

// The messages a server sends (shared/protocol.h).
constexpr uint8_t kFirst = static_cast<uint8_t>(mdmp::Msg::Welcome);
constexpr uint8_t kCount = static_cast<uint8_t>(mdmp::Msg::PlayerLook) - kFirst + 1;

const char* const kPaths[] = {"a/ui/a.rml",   "a/ui/a.rcss", "a/b.png",      "a/f.ttf",      "../a.rml",     "a/../../b.rml",
                              "a/con.rml",    "a//b.rml",    "C:/x/a.rml",   "a\\b.rml",     "a/.rml",       "a/b.exe",
                              "a/B.RML",      "a/b.rml.",    "a/b .rml",     "a/nul",        "a:b/c.rml",    "/a/b.rml",
                              "a/ui/a.rml:x", "a/aux.png",   "a/b%2e%2e/c",  "a/\xc5\x82.rml"};

// A file list with one file, then the file itself, in pieces: right, or broken where the case says.
void SendFile(mdmp::Client& client, Game& game, fuzz::Input& in) {
    const uint8_t how = in.U8();
    const std::string path = (how & 1) ? in.Chunk(300) : in.Pick(kPaths);
    const std::string content = in.Chunk(40000);
    std::string hash = mdmp::assets::HashOf(content);
    if (how & 2) hash = in.Chunk(70);  // a name that is not the content's
    mdmp::Writer list(mdmp::Msg::Manifest);
    list.U32(in.U8());
    list.U32(1);
    list.Str(path);
    list.Str(hash);
    list.U32((how & 4) ? in.U32() : static_cast<uint32_t>(content.size()));
    mdmp::FuzzAccess::Hand(client, list.Data());
    Take(client, game, in);
    size_t at = 0;
    for (int pieces = 0; pieces < 6 && at < content.size(); pieces++) {
        const size_t length = (how & 8) ? std::min<size_t>(1 + in.U16() % 20000, content.size() - at)
                                        : std::min<size_t>(mdmp::kFileChunk, content.size() - at);
        mdmp::Writer w(mdmp::Msg::FileData);
        w.Str(hash);
        w.U32((how & 16) ? in.U32() : static_cast<uint32_t>(at));
        w.U32((how & 32) ? in.U32() : static_cast<uint32_t>(content.size()));
        w.U16(static_cast<uint16_t>(length));
        w.Bytes(content.data() + at, length);
        mdmp::FuzzAccess::Hand(client, w.Data());
        at += length;
    }
    mdmp::Writer show(mdmp::Msg::UiShow);
    show.Str("a:ui/a.rml");
    show.Str(path);
    show.U8(1);
    show.Str(in.Chunk(2000));
    mdmp::FuzzAccess::Hand(client, show.Data());
}

}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    g_root = fs::temp_directory_path() / ("mdmp_fuzz_client_" + std::to_string(enet_time_get() ^ GetCurrentProcessId()));
    fs::create_directories(g_root / "cache");
    FUZZ_EXPECT(enet_initialize() == 0, "ENet did not start");
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    static int cases = 0;
    std::error_code ec;
    if (++cases % 500 == 0) {
        fs::remove_all(g_root / "cache", ec);
        fs::create_directories(g_root / "cache", ec);
    }
    fuzz::Input in(data, size);
    mdmp::Client client(g_root / "cache", g_root / "known.txt");
    mdmp::FuzzAccess::Prepare(client);
    Game game;
    for (int op = 0; op < 64 && !in.Empty(); op++) {
        const uint8_t what = in.U8();
        if (what % 8 == 0) {
            SendFile(client, game, in);
        } else {
            const std::string body = in.Chunk(70000);
            std::vector<uint8_t> message;
            if (what % 8 != 1) message.push_back(static_cast<uint8_t>(kFirst + (what >> 3) % kCount));  // 1: the type is the case's
            message.insert(message.end(), body.begin(), body.end());
            mdmp::FuzzAccess::Hand(client, message);
        }
        Take(client, game, in);
    }
    mdmp::FuzzAccess::End(client);
    return 0;
}
