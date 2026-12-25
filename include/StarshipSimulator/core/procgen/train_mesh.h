#pragma once

#include <array>
#include <span>

#include "StarshipSimulator/core/procgen/mesh.h"

// The cars of a drawn railway's trains: a small electric multiple unit, a driving car at each end
// and coaches between. Every mesh faces +z with its origin on the rail head under its middle, +x to
// its left. The bodies are smooth shells: the shader paints their windows, doors and livery from
// where on the car a point is, so the layout below is written out again in
// shaders/include/railway.glsl.
namespace StarshipSimulator
{

namespace car_layout
{
/// The glass runs between these heights above the rail head.
inline constexpr double kSillM = 1.72;
inline constexpr double kHeadM = 2.72;

/// Something along the side of a car: its middle, and half its width.
struct Opening
{
    double z    = 0.0;
    double half = 0.0;
};
inline constexpr std::array<Opening, 6> kCoachWindows{
    {{-6.75, 0.62}, {-3.0, 0.86}, {-1.0, 0.86}, {1.0, 0.86}, {3.0, 0.86}, {6.75, 0.62}}};
inline constexpr std::array<Opening, 2> kCoachDoors{{{-5.0, 0.66}, {5.0, 0.66}}};
inline constexpr std::array<Opening, 5> kDrivingWindows{
    {{-6.75, 0.62}, {-3.0, 0.86}, {-1.0, 0.86}, {1.0, 0.86}, {4.6, 0.62}}};
inline constexpr std::array<Opening, 2> kDrivingDoors{{{-5.0, 0.66}, {2.9, 0.66}}};
inline constexpr double                 kCabFromM  = 5.5;  // the driver's, behind a partition
inline constexpr double                 kNoseFromM = 6.55;
}  // namespace car_layout

[[nodiscard]] CpuMesh buildDrivingCar();
[[nodiscard]] CpuMesh buildCoach();
/// One bogie: two axles, their wheels standing on the rails, in an outside frame; with its springs,
/// dampers and brakes, or plain, for farther off.
[[nodiscard]] CpuMesh buildBogie(bool details);
/// A whole car, bogies and all, as a few faces: for seeing across the habitat.
[[nodiscard]] CpuMesh buildFarCar();
/// What a passenger sees: walls with open windows, floor, ceiling, seats. It faces inward, so it is
/// drawn only for the car the eye is in.
[[nodiscard]] CpuMesh buildCarInside(bool driving);

}  // namespace StarshipSimulator
