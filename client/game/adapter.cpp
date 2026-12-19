#include "adapter.h"

#include <windows.h>

#include <cmath>
#include <cstdio>

#include "../core/clock.h"
#include "own_windows.h"

namespace mdmp::game {

namespace {
constexpr double kRemoteTimeoutMs = 3000;    // no news for this long: out of sight
constexpr ULONGLONG kWorldSettleMs = 3000;  // a new world gets this long before we create anything in it
constexpr ULONGLONG kSightEveryMs = 150;    // how often it is asked whether a name's place can be seen
constexpr float kRiddenNear = 800;          // while riding the game's horse: the nearest creature within this is the server's horse under it
constexpr float kRiddenWithin = 30;         // a creature this close to the local player (sideways) is the one it rides
constexpr float kTagAboveCentre = 100;      // units over the middle of the character: just over its head
}  // namespace

Adapter::Adapter(Unreal& unreal, Avatars& avatars, GameRules& rules, PlayerControl& control, FeatureSwitches& features,
                 GameUi& windows, bool canSpawn, Link& link, Log log)
    : unreal_(unreal), avatars_(avatars), rules_(rules), control_(control), features_(features), windows_(windows),
      canSpawn_(canSpawn), link_(link), log_(std::move(log)) {
    // what this client stands in the world is never hidden with the game's: the terrain, the server's buildings, furniture
    // and fields (of the game's classes; the game hangs doors and squares on them)
    hider_.SetOurs([this](uintptr_t actor) {
        return mapTerrain_.Owns(actor) || worldBuildings_.Owns(actor) || worldFields_.Owns(actor);
    });
}

void Adapter::Latch(const char* why) {
    if (latched.exchange(true)) return;
    log_(std::string("saving and loading now stay blocked until the game is closed: ") + why);
}

void Adapter::CheckProtection() {
    if (protectionFailed || rules_.Failure().empty()) return;
    failure_ = rules_.Failure();
    protectionFailed = true;
}

void Adapter::DropMeasurement() {
    std::lock_guard<std::mutex> lock(link_.mutex);
    link_.localFresh = false;
}

// The server did not accept the movement: the character goes back. Until the server hears so, with the correction's
// number, it keeps the character where it was last accepted.
void Adapter::Correct(const LocalPlayer& player, const PlayerObjects& objects) {
    if (!correction_ || !latched || !player.inWorld || entry_.Left() || entry_.Switching()) return;
    const Command command = std::move(*correction_);
    correction_.reset();
    const SpawnPlace& to = command.place;
    control_.PutBack(unreal_, objects, to.x, to.y, to.z, to.yaw, log_);  // refused: the server sees it has not moved
    DropMeasurement();
    log_("the server put the character back (correction " + std::to_string(command.epoch) + ")");
    link_.reports.Push({Report::Kind::Corrected, command.epoch});
}

// In the order the network thread gave them: the rules of a world come before the way into it.
void Adapter::TakeCommands() {
    for (Command& command : link_.commands.TakeAll()) {
        switch (command.kind) {
        case Command::Kind::Welcome: welcomed_ = true; break;
        case Command::Kind::Features:
            serverFeatures_ = std::move(command.features);
            ApplyFeatures();
            break;
        case Command::Kind::Enter:
            correction_.reset();  // a new way into the world replaces it
            entry_.Ask(command.epoch, command.place);
            break;
        case Command::Kind::Correct: correction_ = std::move(command); break;
        case Command::Kind::Life:
            alive_ = command.alive;
            if (!command.alive) correction_.reset();  // a dead character is not moved about
            control_.SetDead(!command.alive);
            break;
        case Command::Kind::Ride: riding_.Want(command.alive); break;
        case Command::Kind::Terrain:
            terrainHides_ = command.alive && !command.pieces.empty();
            mapTerrain_.Want(std::move(command.pieces), command.alive);
            ApplyFeatures();
            break;
        case Command::Kind::TerrainEdits: mapTerrain_.Edit(command.strokes, command.alive); break;
        case Command::Kind::Frozen: control_.Freeze(command.frozen, command.swing); break;
        case Command::Kind::Hand: control_.Hold(command.row); break;
        case Command::Kind::Carry: avatars_.CarryOwn(command.row, command.count); break;
        case Command::Kind::Wear: avatars_.WearOwn(command.worn, command.outfitted, command.outfit); break;
        case Command::Kind::Armed: control_.Arm(command.alive, command.ranged); break;
        case Command::Kind::Arrow: avatars_.ArrowFlies(command.arrowId, command.player, command.arrow); break;
        case Command::Kind::ArrowEnd: avatars_.ArrowEnded(command.arrowId, command.how, command.arrow); break;
        case Command::Kind::Attack: control_.Attack(command.phase, command.blow); break;
        case Command::Kind::Guard: control_.Guard(command.alive); break;
        case Command::Kind::Hurt: control_.Hurt(command.frozen, command.amount); break;
        case Command::Kind::PlayerSwing: avatars_.Swing(command.player, command.phase, command.blow); break;
        case Command::Kind::PlayerGuard: avatars_.Guard(command.player, command.alive, command.blow); break;
        case Command::Kind::ServerGone:
            entry_.ServerGone();
            riding_.Forget();
            mapTerrain_.Want({}, false);
            avatars_.CarryOwn({}, 0);
            avatars_.WearOwn({}, false, {});
            control_.Freeze(false);  // nobody is there to let it go
            control_.Hold({});
            control_.Arm(false);
            creator_.Hide();
            marksShown_ = false;  // its windows are all gone
            break;
        case Command::Kind::Placing:
            placeRow_ = command.row;
            placeFlags_ = command.placeFlags;
            placeRequest_++;
            break;
        case Command::Kind::Creator:
            if (command.creatorOn) creator_.Show(command.creator, command.camera);
            else creator_.Hide();
            break;
        }
    }
}

void Adapter::Tick() {
    LocalPlayer player;
    PlayerObjects objects;
    const double frameTime = NowMs();
    if (!unreal_.ReadLocalPlayer(&player, &objects)) return;
    const std::string where = player.world + " / " + player.pawnClass + (player.inWorld ? "" : " (not in the game world)") +
                              (player.attached ? " (attached)" : "");
    if (where != lastWhere_) log_("player: " + (lastWhere_ = where));

    TakeCommands();
    std::map<uint16_t, Remote> wanted;
    {
        std::lock_guard<std::mutex> lock(link_.mutex);
        link_.local = player;
        link_.localTime = frameTime;
        link_.localFresh = true;
        if (link_.filesRevision != filesSeen_) {
            filesSeen_ = link_.filesRevision;
            avatars_.SetFiles(link_.files);
            mapTerrain_.SetFiles(link_.files);
        }
        if (link_.hooksChanged) {
            link_.hooksChanged = false;
            rules_.SetExtraRules(link_.hooks);
        }
        float nearestAway = 1e30f;
        uint16_t nearestCreature = 0;
        for (auto& [id, track] : link_.remotes) {
            MoveState state;
            if (removing || frameTime - track.LastArrival() >= kRemoteTimeoutMs || !track.Sample(frameTime, &state)) continue;
            // the animal under this very player (the server puts it exactly where its rider is) is not drawn for the rider:
            // its own camera would sit inside the horse; the others see both
            const auto look = link_.looks.find(id);
            if (look != link_.looks.end() && !look->second.creature.empty() && std::fabs(state.x - player.x) < kRiddenWithin &&
                std::fabs(state.y - player.y) < kRiddenWithin)
                continue;
            Remote& remote = wanted[id];
            remote.state = state;
            if (look != link_.looks.end()) remote.look = look->second;
            if (look != link_.looks.end() && !look->second.creature.empty()) {
                const float away = std::hypot(state.x - player.x, state.y - player.y);
                if (away < nearestAway) nearestAway = away, nearestCreature = id;
            }
        }
        // While the character rides the game's own horse, the animal of the server under it is not drawn either, however
        // far behind its rider the smoothed track of it lags (a gallop: a metre or more): two horses in one otherwise.
        if (!riding_.Active() && !riding_.Wanted()) ownHorse_ = 0;
        else if (!ownHorse_ || !wanted.count(ownHorse_)) ownHorse_ = nearestAway < kRiddenNear ? nearestCreature : 0;
        if (ownHorse_) wanted.erase(ownHorse_);
    }
    if (welcomed_ && player.inWorld) Latch("the player is in a world while this client is on a server");
    if (removing) {
        if (removed) return;
        if (!latched) {
            if (canSpawn_) avatars_.RemoveAll(unreal_, log_);
            hooksGone = rules_.Remove(unreal_, log_);
            removed = true;
            return;
        }
        removing = false;  // too late to take the rules out: they stay
        refused = true;
    }
    rules_.Guard(unreal_, log_);  // also while a map is loading
    CheckProtection();
    if (!player.inWorld) avatars_.Forget();  // leaving the world destroys its actors
    // nothing is touched while the engine starts up, or in the first moments of a map
    if (!objects.world || !objects.gameInstance || player.world == "Map_Init") {
        worldSince_ = 0;
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (objects.world != world_ || !worldSince_) {
        world_ = objects.world;
        worldSince_ = now;
    }
    if (now - worldSince_ < kWorldSettleMs) return;
    // the switched blocks follow the server's rules (the book is blocked only while no screen of the game is open)
    const bool screenOpen = player.inWorld && PlayerControl::ScreenOpen(unreal_, objects);
    features_.Settle(screenOpen);
    rules_.Tick(unreal_, objects.world, log_);
    CheckProtection();
    ControlPlayer(player, objects);
    link_.blow = static_cast<uint8_t>(control_.AimedBlow());
    link_.pitch = control_.AimPitch();
    link_.aimYaw = control_.AimYaw();
    Correct(player, objects);
    Travel(player, objects, now, KeepTerrain(player, objects));
    if (canSpawn_ && player.inWorld && !entry_.Left() && !entry_.Switching()) {
        avatars_.OwnBow(control_.BowDraw(), control_.RiderDraws());
        avatars_.OwnNock(control_.Nocked());
        int fenceDir = -1;
        float fencePhase = 0;
        bool fenceBlock = false;
        const bool sword = control_.Fence(&fenceDir, &fencePhase, &fenceBlock);
        avatars_.OwnSword(sword, fenceDir, fencePhase, fenceBlock);
        avatars_.Update(unreal_, objects, wanted, log_);
        AimBow(player);
        riding_.Tick(unreal_, features_, player, objects, !screenOpen && !windows_.InputTaken(), log_);
        if (riding_.TakeGotOff()) link_.reports.Push(Report{Report::Kind::GotOff});
    } else if (!player.inWorld) {
        riding_.Forget();  // a world was left: the horse went with it
    }
    ShowBlows(latched && player.inWorld && !entry_.Left() && !entry_.Switching() && alive_ && control_.Fencing() &&
              !windows_.InputTaken());
    ShowSight(latched && player.inWorld && !entry_.Left() && !entry_.Switching() && alive_ && control_.Aiming() &&
              !windows_.InputTaken());
    if (latched && player.inWorld && !entry_.Left() && !entry_.Switching()) {
        Resources(objects);
        Buildings(player, objects);
        ShowWorld(player, objects, wanted);
    } else {
        HideMarks();
        if (!player.inWorld) {
            resources_.Forget();  // what was done to a world goes with it
            worldBuildings_.Forget();
            worldFields_.Forget();
            link_.placing = false;
        }
    }
    const float turned = windows_.TakeTurn();
    if (latched && player.inWorld && !entry_.Left() && !entry_.Switching()) {
        creator_.Turn(turned);
        creator_.Tick(unreal_, objects, log_);
    } else {
        creator_.Forget();
    }
}

void Adapter::Resources(const PlayerObjects& objects) {
    std::vector<ResourceKind> kinds;
    std::set<ResourceRef> taken, falling;
    uint32_t revision;
    {
        std::lock_guard<std::mutex> lock(link_.mutex);
        kinds = link_.resourceKinds;
        revision = link_.takenRevision;
        taken = link_.taken;
        falling.swap(link_.falling);
    }
    resources_.Fall(falling);
    // nothing is looked for through a window of the server, or by the dead
    resourceTarget_ = resources_.Tick(unreal_, objects, kinds, taken, revision, alive_ && !windows_.InputTaken(), log_);
}

void Adapter::Buildings(const LocalPlayer& player, const PlayerObjects& objects) {
    std::map<uint32_t, Building> wanted;
    uint32_t revision;
    PlaceKeys keys;
    {
        std::lock_guard<std::mutex> lock(link_.mutex);
        wanted = link_.buildings;
        revision = link_.buildingsRevision;
        keys = std::exchange(link_.placeKeys, PlaceKeys{});
    }
    worldBuildings_.Tick(unreal_, objects, wanted, revision, log_);
    // nothing is placed through a window of the server, or by the dead
    if (windows_.InputTaken()) keys = PlaceKeys{};
    // a field is marked out with the game's field ghost (client/game/fields.h), the rest with the others
    const bool field = (placeFlags_ & kPlaceField) != 0;
    const std::string row = alive_ ? placeRow_ : std::string();
    if (auto answer = worldBuildings_.Place(unreal_, player, objects, field ? std::string() : row, placeFlags_,
                                             placeRequest_, keys, log_))
        Answered(*answer);
    Fields(player, objects, field ? row : std::string(), keys);
    link_.placing = !worldBuildings_.Hint().empty() || !worldFields_.Hint().empty();
}

// With an arrow on the string the shot leaves from there, at what the middle of the screen is on; the server is told
// both with the release.
void Adapter::AimBow(const LocalPlayer& player) {
    uint64_t from = static_cast<uint64_t>(kNoArrowFrom);
    Avatars::Shot shot;
    if (avatars_.OwnShot(&shot)) {
        const auto cm = [](float v) { return static_cast<uint16_t>(static_cast<int16_t>(std::clamp(v, -30000.0f, 30000.0f))); };
        from = static_cast<uint64_t>(cm(shot.x - player.x)) | static_cast<uint64_t>(cm(shot.y - player.y)) << 16 |
               static_cast<uint64_t>(cm(shot.z - player.z)) << 32;
        link_.pitch = static_cast<int16_t>(std::clamp(shot.pitch * 10.0f, -900.0f, 900.0f));
        link_.aimYaw = static_cast<int16_t>(std::clamp(shot.yaw * 10.0f, -1800.0f, 1800.0f));
    }
    link_.arrowFrom = from;
}

void Adapter::Answered(const PlaceAnswer& answer) {
    placeRow_.clear();
    Report report{Report::Kind::Placed};
    report.row = answer.row;
    report.confirmed = answer.confirmed;
    report.place.x = answer.x;
    report.place.y = answer.y;
    report.place.z = answer.z;
    report.place.yaw = answer.yaw;
    report.across = answer.across;
    report.along = answer.along;
    link_.reports.Push(std::move(report));
}

void Adapter::Fields(const LocalPlayer& player, const PlayerObjects& objects, const std::string& row,
                     const PlaceKeys& keys) {
    std::map<uint32_t, Field> wanted;
    std::array<std::string, kFieldStates> prompts;
    uint32_t revision;
    {
        std::lock_guard<std::mutex> lock(link_.mutex);
        wanted = link_.fields;
        prompts = link_.fieldPrompts;
        revision = link_.fieldsRevision;
    }
    worldFields_.Tick(unreal_, objects, wanted, revision, log_);
    if (auto answer = worldFields_.Place(unreal_, player, objects, row, placeRequest_, keys, log_)) Answered(*answer);
    // nothing is worked on through a window of the server, by the dead, or while something is placed
    fieldTarget_ = alive_ && !windows_.InputTaken() && placeRow_.empty() ? WorldFields::At(player, wanted, prompts)
                                                                         : WorldFields::Target();
}

void Adapter::ShowSight(bool shown) {
    if (shown == sightShown_) return;
    sightShown_ = shown;
    if (shown)
        windows_.ShowOwn(kSightDoc, kSightPath, kSightRml, false, "{}", true);
    else
        windows_.Hide(kSightDoc);
}

void Adapter::ShowBlows(bool shown) {
    if (!shown) {
        if (blowsShown_) {
            blowsShown_ = false;
            windows_.Hide(kBlowsDoc);
        }
        return;
    }
    const std::string data = std::string("{\"dir\":\"") + kBlowNames[static_cast<int>(control_.AimedBlow()) % kBlows] +
                             "\",\"block\":" + (control_.Blocking() ? "true" : "false") +
                             ",\"mounted\":" + (control_.Mounted() ? "true" : "false") + "}";
    if (!blowsShown_) {
        blowsShown_ = true;
        blowsData_ = data;
        windows_.ShowOwn(kBlowsDoc, kBlowsPath, kBlowsRml, false, data, true);
        return;
    }
    if (data == blowsData_) return;
    blowsData_ = data;
    windows_.SetData(kBlowsDoc, data);
}

void Adapter::HideMarks() {
    link_.useTarget = 0;
    resourceTarget_ = {};
    fieldTarget_ = {};
    {
        std::lock_guard<std::mutex> lock(link_.mutex);
        link_.resourceTarget = {};
        link_.fieldTarget = {};
    }
    if (!marksShown_ || marksData_ == NoMarks().data) return;
    marksData_ = NoMarks().data;
    windows_.SetData(kMarksDoc, marksData_);
}

std::vector<NameTag> Adapter::Names(const LocalPlayer& player, const PlayerObjects& objects,
                                    const std::map<uint16_t, Remote>& others) {
    std::vector<NameTag> tags;
    const ULONGLONG now = GetTickCount64();
    for (const auto& [id, remote] : others) {
        if (remote.look.tag.empty() || !avatars_.Shows(id)) continue;
        NameTag tag{remote.state.x, remote.state.y, remote.state.z + kTagAboveCentre, remote.look.tag, remote.look.tagColor,
                    remote.look.tagRange, false};
        if (!TagInRange(tag, player.x, player.y, player.z)) continue;
        Sight& sight = sight_[id];
        if (!sight.asked || now - sight.asked >= kSightEveryMs) {
            sight = {now, control_.Sees(unreal_, objects, tag.x, tag.y, tag.z)};
        }
        tag.seen = sight.seen;
        tags.push_back(std::move(tag));
    }
    return tags;
}

void Adapter::ShowWorld(const LocalPlayer& player, const PlayerObjects& objects, const std::map<uint16_t, Remote>& others) {
    std::map<uint32_t, Mark> marks;
    Link::WorldTime time;
    {
        std::lock_guard<std::mutex> lock(link_.mutex);
        marks = link_.marks;
        time = link_.time;
    }
    double seconds = 0;
    if (time.on) seconds = std::fmod(time.seconds + (NowMs() - time.toldMs) / 1000.0 * time.rate, 86400.0);
    control_.KeepTime(unreal_, time.on, seconds, time.date, log_);
    // a window of the server over them: nothing to mark, nothing to use, no names
    const bool covered = windows_.InputTaken();
    const std::vector<NameTag> names = covered ? std::vector<NameTag>() : Names(player, objects, others);
    const std::string hint = covered ? std::string()
                             : worldBuildings_.Hint().empty() ? worldFields_.Hint() : worldBuildings_.Hint();
    if (marks.empty() && names.empty() && !resourceTarget_.on && !fieldTarget_.on && hint.empty()) {
        HideMarks();
        return;
    }
    if (!marksShown_) {
        marksShown_ = true;
        marksData_ = NoMarks().data;
        windows_.ShowOwn(kMarksDoc, kMarksPath, kMarksRml, false, marksData_, true);
    }
    MarksView view = NoMarks();
    if (!covered)
        view = ViewMarks(marks, player.x, player.y, player.z, alive_,
                         [&](float x, float y, float z, float* screenX, float* screenY) {
                             return control_.Project(unreal_, objects, x, y, z, screenX, screenY);
                         },
                         names,
                         fieldTarget_.on      ? fieldTarget_.prompt
                         : resourceTarget_.on ? resourceTarget_.prompt
                                              : std::string(),
                         hint);
    link_.useTarget = view.target;
    {
        std::lock_guard<std::mutex> lock(link_.mutex);
        // a place of the server's comes before a square of a field, and that before a thing of the game's world
        link_.fieldTarget = !covered && !view.target && alive_ ? fieldTarget_ : WorldFields::Target();
        link_.resourceTarget =
            !covered && !view.target && alive_ && !fieldTarget_.on ? resourceTarget_ : WorldResources::Target();
    }
    if (view.data == marksData_) return;
    marksData_ = view.data;
    windows_.SetData(kMarksDoc, marksData_);
}

// The character in a multiplayer world (client/game/player_control.h).
void Adapter::ControlPlayer(const LocalPlayer& player, const PlayerObjects& objects) {
    for (const Rule& order : rules_.TakeOrders()) {  // research builds only: there are none otherwise
#ifdef MDMP_RESEARCH
        if (order.owner == "season" && player.inWorld) {
            SeasonOrder(unreal_, order.name, order.arguments, log_);
            continue;
        }
        if (order.owner == "building" && player.inWorld) {
            buildings_.Order(unreal_, player, objects, order.name, order.arguments, log_);
            continue;
        }
        if (order.owner == "furniture" && player.inWorld) {
            furniture_.Order(unreal_, player, objects, order.name, order.arguments, log_);
            continue;
        }
        if (order.owner == "field" && player.inWorld) {
            field_.Order(unreal_, player, objects, order.name, order.arguments, log_);
            continue;
        }
        if (order.owner == "tools" && player.inWorld) {
            tools_.Order(unreal_, objects, control_, order.name, order.arguments, log_);
            continue;
        }
        if (order.owner == "model" && player.inWorld) {
            avatars_.ResearchModel(order.name, order.arguments);
            continue;
        }
        if (order.owner == "carry" && player.inWorld) {
            avatars_.Research(order.name, order.arguments, log_);
            continue;
        }
        if (order.owner == "terrain" && player.inWorld) {
            terrain_.Order(unreal_, player, objects, order.name, order.arguments, log_);
            continue;
        }
        if (order.owner == "foliage" && player.inWorld) {
            foliage_.Order(unreal_, objects, order.name, order.arguments, log_);
            continue;
        }
        if (order.owner == "world" && player.inWorld) {
            hider_.Order(unreal_, objects.world, order.name, log_);
            continue;
        }
#endif
        if (order.owner != "player" || !player.inWorld) {
            log_("order " + order.owner + "." + order.name + " refused: no character in the world");
            continue;
        }
        const auto& a = order.arguments;
        if (order.name == "teleport" && a.size() == 4)
            control_.Teleport(unreal_, objects, static_cast<float>(a[0]), static_cast<float>(a[1]), static_cast<float>(a[2]),
                              static_cast<float>(a[3]), log_);
        else if (order.name == "look" && a.size() == 2)
            control_.Look(unreal_, objects, static_cast<float>(a[0]), static_cast<float>(a[1]), log_);
        else if (order.name == "freeze" && a.size() == 1) control_.Freeze(a[0] != 0);
#ifdef MDMP_RESEARCH
        else if (order.name == "mark" && a.size() == 3) ShowMarker(a);
        else if (order.name == "sway" && a.size() == 3) {  // degrees a second at most, pitch, yaw in the middle; 0 stops
            swaySpeed_ = static_cast<float>(a[0]);
            swayPitch_ = static_cast<float>(a[1]);
            swayYaw_ = static_cast<float>(a[2]);
            swaySince_ = GetTickCount64();
        }
#endif
        else log_("order " + order.owner + "." + order.name + " is not known");
    }
    if (player.inWorld) hider_.Tick(unreal_, objects.world, log_);
    if (latched && player.inWorld && !entry_.Left()) {
        control_.Tick(unreal_, objects, log_);
        control_.HoldInput(unreal_, objects, windows_.InputTaken(), log_);
    }
#ifdef MDMP_RESEARCH
    if (player.inWorld) FollowMarker(objects);
    if (player.inWorld) buildings_.Tick(unreal_, player, objects, log_);
    if (player.inWorld) furniture_.Tick(unreal_, player, objects, log_);
    if (player.inWorld) field_.Tick(unreal_, player, objects, log_);
    if (player.inWorld) terrain_.Tick(unreal_, player, objects, log_);
#endif
}

// The server's features, but on a map whose terrain hides the game's world never the game's villagers and animals: they
// would come to their places in the valley, which is not there.
void Adapter::ApplyFeatures() {
    std::set<std::string> on = serverFeatures_;
    if (terrainHides_) on.erase("npcs"), on.erase("animals");
    features_.Apply(on);
}

bool Adapter::KeepTerrain(const LocalPlayer& player, const PlayerObjects& objects) {
    if (!latched || !player.inWorld || entry_.Left()) return true;
    if (!mapTerrain_.Tick(unreal_, objects, avatars_, log_)) return false;
    return !mapTerrain_.HidesGame() || hider_.On() || hider_.Start(unreal_, objects.world, log_);
}

// Into the world, to another map, back to the menu: as client/game/entry.h decides.
void Adapter::Travel(const LocalPlayer& player, const PlayerObjects& objects, ULONGLONG now, bool groundReady) {
    if (protectionFailed) return;  // with the protection gone, nothing of the game is set in motion
    Entry::Situation situation;
    situation.now = now;
    situation.mainMenu = player.world == "Map_MainMenu";
    situation.menuFor = situation.mainMenu ? now - worldSince_ : 0;
    situation.inWorld = player.inWorld;
    situation.rulesInPlace = rules_.Complete();
    situation.groundReady = groundReady;
    const Entry::Action action = entry_.Step(situation);
    switch (action.kind) {
    case Entry::Action::Kind::None:
        if (!action.why.empty()) log_(action.why);
        break;
    case Entry::Action::Kind::JoinMap: Join(action.map, objects); break;
    case Entry::Action::Kind::ReturnToMenu: {
        if (!latched) break;  // a client that never took the game into a world takes it nowhere
        log_(action.why + ": back to the main menu");
        // what the Esc menu's "Menu główne" calls; the game's intro stays skipped, as set when joining
        std::string why;
        if (!unreal_.CallByName(unreal_.Member(objects.world, "AuthorityGameMode"), "ReturnToMainMenu", {0}, &why))
            log_("the way back to the main menu failed: " + why);
        break;
    }
    case Entry::Action::Kind::Arrive:
        if (action.place.hasPlace)
            control_.Teleport(unreal_, objects, action.place.x, action.place.y, action.place.z, action.place.yaw, log_);
        DropMeasurement();  // taken before the teleport: it would be the first thing the server hears from the new entry
        log_("in the world, as the server asked (entry " + std::to_string(action.epoch) + ")");
        link_.reports.Push({Report::Kind::Arrived, action.epoch});
        break;
    case Entry::Action::Kind::Left:
        log_("left the multiplayer world for the main menu");
        link_.reports.Push({Report::Kind::LeftWorld});
        break;
    }
}

// From the main menu straight into a new world, without a click: the calls the game's own start and load menus make.
void Adapter::Join(const std::string& mapName, const PlayerObjects& objects) {
    const MapChoice* map = FindMap(mapName);
    if (!map) {  // the client core lets only maps of the list through
        log_("not joining the world: this client does not know the map '" + mapName + "'");
        return;
    }
    Latch("entering the multiplayer world");  // before the first step: from here on there is no way back
    const uintptr_t mode = unreal_.Member(objects.world, "AuthorityGameMode");
    // Not the game mode's StartGame: it sets the map itself and so overrides the choice.
    struct Step {
        uintptr_t target;
        const char* function;
        std::vector<int64_t> arguments;
    };
    const Step steps[] = {{objects.gameInstance, "SetSkipIntro", {1}},
                          {objects.gameInstance, "SetSkipMainMenu", {1}},
                          {objects.gameInstance, "SetFromSave_BPI", {0}},
                          {mode, "SetMapToLoad_BPI", {map->gameValue}},
                          {mode, "LoadMap_BPI", {0}}};  // 0 = not as a host of the game's own co-op
    log_("joining the world: map " + mapName);
    for (const Step& step : steps) {
        std::string why;
        if (!unreal_.CallByName(step.target, step.function, step.arguments, &why)) {
            log_(std::string("joining the world failed at ") + step.function + ": " + why);
            return;
        }
    }
}

#ifdef MDMP_RESEARCH
namespace {
constexpr const char* kMarkDoc = "mdmp:mark";
}

void Adapter::ShowMarker(const std::vector<int64_t>& a) {
    mark_ = {static_cast<float>(a[0]), static_cast<float>(a[1]), static_cast<float>(a[2])};
    marking_ = a[0] != 0 || a[1] != 0 || a[2] != 0;
    markLogged_ = false;
    if (!marking_) return windows_.Hide(kMarkDoc);
    windows_.ShowOwn(kMarkDoc, "mdmp/mark.rml", R"RML(<rml><head><style>
.mark { position: absolute; width: 22px; height: 22px; margin-left: -14px; margin-top: -14px; border: 3px #ff2020;
        border-radius: 14px; }
.dot { position: absolute; width: 4px; height: 4px; margin-left: -2px; margin-top: -2px; background-color: #ff2020; }
</style></head><body data-model="server">
<div class="mark" data-if="on" data-style-left="x + 'px'" data-style-top="y + 'px'"></div>
<div class="dot" data-if="on" data-style-left="x + 'px'" data-style-top="y + 'px'"></div>
</body></rml>)RML", false, R"({"on":false,"x":0,"y":0})");
}

void Adapter::FollowMarker(const PlayerObjects& objects) {
    if (swaySpeed_ != 0) {
        constexpr float kEachWay = 15.0f;  // degrees; fastest when it passes the middle
        const float seconds = static_cast<float>(GetTickCount64() - swaySince_) / 1000.0f;
        control_.Look(unreal_, objects, swayPitch_, swayYaw_ + kEachWay * std::sin(swaySpeed_ / kEachWay * seconds), log_);
    }
    if (!marking_) return;
    float x = 0, y = 0;
    const bool on = control_.Project(unreal_, objects, mark_[0], mark_[1], mark_[2], &x, &y);
    char data[96];
    std::snprintf(data, sizeof(data), "{\"on\":%s,\"x\":%.1f,\"y\":%.1f}", on ? "true" : "false", x, y);
    windows_.SetData(kMarkDoc, data);
    if (!markLogged_ && ++markFrames_ > 30) {
        markLogged_ = true;
        markFrames_ = 0;
        log_(std::string("mark on the screen: ") + data);
    }
}
#endif

}  // namespace mdmp::game
