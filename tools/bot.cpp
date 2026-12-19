// A player without a game, for tests: joins, takes the server's rules, downloads the files, goes into the world when the
// server asks, and walks in a circle there.
//   mdmp_bot --server 127.0.0.1:7777 --name Bot [--seconds 10] [--press ACTION] [--key NAME] [--cache DIR] [--watch 1]
// --choose a,b,c clicks these in a new character's creator before "done", e.g. next_body,tab_hair,next_hair.
// --key presses that key once (down and up) when the server asks to hear about it (Lua's bindKey), e.g. --key f2.
// --cheat speed (walks straight on at 2000 cm/s) or --cheat teleport (jumps 30 m every 3 s) tests the movement check;
// the bot goes back where a correction puts it, unless --obey 0.
// --auth login:ACCOUNT:PASSWORD (or register:...) answers the first window of the "login" resource or of the rp gamemode.
// For test accounts only: a password on a command line can be seen by others on this computer.
// --character "First Last" plays in the rp gamemode: it takes the account's first character, making this one if there is
// none (and keeps the look a new one gets). --stand 1 stays where it entered the world instead of walking.
// --watch 1 prints once a second where the server says the others are (needs a view_distance that reaches them from the origin).
// --commands FILE does what is written into FILE while the bot runs, line by line as it is added:
//   chat TEXT                 presses T and sends TEXT (the rp chat; "/..." is a command)
//   ui DOC ACTION [name=value ...]   a click in a window the server shows (values without spaces; "_" stands for one)
//   use LABEL                 uses the place of the world with this label, or whose prompt begins so (a piece of
//                             furniture has no label)
//   key NAME                  presses that key once (down and up)
//   at X Y Z YAW              stands there from now on (with --stand 1; the server needs movement_check off or log)
//   gather LAYER X Y Z        asks for a tree, plant or stone of the game's world (the rp gamemode's gathering)
//   place X Y Z YAW           ends the placing the server asked for (setPlayerPlacing): the building goes there
//   field X Y Z ACROSS ALONG  ... a field: its corner of the least x and y, and its size in squares
//   work FIELD SQUARE         asks to work on a square (from 0) of a field the server told of
//   place cancel              ... or gives it up
//   walk X Y Z SPEED          walks there from where it stands, SPEED cm/s (with --stand 1, as `at`)
//   swing [DIR]               swings the weapon in its hand (when the server armed it), the way it faces; DIR: right
//                             (the default), left, overhead or thrust
//   ready [DIR]               winds a blow up (and holds it) ...
//   release [DIR]             ... lets it go (it lands when the least wind-up is over)
//   feint                     ... or lowers it without a blow
//   guard 1|0 [SIDE]          holds the weapon up to block on a side (as DIR; the default: left, against a blow from the
//                             right), or lowers it
// --follow 1 walks a circle (--radius cm, default 250) around the first other player it sees, to be seen in the game
// (the server needs movement_check off: it jumps there).
// --gaits 1 (with --follow) takes turns every 8 s: stand (facing the player), walk, run, sprint, walk backwards.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "../client/core/client.h"
#include "../client/core/clock.h"
#include "../client/core/paths.h"

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string server = "127.0.0.1:7777", name = "Bot", press, key, auth, cheat, character, commands, choose;
    bool stand = false, made = false, picked = false, dressed = false;
    std::filesystem::path cache = mdmp::ClientDirectory() / "bot-cache";
    int seconds = 10;
    bool watch = false, follow = false, gaits = false, obey = true;
    int corrections = 0;
    float cheatX = 0;
    float walkX = 0, walkY = 0, walkZ = 0, pace = 0;  // the command walk: where to, and how fast (0 = it stands)
    uint32_t jumped = 0;
    int phase = -1;
    uint32_t lastWatch = 0;
    float radius = 250.0f, angle = 0.0f;
    int target = -1;
    mdmp::MoveState centre;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string a = argv[i], v = argv[i + 1];
        if (a == "--server") server = v;
        else if (a == "--name") name = v;
        else if (a == "--press") press = v;
        else if (a == "--key") key = v;
        else if (a == "--cheat") cheat = v;
        else if (a == "--obey") obey = v != "0";
        else if (a == "--auth") auth = v;
        else if (a == "--commands") commands = v;
        else if (a == "--character") character = v;
        else if (a == "--choose") choose = v;
        else if (a == "--stand") stand = v == "1";
        else if (a == "--seconds") seconds = std::atoi(v.c_str());
        else if (a == "--cache") cache = v;
        else if (a == "--watch") watch = v == "1";
        else if (a == "--follow") follow = v == "1";
        else if (a == "--gaits") gaits = v == "1";
        else if (a == "--radius") radius = static_cast<float>(std::atof(v.c_str()));
    }
    std::string host;
    uint16_t port = 7777;
    if (!mdmp::SplitAddress(server, &host, &port)) return 2;
    mdmp::Client client(cache);
    std::string error;
    if (!client.Connect(host, port, name, &error)) {
        std::printf("connect: %s\n", error.c_str());
        return 1;
    }
    using Type = mdmp::ClientEvent::Type;
    const uint32_t start = enet_time_get();
    double lastMove = 0;
    size_t seen = 0;
    bool joined = false, spawned = false;
    mdmp::SpawnPlace entry;
    // --commands: lines of the file already done, the places the server has told of, and what waits for the chat's line
    size_t done = 0;
    uint32_t looked = 0;
    std::map<uint32_t, std::string> places;  // id -> label, those there now
    std::map<uint32_t, std::string> prompts;  // ... and what each says when it can be used
    std::deque<std::string> chat;
    std::string placing;  // the building the server asked to be placed
    const std::string kInput = "rp_chat:ui/input.rml";
    const auto blowIn = [](std::istream& in, mdmp::Blow otherwise) {
        std::string name;
        if (in >> name)
            for (uint8_t i = 0; i < mdmp::kBlows; ++i)
                if (name == mdmp::kBlowNames[i]) return static_cast<mdmp::Blow>(i);
        return otherwise;
    };
    const auto run = [&](const std::string& line) {
        std::istringstream in(line);
        std::string what, rest;
        in >> what;
        if (what == "chat" || what == "use") std::getline(in >> std::ws, rest);
        if (what == "chat") {
            chat.push_back(rest);
            client.Key("t", true);
            client.Key("t", false);
        } else if (float x = 0, y = 0, z = 0, yaw = 0; what == "at" && (in >> x >> y >> z >> yaw)) {
            entry.x = x;
            entry.y = y;
            entry.z = z;
            entry.yaw = yaw;
            pace = 0;
        } else if (float toX = 0, toY = 0, toZ = 0, speed = 0; what == "walk" && (in >> toX >> toY >> toZ >> speed)) {
            walkX = toX, walkY = toY, walkZ = toZ, pace = speed;
        } else if (std::string one; what == "key" && (in >> one)) {
            client.Key(one, true);
            client.Key(one, false);
        } else if (what == "swing") {
            client.Swing(blowIn(in, mdmp::Blow::Right));
        } else if (what == "ready" || what == "release") {
            client.Swing(what == "ready" ? mdmp::kSwingReady : mdmp::kSwingRelease, blowIn(in, mdmp::Blow::Right));
        } else if (what == "feint") {
            client.Swing(mdmp::kSwingStop, mdmp::Blow::Right);
        } else if (int on = 0; what == "guard" && (in >> on)) {
            client.Guard(on != 0, blowIn(in, mdmp::Blow::Left));
        } else if (std::string layer; what == "gather") {
            float x = 0, y = 0, z = 0;
            if (!(in >> layer >> x >> y >> z)) return;
            client.UseResource(layer, x, y, z);
        } else if (float west = 0, north = 0, ground = 0;
                   what == "field" && !placing.empty() && (in >> west >> north >> ground)) {
            int across = 0, along = 0;
            if (in >> across >> along) client.Placed(true, placing, west, north, ground, 0, across, along);
        } else if (uint32_t field = 0; what == "work" && (in >> field)) {
            int square = 0;
            if (in >> square) client.UseField(field, square);
        } else if (std::string first; what == "place" && !placing.empty() && (in >> first)) {
            float y = 0, z = 0, yaw = 0;
            if (first == "cancel") client.Placed(false, placing, 0, 0, 0, 0);
            else if (in >> y >> z >> yaw) client.Placed(true, placing, std::strtof(first.c_str(), nullptr), y, z, yaw);
            else return;
        } else if (what == "use") {
            auto found = std::find_if(places.begin(), places.end(), [&](const auto& one) { return one.second == rest; });
            if (found == places.end())
                found = std::find_if(places.begin(), places.end(), [&](const auto& one) {
                    const auto prompt = prompts.find(one.first);
                    return !rest.empty() && prompt != prompts.end() && prompt->second.rfind(rest, 0) == 0;
                });
            if (found == places.end()) {
                std::printf("cannot do: %s (no such place now)\n", line.c_str());
                return;
            }
            client.Interact(found->first);
        } else if (what == "ui") {
            std::string doc, action, pair;
            in >> doc >> action;
            std::vector<std::pair<std::string, std::string>> values;
            while (in >> pair) {
                const size_t equals = pair.find('=');
                std::string value = equals == std::string::npos ? std::string() : pair.substr(equals + 1);
                std::replace(value.begin(), value.end(), '_', ' ');
                values.emplace_back(pair.substr(0, equals), value);
            }
            client.UiEvent(doc, action, values);
        } else {
            std::printf("cannot do: %s\n", line.c_str());
            return;
        }
        std::printf("did: %s\n", line.c_str());
    };
    while (!client.Closed() && enet_time_get() - start < static_cast<uint32_t>(seconds) * 1000) {
        client.Poll(1);
        mdmp::ClientEvent e;
        while (client.NextEvent(&e)) {
            switch (e.type) {
            case Type::Welcome: joined = true; std::printf("joined '%s' as %u\n", e.text.c_str(), e.id); break;
            case Type::Rejected: std::printf("rejected: %s\n", e.text.c_str()); break;
            case Type::Disconnected: std::printf("disconnected %s\n", e.text.c_str()); break;
            case Type::Policy: {
                std::vector<std::string> missing;
                std::string on;
                for (const auto& feature : e.features) {
                    on += (on.empty() ? "" : ", ") + feature;
                    if (!mdmp::IsFeature(feature)) missing.push_back(feature);
                }
                std::printf("rules %u: on: %s\n", e.number, on.empty() ? "nothing" : on.c_str());
                client.AckPolicy(e.number, missing);
                break;
            }
            case Type::EnterWorld:
                // a bot has no world to load: it is there at once
                entry = e.place;
                cheatX = entry.x;
                std::printf("enter world %u: map %s%s\n", e.number, e.place.map.c_str(), e.place.hasPlace ? " at a place" : "");
                client.Spawned(e.number);
                spawned = true;
                break;
            case Type::Correct:
                corrections++;
                std::printf("correction %u: back to %.0f %.0f %.0f%s\n", e.number, e.place.x, e.place.y, e.place.z,
                            obey ? "" : " (not obeyed)");
                if (obey) {
                    // the circle is walked from there on; a cheat goes on from there
                    entry.x = e.place.x - 500.0f;
                    entry.y = e.place.y;
                    entry.z = e.place.z;
                    cheatX = e.place.x;
                    client.Corrected(e.number);
                }
                break;
            case Type::Life: std::printf(e.alive ? "alive again\n" : "died\n"); break;
            case Type::Ride: std::printf(e.mounted ? "told to ride\n" : "told to get off\n"); break;
            case Type::Terrain: std::printf("terrain: %zu piece(s)%s\n", e.pieces.size(), e.hideGame ? ", the game's world hidden" : ""); break;
            case Type::Frozen: std::printf(e.swing ? "frozen, working\n" : e.frozen ? "frozen\n" : "free again\n"); break;
            case Type::Hand: std::printf("in the hand: %s\n", e.text.empty() ? "nothing" : e.text.c_str()); break;
            case Type::Armed:
                if (e.armed) std::printf("armed, a swing every %u ms, wind-up %u ms\n", e.number, e.windupMs);
                else std::printf("unarmed\n");
                break;
            case Type::PlayerSwing:
                std::printf("player %u %s %s\n", e.id,
                            e.phase == mdmp::kSwingReady ? "winds up" : e.phase == mdmp::kSwingRelease ? "swings" : "lowers",
                            mdmp::kBlowNames[static_cast<uint8_t>(e.blow) % mdmp::kBlows]);
                break;
            case Type::PlayerGuard:
                if (e.alive) std::printf("player %u guards %s\n", e.id, mdmp::kBlowNames[static_cast<uint8_t>(e.blow) % mdmp::kBlows]);
                else std::printf("player %u lowers the guard\n", e.id);
                break;
            case Type::Hurt: std::printf("hit%s, %.1f\n", e.blocked ? " (blocked)" : "", e.seconds); break;
            case Type::Carry:
                std::printf("on the shoulder: %s\n", e.text.empty() ? "nothing" : (std::to_string(e.number) + " x " + e.text).c_str());
                break;
            case Type::AssetsReady:
                std::printf("files ready: %zu, downloaded %llu bytes\n", client.Files().size(), static_cast<unsigned long long>(client.DownloadedBytes()));
                break;
            case Type::Look: {
                const mdmp::PlayerLook& look = e.look;
                std::string parts;
                for (size_t i = 0; i < mdmp::kLookPartCount; i++)
                    if (look.parts[i] != mdmp::kNoPart)
                        parts += std::string(" ") + mdmp::kLookParts[i] + " " + std::to_string(look.parts[i]);
                std::printf("look of player %u: %s%s, holds '%s', carries %u x '%s', does '%s', animal '%s'%s, name '%s' "
                            "colour %06x\n",
                            e.id, !look.dressed ? "not said" : look.female ? "woman" : "man", parts.c_str(),
                            look.held.c_str(), look.carriedCount, look.carried.c_str(), look.activity.c_str(),
                            look.creature.c_str(), look.dead ? " dead" : "", look.tag.c_str(), look.tagColor);
                break;
            }
            case Type::ObjectAdd:
                places[e.object.id] = e.object.label;
                prompts[e.object.id] = e.object.prompt;
                std::printf("place %u: %s [%s]\n", e.object.id, e.object.label.c_str(), e.object.prompt.c_str());
                break;
            case Type::ObjectRemove:
                places.erase(e.object.id);
                prompts.erase(e.object.id);
                break;
            case Type::UiShow:
                std::printf("UI show %s data=%s\n", e.doc.c_str(), e.data.c_str());
                if (e.doc == kInput && !chat.empty()) {
                    client.UiEvent(kInput, "send", {{"text", chat.front()}});
                    chat.pop_front();
                }
                if (!press.empty()) client.UiEvent(e.doc, press, {{"message", "hej z bota"}});
                if (!character.empty() && !picked && e.doc == "rp_characters:ui/characters.rml") {
                    const size_t space = character.find(' ');
                    if (e.data.find("\"name1\":\"\"") == std::string::npos) {
                        client.UiEvent(e.doc, "pick1");
                        picked = true;
                    } else if (!made && space != std::string::npos) {
                        client.UiEvent(e.doc, "create",
                                       {{"firstname", character.substr(0, space)}, {"lastname", character.substr(space + 1)}});
                        made = true;  // the list comes again with it
                    }
                }
                if (!character.empty() && made && !dressed && e.doc == "rp_characters:ui/look.rml") {
                    std::istringstream list(choose);
                    for (std::string one; std::getline(list, one, ',');) client.UiEvent(e.doc, one);
                    client.UiEvent(e.doc, "done");  // the list comes again, with the new one first
                    dressed = true;
                }
                if (!auth.empty() && (e.doc.rfind("login:", 0) == 0 || e.doc.rfind("rp_auth:", 0) == 0)) {
                    const size_t first = auth.find(':'), second = auth.find(':', first + 1);
                    if (second != std::string::npos)
                        client.UiEvent(e.doc, auth.substr(0, first),
                                       {{"name", auth.substr(first + 1, second - first - 1)}, {"password", auth.substr(second + 1)}});
                    auth.clear();  // once: a refusal shows the window again
                }
                break;
            case Type::Keys: {
                std::string list;
                bool wanted = false;
                for (const auto& one : e.keys) {
                    list += (list.empty() ? "" : ", ") + one;
                    wanted = wanted || one == key;
                }
                std::printf("keys: %s\n", list.empty() ? "none" : list.c_str());
                if (wanted) {
                    client.Key(key, true);
                    client.Key(key, false);
                    std::printf("pressed %s\n", key.c_str());
                    key.clear();  // once
                }
                break;
            }
            case Type::UiData: std::printf("UI data %s %s\n", e.doc.c_str(), e.data.c_str()); break;
            case Type::Placing:
                placing = e.placing;
                std::printf("placing %s\n", placing.empty() ? "ended" : placing.c_str());
                break;
            case Type::Buildings:
                for (const mdmp::Building& b : e.buildings) {
                    if (e.buildingOp == mdmp::BuildingOp::Remove) std::printf("building %u gone\n", b.id);
                    else
                        std::printf("building %u %s at %.0f %.0f %.0f built %llu\n", b.id, b.row.c_str(), b.x, b.y, b.z,
                                    static_cast<unsigned long long>(b.built));
                }
                break;
            case Type::Fields:
                for (const mdmp::Field& f : e.fields) {
                    if (e.buildingOp == mdmp::BuildingOp::Remove) {
                        std::printf("field %u gone\n", f.id);
                        continue;
                    }
                    std::string states;  // a digit a square: its state
                    for (const mdmp::FieldSquare& square : f.squares) states += static_cast<char>('0' + square.state);
                    std::printf("field %u at %.0f %.0f %.0f, %d x %d, states %s\n", f.id, f.x, f.y, f.z, f.across, f.along,
                                states.c_str());
                }
                break;
            case Type::UiHide: std::printf("UI hide %s\n", e.doc.c_str()); break;
            case Type::Snapshot:
                seen = e.players.size() > seen ? e.players.size() : seen;
                for (const auto& p : e.players)
                    if (follow && (target < 0 || p.id == target)) {
                        target = p.id;
                        centre = p.state;
                    }
                if (watch && enet_time_get() - lastWatch >= 1000) {
                    lastWatch = enet_time_get();
                    for (const auto& p : e.players)
                        std::printf("player %u at %.0f %.0f %.0f yaw %.0f velocity %.0f %.0f %.0f flags %u\n", p.id, p.state.x, p.state.y,
                                    p.state.z, p.state.yaw, p.state.vx, p.state.vy, p.state.vz, p.state.flags);
                }
                break;
            case Type::Error: std::printf("error: %s\n", e.text.c_str()); break;
            default: break;
            }
        }
        const uint32_t now = enet_time_get();
        if (!commands.empty() && spawned && now - looked >= 200) {
            looked = now;
            std::ifstream file(commands, std::ios::binary);
            std::string line;
            // only lines that are complete: one being written is left for the next look
            for (size_t i = 0; std::getline(file, line); i++) {
                if (file.eof() || i < done) continue;
                done = i + 1;
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) run(line);
            }
        }
        const double clock = mdmp::NowMs();
        if (clock - lastMove >= mdmp::kMoveIntervalMs + 1) {
            // seconds that really passed: the circle is walked at the stated speed however unevenly we get to send
            const float passed = lastMove > 0 ? static_cast<float>(std::min(clock - lastMove, 200.0) / 1000.0) : 0.0f;
            lastMove = clock;
            const float t = (now - start) / 1000.0f;
            mdmp::MoveState s;
            // The server tells a player about others only once it knows where that player is: until the bot sees somebody it
            // reports the origin.
            if (follow && target >= 0) {
                float speed = 150.0f;  // cm/s along the circle, negative = backwards
                if (gaits) {
                    struct Phase {
                        const char* name;
                        float speed;
                    };
                    constexpr Phase kPhases[] = {{"stand", 0}, {"walk", 150}, {"run", 375}, {"sprint", 600}, {"walk backwards", -120}};
                    const int now_ = static_cast<int>((now - start) / 8000) % 5;
                    speed = kPhases[now_].speed;
                    if (now_ != phase) {
                        phase = now_;
                        std::printf("now: %s\n", kPhases[now_].name);
                    }
                }
                angle += std::fabs(speed) / radius * passed;  // always the same way round
                const float walking = std::fabs(speed);
                s.x = centre.x + radius * std::cos(angle);
                s.y = centre.y + radius * std::sin(angle);
                s.z = centre.z;
                s.vx = -walking * std::sin(angle);
                s.vy = walking * std::cos(angle);
                // looks where it walks; backwards the other way; standing at the player
                const float turn = speed > 0 ? 90.0f : speed < 0 ? -90.0f : 180.0f;
                s.yaw = std::fmod(angle * 57.2958f + turn, 360.0f);
            } else if (!cheat.empty()) {
                if (cheat == "speed") cheatX += 2000.0f * passed;
                else if (now - jumped >= 3000) {
                    jumped = now;
                    cheatX += 3000.0f;
                }
                s.x = cheatX;
                s.y = entry.y;
                s.z = entry.z;
                s.vx = cheat == "speed" ? 2000.0f : 0.0f;
            } else if (stand) {
                if (pace > 0) {
                    const float dx = walkX - entry.x, dy = walkY - entry.y, dz = walkZ - entry.z;
                    const float left = std::sqrt(dx * dx + dy * dy + dz * dz), step = pace * passed;
                    if (left <= step) {
                        entry.x = walkX, entry.y = walkY, entry.z = walkZ;
                        pace = 0;
                    } else {
                        entry.x += dx / left * step, entry.y += dy / left * step, entry.z += dz / left * step;
                        entry.yaw = std::atan2(dy, dx) * 57.2958f;
                        s.vx = dx / left * pace, s.vy = dy / left * pace;
                    }
                }
                s.x = entry.x;
                s.y = entry.y;
                s.z = entry.z;
                s.yaw = entry.yaw;
            } else if (!follow) {
                s.x = entry.x + 500.0f * std::cos(t);
                s.y = entry.y + 500.0f * std::sin(t);
                s.z = entry.z;
                s.yaw = t * 57.3f;
            }
            if (!spawned) s.flags = mdmp::kMoveNotInWorld;
            client.Move(s, static_cast<uint32_t>(clock));
        }
    }
    std::printf("most players seen at once in one snapshot packet: %zu\n", seen);
    std::printf("corrections: %d\n", corrections);
    return joined ? 0 : 1;
}
