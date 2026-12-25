#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/transit.h"

// Short walks for measuring frame times. A route takes the same number of frames whatever the
// machine, each a fixed step of the world after the last, so two builds or two graphics cards are
// timed on exactly the same pictures. Its places are bookmarks looked up by name, so it runs in any
// habitat that has them.
namespace StarshipSimulator
{

/// One stretch of a route: standing in one place while the world goes on.
struct RouteLeg
{
    std::string              name;
    std::vector<std::string> bookmarks;  // where to stand: the first of these the habitat has
    double                   seconds = 5.0;
    // Goes on from there to the nearest edge of the water (watersEdgeNear), and looks out over it.
    bool                  atWater = false;
    std::optional<double> aboveM;  // the eye's height over the ground there (default: standing)
    bool                  followTrain = false;  // timed so that it passes, and watching it go by
    double                trainAtS    = 0.0;    // how far into the leg it is nearest
    // Otherwise the view turns from so far off the bookmark's own heading, or the straight way out
    // over the water, to so far off it, and tilts from one pitch to another (unset: the
    // bookmark's).
    double                turnFromDeg = 0.0;
    double                turnDeg     = 0.0;
    std::optional<double> pitchFromDeg;
    std::optional<double> pitchToDeg;
};

struct BenchmarkRoute
{
    std::string           name;
    std::string           about;
    std::vector<RouteLeg> legs;
    double                tickSeconds = 1.0 / 30.0;  // of the world, from one frame to the next
    int warmupFrames                  = 45;  // at the start of each leg, held still and not counted

    [[nodiscard]] int frames() const;  // all of them
    [[nodiscard]] int measuredFrames() const;
};

/// Where a route is at its `frame`th picture (from 0).
struct RouteMoment
{
    std::size_t leg       = 0;
    bool        first     = false;  // of the leg: time to go there
    bool        measured  = false;  // past the warm-up
    double      seconds   = 0.0;    // into the leg
    double      turnDeg   = 0.0;
    double      tilt      = 0.0;    // 0 at the pitch it begins with, 1 at the one it ends with
    bool        legIsOver = false;  // the last frame of the leg
};

[[nodiscard]] const std::vector<BenchmarkRoute>& benchmarkRoutes();
[[nodiscard]] const BenchmarkRoute*              benchmarkRouteNamed(std::string_view name);

/// Nothing once the route is done.
[[nodiscard]] std::optional<RouteMoment> routeAt(const BenchmarkRoute& route, int frame);

/// A place to stand with the water at one's feet.
struct WatersEdge
{
    SurfaceSpot spot;          // on the dry side of the edge
    Vec3d       outward{0.0};  // level, one long: the shortest way to the water and on over it
    double      awayM = 0.0;   // how far it is from where the search began
};
/// The nearest edge of a river or a lake to a place on a band's plan, by the ground as it is drawn;
/// nothing where there is no water within a short walk. `builtOn` says where something stands, a
/// viaduct's pier or a boathouse: not there.
[[nodiscard]] std::optional<WatersEdge> watersEdgeNear(
    const HabitatGeometry& geometry, const TerrainGrid& terrain, const LandBand& band,
    const Vec2d& from, const std::function<bool(const SurfaceSpot&)>& builtOn);

/// When the middle of a train next comes nearest to a place, at or after `fromS` on the clock
/// tramsAt goes by (s), and which one. Nothing where no train runs.
struct TrainPass
{
    std::size_t   line     = 0;
    std::uint32_t train    = 0;
    double        atS      = 0.0;
    double        nearestM = 0.0;
};
[[nodiscard]] std::optional<TrainPass> nextTrainPast(const std::vector<TramLine>& lines,
                                                     const Vec3d& place, double fromS);

/// The middle of a train at a moment.
[[nodiscard]] std::optional<Vec3d> middleOfTrain(const std::vector<TramLine>& lines,
                                                 std::size_t line, std::uint32_t train,
                                                 double seconds);

}  // namespace StarshipSimulator
