// Research (CMake -DMDMP_RESEARCH=ON only; docs/plan-v2.md, N7): the game's seasons and weather, one call of the game's
// at a time. hooks.cfg:
//     do season.time 3 0      the game's own SetTimeAndWeather with this season (0 spring .. 3 winter) and day variant
//     do season.mpc 3         the weather manager's UpdateSeasonMPC (the world's materials)
//     do season.visuals 3     the time keeper's UpdateTimeOfDay_SeasonalVisuals, forced
//     do season.look 0        logs the game's time, season, weather and temperature
#pragma once
#ifdef MDMP_RESEARCH
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "unreal.h"

namespace mdmp::game {

void SeasonOrder(Unreal& unreal, const std::string& name, const std::vector<int64_t>& arguments,
                 const std::function<void(const std::string&)>& log);

}  // namespace mdmp::game
#endif
