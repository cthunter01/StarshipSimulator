#pragma once

#include <cstdint>
#include <vector>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"

// The people of the habitat: walking the streets of the towns, standing about the square, sitting
// on the benches, working the farmyards. Like the birds and the weather, none of it is simulated or
// remembered: where everyone is follows from the clock, so the same habitat at the same moment is
// always the same, and nothing has to be saved.
namespace StarshipSimulator
{

enum class Activity : std::uint8_t
{
    WALKING,
    STANDING,
    SITTING,
};

/// One person as they are drawn.
struct Person
{
    Vec3d position{0.0};           // between the feet, on the ground
    Vec3d forward{0.0, 0.0, 1.0};  // unit, along the ground
    // 0..1 through a stride (two steps); standing or sitting, through a slow shift of their weight.
    double       gait    = 0.0;
    double       speedMS = 0.0;  // 0 when standing or sitting
    double       strideM = 0.0;  // how far a stride carries them, likewise
    double       grade   = 0.0;  // how steeply the ground rises ahead of them (m per m), likewise
    Activity     doing   = Activity::STANDING;
    double       heightM = 1.75;
    std::uint8_t clothes = 0;  // which of kPersonClothes
    std::uint8_t skin    = 0;  // which of kPersonSkins
    // Who they are: their build, their age and the rest of what they wear follow from it (see
    // person_figure.h).
    std::uint32_t self = 0;
};

inline constexpr std::uint8_t kPersonClothes = 12;
inline constexpr std::uint8_t kPersonSkins   = 6;

/// How many people are about, and how far off they are still drawn.
struct CrowdSettings
{
    double rangeM     = 280.0;  // people nearer than this to the camera are drawn
    double perStreetM = 40.0;   // one walker per this much street
    double busy       = 1.0;    // 0..1: how many are out (fewer at night and in the rain)
    int    maxPeople  = 500;
};

/// The animation clock starts again after this long (s). Whatever anybody does comes round a whole
/// number of times in it, so nobody jumps.
inline constexpr double kPeopleHourS = 3600.0;

/// The people within `settings.rangeM` of a point, at a moment. `seconds` is wall-clock time (they
/// walk in real time, like the spin), and `seed` is the habitat's terrain seed.
[[nodiscard]] std::vector<Person> peopleNear(const Settlements& settlements,
                                             const TerrainGrid& grid, const Vec3d& camera,
                                             double seconds, std::uint64_t seed,
                                             const CrowdSettings& settings = {});

/// How far two steps carry someone of a height at a speed: longer the faster and the taller.
[[nodiscard]] double naturalStrideM(double speedMS, double heightM);

}  // namespace StarshipSimulator
