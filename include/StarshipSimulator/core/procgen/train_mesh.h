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
inline constexpr std::array<Opening, 6> kCoachWindows{{{.z = -6.75, .half = 0.62},
                                                       {.z = -3.0, .half = 0.86},
                                                       {.z = -1.0, .half = 0.86},
                                                       {.z = 1.0, .half = 0.86},
                                                       {.z = 3.0, .half = 0.86},
                                                       {.z = 6.75, .half = 0.62}}};
inline constexpr std::array<Opening, 2> kCoachDoors{
    {{.z = -5.0, .half = 0.66}, {.z = 5.0, .half = 0.66}}};
inline constexpr std::array<Opening, 5> kDrivingWindows{{{.z = -6.75, .half = 0.62},
                                                         {.z = -3.0, .half = 0.86},
                                                         {.z = -1.0, .half = 0.86},
                                                         {.z = 1.0, .half = 0.86},
                                                         {.z = 4.6, .half = 0.62}}};
inline constexpr std::array<Opening, 2> kDrivingDoors{
    {{.z = -5.0, .half = 0.66}, {.z = 2.9, .half = 0.66}}};
inline constexpr double kCabFromM  = 5.5;  // the driver's, behind a partition
inline constexpr double kNoseFromM = 6.55;

/// Inside: how far the walls stand from the middle, and where the ends are.
inline constexpr double kWallM     = 1.22;
inline constexpr double kCeilingM  = 2.975;  // where the shell leaves room for the walls
inline constexpr double kDoorHeadM = 2.78;   // the top of a doorway
inline constexpr double kBackWallM = -8.12;  // of every car, and
inline constexpr double kCoachEndM = 8.12;   // the other end of a coach; a driving car's is the cab
inline constexpr double kPoleM     = 0.45;   // the poles beside the aisle, from the middle
inline constexpr double kPoleHalfM = 0.016;

/// A row of seats, two to each side of the aisle: where their backs are, and which way they face
/// (+1: toward +z).
struct SeatRow
{
    double back   = 0.0;
    double facing = 1.0;
};
/// How far a row reaches from its back, and from the wall to the arm rest by the aisle.
inline constexpr double kSeatDeepM  = 0.56;
inline constexpr double kSeatAisleM = 0.247;
/// The middles of its two seats, from the car's.
inline constexpr std::array<double, 2>  kSeatsAcrossM{0.51, 0.96};
inline constexpr std::array<SeatRow, 9> kCoachSeats{{{.back = -8.10, .facing = 1.0},
                                                     {.back = -3.98, .facing = 1.0},
                                                     {.back = -2.02, .facing = -1.0},
                                                     {.back = -1.98, .facing = 1.0},
                                                     {.back = -0.02, .facing = -1.0},
                                                     {.back = 0.02, .facing = 1.0},
                                                     {.back = 1.98, .facing = -1.0},
                                                     {.back = 2.02, .facing = 1.0},
                                                     {.back = 3.98, .facing = -1.0}}};
inline constexpr std::array<double, 2>  kCoachPoles{-4.2, 4.2};
inline constexpr std::array<double, 2>  kDrivingPoles{-4.2, 2.1};

/// What a kind of car has.
[[nodiscard]] constexpr std::span<const Opening> doors(bool driving)
{
    return driving ? kDrivingDoors : kCoachDoors;
}
[[nodiscard]] constexpr std::span<const SeatRow> seats(bool driving)
{
    return std::span(kCoachSeats).first(driving ? 7 : kCoachSeats.size());
}
[[nodiscard]] constexpr std::span<const double> poles(bool driving)
{
    return driving ? kDrivingPoles : kCoachPoles;
}
[[nodiscard]] constexpr double frontWall(bool driving)
{
    return driving ? kCabFromM : kCoachEndM;
}
}  // namespace car_layout

/// How far a leaf of a door has moved when it is `open` (0 to 1): first out of the car's side, then
/// along it, away from the other leaf.
struct DoorSlide
{
    double outM   = 0.0;
    double alongM = 0.0;
};
[[nodiscard]] DoorSlide doorSlide(double open);

/// The bodies, with holes where their doors are.
[[nodiscard]] CpuMesh buildDrivingCar();
[[nodiscard]] CpuMesh buildCoach();
/// All the leaves of a car's doors, shut.
[[nodiscard]] CpuMesh buildDoors(bool driving);
/// Those on one side (+1: left, -1: right) that slide one way (+1: toward +z), as they are shut:
/// moved by a doorSlide they are open.
[[nodiscard]] CpuMesh buildDoorLeaves(bool driving, double side, double way);
/// One bogie: two axles, their wheels standing on the rails, in an outside frame; with its springs,
/// dampers and brakes, or plain, for farther off.
[[nodiscard]] CpuMesh buildBogie(bool details);
/// A whole car, bogies and all, as a few faces: for seeing across the habitat.
[[nodiscard]] CpuMesh buildFarCar();
/// What a passenger sees: walls with open windows and doorways, floor, ceiling, seats. It faces
/// inward, so it is drawn only for the car the eye is in, and for those with open doors.
[[nodiscard]] CpuMesh buildCarInside(bool driving);

}  // namespace StarshipSimulator
