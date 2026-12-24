#pragma once

#include <cstdint>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/mirror_optics.h"
#include "StarshipSimulator/core/habitat/weather.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/clouds.h"

// The deck of cloud over one habitat: its map, how the wind carries it, and where its shadows and
// its shower lie. The renderer works all of this out again per pixel (shaders/include/clouds.glsl);
// the functions here are for whoever needs it on the CPU -- composing a view, or hearing the rain.
namespace StarshipSimulator
{

/// The habitat's cloud map: separate heaps where the land runs round the axis, long rolling banks
/// over an O'Neill cylinder's valleys, with the climate's own heaps and clearings in their places.
/// The deck wraps once round the habitat and once along it.
[[nodiscard]] CloudMap makeHabitatClouds(const HabitatGeometry& geometry,
                                         const ClimateSpec&     climate);

/// Moves the deck on by a frame. Where the climate sets the deck's own wind, where the clouds are
/// depends on nothing but the animation clock, so the same second of a visit always has the same
/// sky (the wind is rounded so that the deck comes round whole when that clock starts again, every
/// hour). Otherwise it drifts with the weather's wind, whatever that has been.
void blowClouds(gpu::CloudSettings& clouds, const HabitatGeometry& geometry,
                const ClimateSpec& climate, const Weather& weather, double animationSeconds,
                double realSeconds);

/// How readily cloud stands over a place in the deck right now: cloud wherever it is over
/// 1 - cover (see CloudMap).
[[nodiscard]] double cloudReadiness(const CloudMap& map, const HabitatGeometry& geometry,
                                    const gpu::CloudSettings& clouds, const Vec3d& p);

/// Where the sunlight reaching a point on the ground comes through the middle of the deck.
[[nodiscard]] Vec3d sunThroughDeck(const HabitatGeometry& geometry, const ClimateSpec& climate,
                                   const SunBeam& beam, const Vec3d& ground);

/// How hard the passing shower rains at a point, 0..1 (0 above the deck's base, and wherever the
/// shower is not).
[[nodiscard]] double showerAt(const HabitatGeometry& geometry, const gpu::CloudSettings& clouds,
                              const Weather& weather, const Vec3d& p);

}  // namespace StarshipSimulator
