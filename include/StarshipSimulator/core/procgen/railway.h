#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/transit.h"

// The railway a habitat file draws: a single line that closes on itself, once round the axis or in
// a ring along a valley, through the points of RailwaySpec::route. It is a small mountain railway:
// metre gauge, gentle curves, cuttings and embankments where the land rises and falls a little, a
// masonry viaduct where it crosses a lake or a deep hollow, and electric trains of a few cars that
// keep to a timetable. transit.h's functions (planTramLines, gradeForTrack, tramsAt, ...) call
// these for a line that is `drawn`.
namespace StarshipSimulator
{

/// The track, measured from the rail head (the height every TrackPoint is given at).
inline constexpr double kRailGaugeM     = 1.0;
inline constexpr double kFormationDropM = 0.62;  // the graded ground under the ballast
inline constexpr double kPlatformRiseM  = 0.42;  // a platform's edge, above the rail head
inline constexpr double kPlatformEdgeM  = 1.47;  // and how far it stands from the track's middle
inline constexpr double kPlatformWidthM = 3.6;
inline constexpr double kContactWireM   = 5.25;  // where the pantographs run
inline constexpr double kViaductHalfM   = 2.15;  // half the width over a viaduct's spandrels
inline constexpr double kArchPierM      = 1.9;   // the thickness of its piers at the springing
inline constexpr double kArchCrownDropM =
    1.35;  // from the rail head to the top of an arch's opening

/// A train: its cars are this long over the body, and stand this far apart, middle to middle.
inline constexpr double kCarBodyLengthM  = 16.4;
inline constexpr double kCarPitchM       = 17.1;
inline constexpr double kCarWidthM       = 2.7;
inline constexpr double kCarHeightM      = 3.6;  // the roof's crown above the rail head
inline constexpr double kCarFloorM       = 1.0;
inline constexpr double kBogieFromMiddle = 5.6;  // the car's pivots stand on the track here

/// Plans the railway drawn on a band: its route, its alignment, its bridges and its platforms.
[[nodiscard]] TramLine planRailway(const HabitatGeometry& geometry, const TerrainGrid& grid,
                                   const LandBand& band, const RailwaySpec& railway);

/// Cuts and banks the land along it, with side slopes at a constant angle, and clears its woods.
/// The water and the ground under its bridges are left as they were found.
void gradeForRailway(TerrainGrid& grid, const TramLine& line);

/// Names its platforms after the places they serve, and works out its timetable.
void timeRailway(TramLine& line, const Settlements& settlements);

/// How far open a train's doors are (0 to 1), this long after it stopped and this long before it
/// goes. They are shut a moment before it moves.
[[nodiscard]] double doorsOpenAt(double sinceS, double untilS);

/// Adds the cars of its trains, at a moment.
void addTrains(std::vector<Tram>& cars, const TramLine& line, std::size_t index, double seconds);

/// How far a point on the floor is from the middle of its track (m), if that is within `reachM`;
/// farther off, any distance beyond that.
[[nodiscard]] double railwayDistance(const TramLine& line, double z, double theta, double reachM);
/// Grass has roots this far in under the lowest stones of a track's bed (m; CoverSpot::barred in
/// shaders/include/cover.glsl).
inline constexpr double kRootsUnderBedM = 0.34;

/// How far a point on the floor is from the edge of what the railway has laid on it, its bed of
/// stones (`bedM` to each side) and its platforms (m, negative on it), if that is within `reachM`;
/// farther off, any distance beyond that. In true metres, which the plan's are not where the land
/// stands high above the hull. A platform counts as a little wider than it is, for hardly any roots
/// reach under it.
[[nodiscard]] double railbedDistance(const TramLine& line, double z, double theta, double bedM,
                                     double reachM);

/// The track at a point along a line: where the rail head is and which way it runs. `side` is to
/// the left of the way the trains go, `up` toward the axis and square to the track.
struct RailFrame
{
    Vec3d position{0.0};
    Vec3d ahead{0.0, 0.0, 1.0};
    Vec3d side{1.0, 0.0, 0.0};
    Vec3d up{0.0, 1.0, 0.0};

    /// A point `x` to the left of the track's middle and `y` above the rail head.
    [[nodiscard]] Vec3d at(double x, double y) const { return position + (side * x) + (up * y); }
};
[[nodiscard]] RailFrame railFrameAt(const TramLine& line, double alongM);

/// Adds a drawn railway's track, bridges, overhead line and platforms (railway_mesh.cpp).
void addRailwayMeshes(std::vector<TrackChunk>& chunks, const TramLine& line);

/// What of it you can stand on or walk into: platforms, station houses, viaducts.
[[nodiscard]] StaticColliders railwayColliders(const std::vector<TramLine>& lines);

/// A place in a train to look out from.
struct TrainSeat
{
    std::size_t line  = 0;
    int         train = 0;
    int         car   = 0;     // from the front
    double      x     = 0.75;  // metres left of the car's middle line, as the train goes
    double      z     = 0.4;   // and ahead of its middle
    double      eyeM  = 1.2;   // above its floor: sitting
};

/// Where someone in a seat has their eyes, and which way the car faces, at a moment (the same
/// `seconds` as tramsAt).
struct SeatView
{
    Vec3d  eye{0.0};
    Vec3d  forward{0.0, 0.0, 1.0};  // the way the train goes
    Vec3d  up{0.0, 1.0, 0.0};
    double speedMS = 0.0;
    bool   atStop  = false;
};

/// The same for a car whose place is known already.
[[nodiscard]] SeatView seatIn(const Tram& car, const TrainSeat& seat);

/// Nothing if there is no such train or car.
[[nodiscard]] std::optional<SeatView> seatView(const std::vector<TramLine>& lines,
                                               const TrainSeat& seat, double seconds);

/// The car a seat is in, among the cars there are now; null if it is not among them.
[[nodiscard]] const Tram* carOf(std::span<const Tram> trams, const TrainSeat& seat);

/// The stop a train comes to next, or stands at, from a place along its line; null if it has none.
[[nodiscard]] const TramStop* nextStop(const TramLine& line, double alongM);

/// How long until a train stands at a stop with its doors open (s); 0 while one does.
[[nodiscard]] double secondsUntilTrain(const TramLine& line, std::size_t stop, double seconds);

/// The platform somebody is standing on: a railway among `lines`, and one of its stops.
struct OnPlatform
{
    std::size_t line = 0;
    std::size_t stop = 0;

    bool operator==(const OnPlatform&) const = default;
};
[[nodiscard]] std::optional<OnPlatform> platformUnder(const std::vector<TramLine>& lines,
                                                      const Vec3d&                 feet);

/// Where to stand beside a line's stop, on its platform if it has one, and which way to face to
/// look along the track (a point on the ground; `heightM` is how far above it one stands).
struct StopStand
{
    Vec3d position{0.0};
    Vec3d along{0.0, 0.0, 1.0};
};
[[nodiscard]] StopStand standAt(const TramLine& line, const TramStop& stop);

}  // namespace StarshipSimulator
