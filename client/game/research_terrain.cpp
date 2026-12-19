#include "research_terrain.h"

#ifdef MDMP_RESEARCH
#include <windows.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>

namespace mdmp::game {
namespace {

constexpr uint8_t kVisibility = 0;  // ETraceTypeQuery: the ordinary line
constexpr uint8_t kLandscape = 7;   // the game's own trace type "Landscape" (see research_furniture.cpp)
constexpr int32_t kNone = INT32_MIN;
constexpr ULONGLONG kBudgetMs = 10;  // of one frame

std::string Text(const char* format, ...) {
    char text[500];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    return text;
}

std::string HomeFolder() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&HomeFolder), &self);
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring folder = path;
    folder.resize(folder.find_last_of(L"\\/") + 1);
    char narrow[MAX_PATH * 2]{};
    WideCharToMultiByte(CP_UTF8, 0, folder.c_str(), -1, narrow, sizeof(narrow), nullptr, nullptr);
    return narrow;
}

}  // namespace

void TerrainResearch::Grounds(Unreal& unreal, const Log& log) {
    struct Array {
        uintptr_t data;
        int32_t num, max;
    };
    const auto path = [&](uintptr_t object) {
        return object ? unreal.ObjectName(unreal.Outer(object)) + "." + unreal.ObjectName(object) : std::string("-");
    };
    const auto wanted = [&](std::string name) {
        std::transform(name.begin(), name.end(), name.begin(), [](char c) { return static_cast<char>(std::tolower(c)); });
        for (const char* word : {"ground", "grass", "soil", "mud", "sand", "gravel", "dirt", "forest", "snow", "road", "landscape"})
            if (name.find(word) != std::string::npos) return true;
        return false;
    };
    // the textures a material instance and its parents set
    std::set<uintptr_t> told;
    const auto material = [&](uintptr_t start) {
        for (uintptr_t m = start; m && told.insert(m).second; m = unreal.Member(m, "Parent")) {
            log("terrain: material " + unreal.ClassName(m) + " " + path(m));
            const int32_t at = unreal.PropertyOffset(m, "TextureParameterValues");
            Array values{};
            if (at < 0 || !unreal.Read(m + at, &values, sizeof(values)) || values.num <= 0 || values.num > 256) continue;
            for (int32_t i = 0; i < values.num; i++) {
                const uintptr_t item = values.data + static_cast<uintptr_t>(i) * 40;
                log("terrain:   " + unreal.NameAt(item) + " = " + path(unreal.Pointer(item + 16)));
            }
        }
    };
    int landscapes = 0;
    for (const char* kind : {"Landscape", "LandscapeStreamingProxy"})
        for (const uintptr_t actor : unreal.FindInstances(kind)) {
            landscapes++;
            material(unreal.Member(actor, "LandscapeMaterial"));
        }
    int textures = 0, materials = 0;
    for (const uintptr_t texture : unreal.FindSubclassInstances("Texture2D", 40000))
        if (wanted(unreal.ObjectName(texture)) && textures++ < 300) log("terrain: texture " + path(texture));
    for (const uintptr_t mic : unreal.FindSubclassInstances("MaterialInstanceConstant", 20000))
        if (wanted(unreal.ObjectName(mic)) && materials++ < 40) material(mic);
    log("terrain: " + std::to_string(landscapes) + " landscape actor(s), " + std::to_string(textures) + " ground texture(s), " +
        std::to_string(materials) + " ground material(s)");
}

bool TerrainResearch::Prepare(Unreal& unreal, const PlayerObjects& objects, const Log& log) {
    if (preparedFor_ == objects.world && library_) return true;
    const auto found = unreal.FindObjects({{"Default__KismetSystemLibrary", "/Script/Engine"},
                                           {"LineTraceSingle", "KismetSystemLibrary"},
                                           {"Default__GameplayStatics", "/Script/Engine"},
                                           {"BreakHitResult", "GameplayStatics"},
                                           {"Default__NavigationSystemV1", "/Script/NavigationSystem"},
                                           {"K2_ProjectPointToNavigation", "NavigationSystemV1"}});
    library_ = found[0];
    trace_ = unreal.Describe(found[1]);
    statics_ = found[2];
    breakHit_ = unreal.Describe(found[3]);
    navigation_ = found[4];
    project_ = unreal.Describe(found[5]);
    preparedFor_ = objects.world;
    log(Text("terrain: trace %s, break %s, navigation %s", trace_.object ? "yes" : "NO", breakHit_.object ? "yes" : "NO",
             project_.object ? "yes" : "no"));
    return library_ && trace_.object && breakHit_.object;
}

