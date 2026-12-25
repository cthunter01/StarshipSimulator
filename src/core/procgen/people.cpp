#include "StarshipSimulator/core/procgen/people.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/person_figure.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"

namespace StarshipSimulator
{

namespace
{

constexpr double kEdgeM     = 0.9;   // how far from a street's middle people walk
constexpr double kBenchSitM = 0.45;  // along a bench, from its middle

/// Who a person is: as tall as they happen to be, with their own colours.
void dress(Person& person, SplitMix64& rng)
{
    const double tall = rng.uniform();
    person.clothes    = static_cast<std::uint8_t>(rng.uniform(0.0, kPersonClothes - 1e-9));
    person.skin       = static_cast<std::uint8_t>(rng.uniform(0.0, kPersonSkins - 1e-9));
    person.self       = static_cast<std::uint32_t>(
        hashSeed(std::bit_cast<std::uint64_t>(tall),
                 (static_cast<std::uint64_t>(person.clothes) * kPersonSkins) + person.skin) >>
        32U);
    const PersonLook look = lookOf(person);
    person.heightM        = (look.woman ? 1.55 + (0.21 * tall) : 1.67 + (0.23 * tall)) -
                            (look.elder ? 0.04 : 0.0) - (look.young ? 0.10 : 0.0);
}

/// How far someone standing or sitting is through shifting their weight and looking about.
double fidget(const Person& person, double seconds)
{
    const double start  = static_cast<double>(person.self & 0xFFFFU) / 65536.0;
    const double period = 19.0 + (14.0 * static_cast<double>(person.self >> 16U) / 65536.0);
    const double times  = std::round(kPeopleHourS / period);
    return std::fmod(start + (seconds * times / kPeopleHourS), 1.0);
}

/// How high above the plan the ground is at a place on it.
double groundAt(const Settlement& place, const TerrainGrid& grid, const Vec2d& at)
{
    const SurfaceSpot spot = place.plane.surface(at);
    return grid.groundHeight(spot.z, spot.theta) + place.plane.riseOf(grid.floorRadius(spot.z));
}

/// How steeply it rises ahead of a walker, over the length of a step.
double gradeAt(const Settlement& place, const TerrainGrid& grid, const Vec2d& at, const Vec2d& way)
{
    constexpr double kReachM = 0.32;
    const double     rise =
        groundAt(place, grid, at + (way * kReachM)) - groundAt(place, grid, at - (way * kReachM));
    return std::clamp(rise / (2.0 * kReachM), -0.35, 0.35);
}

/// Stands a person on the ground at a plan position, facing a plan direction.
Person standing(const Settlement& place, const TerrainGrid& grid, const Vec2d& at,
                const Vec2d& facing)
{
    Person       person;
    const double theta = place.plane.surface(at).theta;
    person.position    = place.plane.point(at, groundAt(place, grid, at));
    const Vec2d aim    = glm::length(facing) > 1e-9 ? glm::normalize(facing) : Vec2d(0.0, 1.0);
    if (place.plane.axis == BandAxis::AROUND)
    {
        // The plan's y runs around the axis, its x across it.
        const Vec3d along  = place.plane.alongDirection(at);
        const Vec3d across = glm::cross(HabitatGeometry::localUp(person.position), along);
        person.forward     = glm::normalize((across * aim.x) + (along * aim.y));
        return person;
    }
    // The plan's x runs around the habitat (spinward), its y along the axis.
    const Vec3d around(-std::sin(theta), std::cos(theta), 0.0);
    const Vec3d along(0.0, 0.0, 1.0);
    person.forward = glm::normalize((around * aim.x) + (along * aim.y));
    return person;
}

/// Someone walking up and down one street, at their own pace and on their own side.
Person walker(const Settlement& place, const TerrainGrid& grid, const Street& street,
              std::uint64_t seed, double seconds)
{
    SplitMix64   rng(seed);
    const Vec2d  line   = street.to - street.from;
    const double length = glm::length(line);
    const Vec2d  along  = length > 1e-6 ? line / length : Vec2d(0.0, 1.0);
    const Vec2d  across(-along.y, along.x);

    // Back and forth, each walker starting somewhere else on the way: up the street on one side of
    // it, round in a half circle, and back down on the other, which keeps them apart.
    const double around = 2.0 * length;
    const double rounds =
        std::max(1.0, std::round(kPeopleHourS * rng.uniform(1.05, 1.65) / std::max(around, 1.0)));
    const double speed  = rounds * around / kPeopleHourS;
    const double side   = rng.uniform(0.0, 1.0) < 0.5 ? -1.0 : 1.0;
    const double edge   = side * std::min(kEdgeM, std::max(0.4, street.halfWidth - 0.7));
    const double phase  = std::fmod((seconds * rounds / kPeopleHourS) + rng.uniform(0.0, 1.0), 1.0);
    const double way    = phase < 0.5 ? 1.0 : -1.0;
    const double come   = (phase < 0.5 ? phase : phase - 0.5) * around;  // since the last end
    const double bend   = std::min(std::abs(edge), length / kPi);
    const double curve  = 0.5 * kPi * bend;  // walked before the end of the street, and after it
    double       there  = come;
    double       over   = edge;
    Vec2d        facing = along;
    if (come < curve || come > length - curve)
    {
        const bool   ending = come > length - curve;
        const double half   = ending ? 1.0 : -1.0;
        const double middle = ending ? length - curve : curve;
        const double turned = (ending ? come - middle : come + curve) / bend;
        there               = middle + (half * bend * std::sin(turned));
        over                = half * edge * std::cos(turned);
        facing =
            ((along * std::cos(turned)) - (across * std::copysign(std::sin(turned), edge))) * half;
    }
    const Vec2d at =
        (way > 0.0 ? street.from : street.to) + (along * (way * there)) + (across * (way * over));
    Person person = standing(place, grid, at, facing * way);
    dress(person, rng);
    person.doing   = Activity::WALKING;
    person.speedMS = speed;
    person.grade   = gradeAt(place, grid, at, facing * way);
    // A whole number of strides there and back, and the stride by how far they have come: a foot
    // on the ground stays where it is.
    const double strides =
        std::max(1.0, std::round(around / naturalStrideM(speed, person.heightM)));
    person.strideM = around / strides;
    person.gait    = std::fmod((phase * strides) + rng.uniform(0.0, 1.0), 1.0);
    return person;
}

/// Whether a person is near enough to draw, and inside the crowd's share that is out and about.
bool outAndAbout(std::uint64_t seed, double busy)
{
    return SplitMix64(seed).uniform() < busy;
}

/// Everyone walking the streets of one settlement.
void walkers(const Settlement& place, const TerrainGrid& grid, std::uint64_t placeSeed,
             double seconds, const CrowdSettings& settings,
             const std::function<void(const Person&)>& add)
{
    for (std::size_t s = 0; s < place.streets.size(); ++s)
    {
        const Street& street = place.streets[s];
        const double  length = glm::distance(street.from, street.to);
        const auto    count =
            static_cast<int>(std::max(1.0, std::round(length / settings.perStreetM)));
        const std::uint64_t streetSeed = hashSeed(placeSeed, s);
        for (int i = 0; i < count; ++i)
        {
            const std::uint64_t who = hashSeed(streetSeed, static_cast<std::uint64_t>(i));
            if (outAndAbout(who, settings.busy))
            {
                add(walker(place, grid, street, hashSeed(who, 1), seconds));
            }
        }
    }
}

/// Whoever is sitting on a bench, or standing about a fountain or a stall.
void aboutTheFurniture(const Settlements& settlements, const TerrainGrid& grid, std::size_t index,
                       std::uint64_t seed, double seconds, const CrowdSettings& settings,
                       const std::function<void(const Person&)>& add)
{
    const Furniture&  item  = settlements.furniture[index];
    const Settlement& place = settlements.places[item.settlement];
    const bool        bench = item.kind == FurnitureKind::BENCH;
    if (!bench && item.kind != FurnitureKind::FOUNTAIN && item.kind != FurnitureKind::STALL)
    {
        return;
    }
    SplitMix64 rng(hashSeed(hashSeed(seed, index + 0x5EA7U), 3));
    if (rng.uniform() > settings.busy * (bench ? 0.55 : 0.8))
    {
        return;
    }
    const Vec2d facing(std::sin(item.angle), std::cos(item.angle));
    const Vec2d across(facing.y, -facing.x);
    if (bench)
    {
        // Along the bench, a little off its middle, facing out from its back.
        const Vec2d at     = item.position + (across * rng.uniform(-kBenchSitM, kBenchSitM));
        Person      person = standing(place, grid, at, facing);
        dress(person, rng);
        person.doing = Activity::SITTING;
        person.gait  = fidget(person, seconds);
        add(person);
        return;
    }
    // Standing about: turned toward whatever they are looking at, shifting their weight.
    const bool fountain = item.kind == FurnitureKind::FOUNTAIN;
    const int  knot     = static_cast<int>(rng.uniform(1.0, fountain ? 3.99 : 2.99));
    for (int i = 0; i < knot; ++i)
    {
        const double angle = rng.uniform(0.0, 2.0 * kPi);
        // Clear of the fountain's basin, or up at the counter of a stall.
        const double reach  = fountain ? rng.uniform(2.9, 4.2) : rng.uniform(1.3, 2.1);
        const Vec2d  at     = item.position + (Vec2d(std::cos(angle), std::sin(angle)) * reach);
        Person       person = standing(place, grid, at, item.position - at);
        dress(person, rng);
        person.doing = Activity::STANDING;
        person.gait  = std::fmod(rng.uniform(0.0, 1.0) + fidget(person, seconds), 1.0);
        add(person);
    }
}

}  // namespace

std::vector<Person> peopleNear(const Settlements& settlements, const TerrainGrid& grid,
                               const Vec3d& camera, double seconds, std::uint64_t seed,
                               const CrowdSettings& settings)
{
    std::vector<Person> people;
    const double        rangeSq = settings.rangeM * settings.rangeM;
    const auto          add     = [&](const Person& person) {
        const Vec3d offset = person.position - camera;
        if (std::cmp_less(people.size(), settings.maxPeople) && glm::dot(offset, offset) <= rangeSq)
        {
            people.push_back(person);
        }
    };

    for (std::size_t index = 0; index < settlements.places.size(); ++index)
    {
        const Settlement& place = settlements.places[index];
        // Skip whole settlements that are out of range (their centre plus their reach).
        const Vec3d centre = place.plane.point(Vec2d(0.0), 0.0);
        if (glm::distance(centre, camera) > settings.rangeM + place.radiusM)
        {
            continue;
        }
        walkers(place, grid, hashSeed(seed, index + 0x9EU), seconds, settings, add);
    }
    for (std::size_t f = 0; f < settlements.furniture.size(); ++f)
    {
        aboutTheFurniture(settlements, grid, f, seed, seconds, settings, add);
    }
    return people;
}

double naturalStrideM(double speedMS, double heightM)
{
    return (heightM / 1.75) * std::clamp(0.74 + (0.42 * speedMS), 0.9, 1.6);
}

}  // namespace StarshipSimulator
