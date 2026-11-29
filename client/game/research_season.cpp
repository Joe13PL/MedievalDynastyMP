#include "research_season.h"

#ifdef MDMP_RESEARCH
#include <algorithm>
#include <cstdio>

namespace mdmp::game {
namespace {

struct GameTime {  // ST_Time, in the order of its fields
    int32_t hour, minute, second, day, season, year;
};

}  // namespace

void SeasonOrder(Unreal& unreal, const std::string& name, const std::vector<int64_t>& arguments,
                 const std::function<void(const std::string&)>& log) {
    const auto keepers = unreal.FindInstances("BP_TimeManager_C");
    const auto weathers = unreal.FindInstances("BP_WeatherManager_C");
    if (keepers.empty() || weathers.empty()) return log("season: no time keeper or weather here");
    const uintptr_t keeper = keepers.front(), weather = weathers.front();
    GameTime time{};
    const int32_t at = unreal.PropertyOffset(keeper, "Time");
    if (at < 0 || !unreal.Read(keeper + at, &time, sizeof(time))) return log("season: the time cannot be read");
    const int32_t first = arguments.empty() ? 0 : static_cast<int32_t>(arguments[0]);
    const int32_t second = arguments.size() > 1 ? static_cast<int32_t>(arguments[1]) : 0;
    const auto call = [&](uintptr_t object, const char* function, const std::function<void(Call&)>& set) {
        const Function description = unreal.Describe(unreal.FindFunction(object, function));
        Call one(description);
        set(one);
        const bool done = one.Valid() && unreal.Invoke(object, one);
        log(std::string("season: ") + function + (done ? " done" : " refused"));
    };
    if (name == "time") {
        time.season = std::clamp(first, 0, 3);
        call(keeper, "SetTimeAndWeather", [&](Call& c) { c.Set("Time", time).Set("DayVariation", second); });
    } else if (name == "mpc") {
        call(weather, "UpdateSeasonMPC", [&](Call& c) { c.Set("Season", std::clamp(first, 0, 3)); });
    } else if (name == "visuals") {
        call(keeper, "UpdateTimeOfDay_SeasonalVisuals", [&](Call& c) {
            c.Set("Hour", time.hour).Set("Season", std::clamp(first, 0, 3)).Set("ForceCallOnTimeOfDayChanged", true);
        });
    } else if (name != "look") {
        return log("order season." + name + " is not known");
    }
    unreal.Read(keeper + at, &time, sizeof(time));
    float temperature = 0;
    int32_t season = -1, variation = -1;
    unreal.GetFloat(weather, "WorldTemperature", &temperature);
    if (const int32_t s = unreal.PropertyOffset(weather, "Season"); s >= 0) unreal.Read(weather + s, &season, 4);
    if (const int32_t v = unreal.PropertyOffset(weather, "WeatherVariation"); v >= 0) unreal.Read(weather + v, &variation, 4);
    char text[200];
    std::snprintf(text, sizeof(text), "season: time %02d:%02d day %d season %d year %d; weather season %d variant %d, %.1f K",
                  time.hour, time.minute, time.day, time.season, time.year, season, variation, temperature);
    log(text);
}

}  // namespace mdmp::game
#endif
