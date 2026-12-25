#include "StarshipSimulator/core/habitat/cloud_deck.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/mirror_optics.h"
#include "StarshipSimulator/core/habitat/weather.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/clouds.h"

namespace StarshipSimulator
{

namespace
{

constexpr double kClockSeconds  = 3600.0;  // the animation clock starts again this often
constexpr double kLargestTexelM = 16.0;    // of the map of drawn clouds

double alongLength(const HabitatGeometry& geometry)
{
    return geometry.profile().zMax() - geometry.profile().zMin();
}

double middleRadius(const HabitatGeometry& geometry, double baseM, double topM)
{
    return std::max(geometry.radius() - (0.5 * (baseM + topM)), 1.0);
}

}  // namespace

CloudMap makeHabitatClouds(const HabitatGeometry& geometry, const ClimateSpec& climate)
{
    const std::uint64_t seed   = hashSeed(geometry.spec().terrain.seed, 0xC10D);
    const double        around = 2.0 * kPi * geometry.radius();
    const double        along  = alongLength(geometry);
    const bool          round  = geometry.band(0).axis == BandAxis::AROUND;
    if (!round && climate.clouds.empty())
    {
        return makeCloudMap(seed, around, along);
    }
    // Heaps about as wide as the deck is deep. They are drawn at the deck, where the way round is
    // shorter than on the ground.
    const double           middle = middleRadius(geometry, climate.cloudBaseM, climate.cloudTopM);
    std::vector<CloudMark> marks;
    for (const CloudSiteSpec& site : climate.clouds)
    {
        const SurfaceSpot spot =
            geometry.band(site.band).toSurface(Vec2d(site.acrossM, site.alongM));
        const double halfRound = round ? site.halfAlongM : site.halfAcrossM;
        marks.push_back({.aroundM     = spot.theta * middle,
                         .alongM      = spot.z - geometry.profile().zMin(),
                         .halfAroundM = halfRound * middle / geometry.radius(),
                         .halfAlongM  = round ? site.halfAcrossM : site.halfAlongM,
                         .amount      = site.amount});
    }
    // Texels small enough for the outlines of the heaps, in the biggest habitats too.
    const auto texels = [](double lengthM) {
        return lengthM > 1024.0 * kLargestTexelM ? 2048U : 1024U;
    };
    return makeCumulusMap(seed, 2.0 * kPi * middle, along,
                          1.25 * (climate.cloudTopM - climate.cloudBaseM), marks,
                          texels(2.0 * kPi * middle), texels(along));
}

void blowClouds(gpu::CloudSettings& clouds, const HabitatGeometry& geometry,
                const ClimateSpec& climate, const Weather& weather, double animationSeconds,
                double realSeconds)
{
    clouds.baseM = climate.cloudBaseM;
    clouds.topM  = climate.cloudTopM;
    // The main wind blows along the land: along the axis down a valley, round it where the land
    // runs round.
    const double radius = std::max(geometry.radius() - climate.cloudBaseM, 1.0);
    const bool   round  = geometry.band(0).axis == BandAxis::AROUND;
    if (climate.shower)
    {
        const SurfaceSpot spot =
            geometry.band(climate.shower->band)
                .toSurface(Vec2d(climate.shower->acrossM, climate.shower->alongM));
        clouds.showerTheta   = spot.theta;
        clouds.showerZ       = spot.z;
        clouds.showerRadiusM = climate.shower->radiusM;
    }
    else
    {
        clouds.showerRadiusM = 0.0;
    }
    if (climate.cloudWindMS > 0.0)
    {
        const double lap  = round ? 2.0 * kPi * radius : alongLength(geometry);
        const double laps = std::max(1.0, std::round(climate.cloudWindMS * kClockSeconds / lap));
        const double gone = laps * animationSeconds / kClockSeconds;
        clouds.turnRad    = round ? 2.0 * kPi * gone : 0.0;
        clouds.driftM     = round ? 0.0 : lap * gone;
        return;
    }
    const double alongAxis = round ? weather.windAroundMS : weather.windAlongMS;
    const double roundAxis = round ? weather.windAlongMS : weather.windAroundMS;
    clouds.driftM += alongAxis * realSeconds;
    clouds.turnRad += (roundAxis / radius) * realSeconds;
}

double cloudReadiness(const CloudMap& map, const HabitatGeometry& geometry,
                      const gpu::CloudSettings& clouds, const Vec3d& p)
{
    return cloudMapAt(map, (HabitatGeometry::angleOf(p) - clouds.turnRad) / (2.0 * kPi),
                      (p.z - clouds.driftM - geometry.profile().zMin()) / alongLength(geometry));
}

Vec3d sunThroughDeck(const HabitatGeometry& geometry, const ClimateSpec& climate,
                     const SunBeam& beam, const Vec3d& ground)
{
    const Vec3d  toward = towardSunFrom(beam, ground);
    const double middle = middleRadius(geometry, climate.cloudBaseM, climate.cloudTopM);
    const double a      = (toward.x * toward.x) + (toward.y * toward.y);
    const double b      = (ground.x * toward.x) + (ground.y * toward.y);
    const double c      = (ground.x * ground.x) + (ground.y * ground.y) - (middle * middle);
    const double disc   = (b * b) - (a * c);
    if (a < 1e-9 || disc < 0.0)
    {
        return ground;
    }
    return ground + (toward * std::max((-b - std::sqrt(disc)) / a, 0.0));
}

double showerAt(const HabitatGeometry& geometry, const gpu::CloudSettings& clouds,
                const Weather& weather, const Vec3d& p)
{
    const double radius = std::hypot(p.x, p.y);
    const double reach  = clouds.showerRadiusM * gpu::showerStrength(weather);
    if (reach <= 1.0 || radius < geometry.radius() - clouds.baseM)
    {
        return 0.0;
    }
    const double turn = std::remainder(
        HabitatGeometry::angleOf(p) - clouds.turnRad - clouds.showerTheta, 2.0 * kPi);
    const double along =
        std::remainder(p.z - clouds.driftM - clouds.showerZ, alongLength(geometry));
    return 1.0 - glm::smoothstep(0.55, 1.05, std::hypot(turn * radius, along) / reach);
}

}  // namespace StarshipSimulator
