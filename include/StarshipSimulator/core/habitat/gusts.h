#pragma once

#include <algorithm>
#include <cmath>

// The gusts that go through the grass, the reeds and over the water (gust in cover.glsl,
// windVariance in water.frag) are one pattern carried along by the wind. How far it has been
// carried is added up step by step: worked out as the wind now times all the time gone by, the
// whole pattern would jump by metres whenever the wind rose or fell a little.
namespace StarshipSimulator
{

/// The pattern starts again here (m): far enough that nobody waits for it, and near enough for the
/// shaders' single precision to place it to the centimetre.
inline constexpr double kGustLapM = 100000.0;

/// The wind the plants and the water feel (m/s): never quite still, and never a gale.
[[nodiscard]] inline double gustWindMS(double windMS)
{
    return std::clamp(windMS, 1.5, 12.0);
}

/// How far the gusts have come after `seconds` more of this wind; negative seconds take them back.
[[nodiscard]] inline double blowGusts(double driftM, double windMS, double seconds)
{
    return std::fmod(driftM + (gustWindMS(windMS) * seconds), kGustLapM);
}

}  // namespace StarshipSimulator