bool TerrainResearch::Trace(Unreal& unreal, const PlayerObjects& objects, const Vector3& from, const Vector3& to, uint8_t channel,
                            Vector3* point, std::string* what) {
    Call trace(trace_);
    trace.Set("WorldContextObject", objects.pawn).Set("Start", from).Set("End", to).Set("TraceChannel", channel)
        .Set("bTraceComplex", false).Set("DrawDebugType", uint8_t{0}).Set("bIgnoreSelf", true);
    if (!trace.Valid() || !unreal.Invoke(library_, trace)) return false;
    if (!trace.Get<bool>("ReturnValue")) {
        point->z = static_cast<float>(kNone);
        return true;
    }
    const auto out = trace_.params.find("OutHit");
    const auto in = breakHit_.params.find("Hit");
    if (out == trace_.params.end() || in == breakHit_.params.end() || out->second.size != in->second.size) return false;
    Call parts(breakHit_);
    std::memcpy(static_cast<uint8_t*>(parts.Data()) + in->second.offset, static_cast<uint8_t*>(trace.Data()) + out->second.offset,
                static_cast<size_t>(in->second.size));
    if (!unreal.Invoke(statics_, parts)) return false;
    *point = parts.Get<Vector3>("ImpactPoint");
    if (what) {
        const uintptr_t actor = parts.Get<uintptr_t>("HitActor");
        const uintptr_t component = parts.Get<uintptr_t>("HitComponent");
        *what = (actor ? unreal.ClassName(actor) : std::string("-")) + " | " + (component ? unreal.ClassName(component) : std::string("-"));
    }
    return true;
}

uint8_t TerrainResearch::Kind(const std::string& what) {
    const auto known = kindOf_.find(what);
    if (known != kindOf_.end()) return known->second;
    if (kinds_.size() >= 254) return 255;  // all the rest together
    kinds_.push_back(what);
    return kindOf_[what] = static_cast<uint8_t>(kinds_.size());  // 0 is "nothing"
}

bool TerrainResearch::Column(Unreal& unreal, const PlayerObjects& objects, float x, float y, Seen* out) {
    *out = {kNone, kNone, kNone, 0};
    Vector3 point{};
    if (!Trace(unreal, objects, {x, y, topZ_}, {x, y, bottomZ_}, kLandscape, &point, nullptr)) return false;
    out->ground = static_cast<int32_t>(std::lround(point.z));
    std::string what;
    if (!Trace(unreal, objects, {x, y, topZ_}, {x, y, bottomZ_}, kVisibility, &point, &what)) return false;
    if (static_cast<int32_t>(point.z) != kNone) {
        out->top = static_cast<int32_t>(std::lround(point.z));
        out->kind = Kind(what);
    }
    if (project_.object && out->ground != kNone && !(navTried_ >= 3000 && navHits_ == 0)) {
        navTried_++;
        Call ask(project_);
        ask.Set("WorldContextObject", objects.pawn).Set("Point", Vector3{x, y, static_cast<float>(out->ground)})
            .Set("QueryExtent", Vector3{60, 60, 400});
        if (ask.Valid() && unreal.Invoke(navigation_, ask) && ask.Get<bool>("ReturnValue"))
            out->nav = static_cast<int32_t>(std::lround(ask.Get<Vector3>("ProjectedLocation").z)), navHits_++;
    }
    return true;
}

void TerrainResearch::Probe(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log) {
    log(Text("terrain: the player at %.0f %.0f %.0f; map %s", player.x, player.y, player.z, player.world.c_str()));
    for (const float across : {0.0f, 1000.0f, 5000.0f, 20000.0f, 60000.0f}) {
        const float x = player.x + across, y = player.y;
        Vector3 point{};
        std::string what;
        for (const uint8_t channel : {kLandscape, kVisibility}) {
            if (!Trace(unreal, objects, {x, y, topZ_}, {x, y, bottomZ_}, channel, &point, &what)) {
                log("terrain: the line was refused");
                return;
            }
            log(Text("terrain: %5.0f cm east, trace type %d: %s", across, channel,
                     static_cast<int32_t>(point.z) == kNone ? "nothing" : (Text("z %.0f ", point.z) + what).c_str()));
        }
        if (project_.object) {
            Call ask(project_);
            ask.Set("WorldContextObject", objects.pawn).Set("Point", Vector3{x, y, player.z}).Set("QueryExtent", Vector3{200, 200, 5000});
            if (!ask.Valid()) log("terrain: the navigation's call does not fit");
            else if (!unreal.Invoke(navigation_, ask)) log("terrain: the navigation call was refused");
            else
                log(Text("terrain:   navigation: %s z %.0f", ask.Get<bool>("ReturnValue") ? "has it" : "none",
                         ask.Get<Vector3>("ProjectedLocation").z));
        }
    }
}

