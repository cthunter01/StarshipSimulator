#pragma once

#include <vector>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/settlements.h"

namespace StarshipSimulator
{

/// A lamp or a lit window, for shaders/town_light.vert to draw as a point of light where it is too
/// far off to see what it is: what one sees of the towns across the habitat at night. Three vec4 in
/// a storage buffer.
struct NightLight
{
    Vec4f place{0.0F};   // where (habitat frame), and how bright
    Vec4f colour{0.0F};  // rgb, and how dark it has to get before it is switched on (0..1)
    Vec4f facing{0.0F};  // the way a window looks (zero: a lamp, seen from all sides); its size (m)
};
static_assert(sizeof(NightLight) == 48, "Must match shaders/town_light.vert");

/// The lights of the drawn worlds' towns and farms: every street lamp, and the windows of whoever
/// is at home. Deterministic; none in the older worlds, which have only their shaders' glow.
[[nodiscard]] std::vector<NightLight> nightLights(const Settlements& settlements);

}  // namespace StarshipSimulator