void TerrainResearch::Order(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const std::string& name,
                            const std::vector<int64_t>& arguments, const Log& log) {
    if (name == "stop") {
        job_.on = false;
        return log("terrain: stopped");
    }
    if (name == "save") return Save(player.world, log);
    if (name == "grounds") return Grounds(unreal, log);
    if (!Prepare(unreal, objects, log)) return log("terrain: the engine's line cannot be traced");
    if (name == "probe") return Probe(unreal, player, objects, log);
    if (name == "scan" && arguments.size() >= 5) {
        Job job;
        job.x0 = static_cast<int32_t>(std::min(arguments[0], arguments[2]));
        job.y0 = static_cast<int32_t>(std::min(arguments[1], arguments[3]));
        job.step = static_cast<int32_t>(std::clamp<int64_t>(arguments[4], 50, 20000));
        job.width = static_cast<int32_t>((std::abs(arguments[2] - arguments[0])) / job.step) + 1;
        job.height = static_cast<int32_t>((std::abs(arguments[3] - arguments[1])) / job.step) + 1;
        if (static_cast<int64_t>(job.width) * job.height > 40000000) return log("terrain: that is over 40 million cells");
        job.world = player.world;
        job.on = true;
        job.started = job.lastReport = GetTickCount64();
        job.cells.assign(static_cast<size_t>(job.width) * static_cast<size_t>(job.height), Seen{kNone, kNone, kNone, 0});
        job_ = std::move(job);
        kinds_.clear();
        navTried_ = navHits_ = 0;
        kindOf_.clear();
        return log(Text("terrain: scanning %d x %d cells (step %d cm) from %d %d", job_.width, job_.height, job_.step, job_.x0, job_.y0));
    }
    log("order terrain." + name + " is not known or lacks arguments");
}

void TerrainResearch::Tick(Unreal& unreal, const LocalPlayer& player, const PlayerObjects& objects, const Log& log) {
    if (!job_.on) return;
    if (player.world != job_.world || !objects.pawn) {
        job_.on = false;
        return log("terrain: the world changed, the scan is over");
    }
    const ULONGLONG until = GetTickCount64() + kBudgetMs;
    const int64_t total = static_cast<int64_t>(job_.cells.size());
    while (job_.next < total && GetTickCount64() < until) {
        const int32_t cx = static_cast<int32_t>(job_.next % job_.width), cy = static_cast<int32_t>(job_.next / job_.width);
        if (!Column(unreal, objects, static_cast<float>(job_.x0 + cx * job_.step), static_cast<float>(job_.y0 + cy * job_.step),
                    &job_.cells[static_cast<size_t>(job_.next)])) {
            job_.on = false;
            return log("terrain: a call was refused, the scan is over");
        }
        job_.next++;
    }
    const ULONGLONG now = GetTickCount64();
    if (job_.next >= total || now - job_.lastReport > 10000) {
        job_.lastReport = now;
        log(Text("terrain: %lld of %lld cells (%.1f%%), %llu s", static_cast<long long>(job_.next), static_cast<long long>(total),
                 100.0 * static_cast<double>(job_.next) / static_cast<double>(total), (now - job_.started) / 1000));
    }
    if (job_.next >= total) {
        job_.on = false;
        Save(job_.world, log);
    }
}

// terrain_<map>.bin: a line of text (a JSON object ending with a new line), then, cell after cell, row after row (y, then x):
// ground, top, nav as int32 (cm; -2147483648 = none), then all the kinds as bytes.
void TerrainResearch::Save(const std::string& world, const Log& log) {
    if (job_.cells.empty()) return log("terrain: nothing was read");
    const std::string path = HomeFolder() + "terrain_" + world + ".bin";
    std::ofstream out(path, std::ios::binary);
    std::string head = Text("{\"world\":\"%s\",\"x0\":%d,\"y0\":%d,\"step\":%d,\"width\":%d,\"height\":%d,\"done\":%lld,\"kinds\":[\"nothing\"",
                            world.c_str(), job_.x0, job_.y0, job_.step, job_.width, job_.height, static_cast<long long>(job_.next));
    for (const std::string& kind : kinds_) {
        head += ",\"";
        for (const char c : kind) head += (c == '"' || c == '\\') ? '_' : c;
        head += '"';
    }
    head += "]}\n";
    out.write(head.data(), static_cast<std::streamsize>(head.size()));
    for (const Seen& cell : job_.cells) out.write(reinterpret_cast<const char*>(&cell.ground), 4);
    for (const Seen& cell : job_.cells) out.write(reinterpret_cast<const char*>(&cell.top), 4);
    for (const Seen& cell : job_.cells) out.write(reinterpret_cast<const char*>(&cell.nav), 4);
    for (const Seen& cell : job_.cells) out.write(reinterpret_cast<const char*>(&cell.kind), 1);
    log(Text("terrain: written %s (%zu cells, %zu kinds)", path.c_str(), job_.cells.size(), kinds_.size()));
}

}  // namespace mdmp::game
#endif
