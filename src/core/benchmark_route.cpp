#include "StarshipSimulator/core/benchmark_route.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/transit.h"

namespace StarshipSimulator
{

namespace
{

int measuredFramesOf(const BenchmarkRoute& route, const RouteLeg& leg)
{
    return std::max(1, static_cast<int>(std::lround(leg.seconds / route.tickSeconds)));
}

/// Whether a river or a lake covers the ground as it is drawn. A cutting may go deeper than the
/// water lies without any in it: that takes a shore near by.
bool underWater(const HabitatGeometry& geometry, const TerrainGrid& terrain,
                const SurfaceSpot& spot)
{
    constexpr double kOfTheShoreM = 4.0;
    return terrain.groundHeight(spot.z, spot.theta) < geometry.waterLevelAt(spot.z) &&
           geometry.landscape().shoreDistance(spot.z, spot.theta, 100.0) < kOfTheShoreM;
}

}  // namespace

int BenchmarkRoute::measuredFrames() const
{
    int total = 0;
    for (const RouteLeg& leg : legs)
    {
        total += measuredFramesOf(*this, leg);
    }
    return total;
}

int BenchmarkRoute::frames() const
{
    return measuredFrames() + (warmupFrames * static_cast<int>(legs.size()));
}

const std::vector<BenchmarkRoute>& benchmarkRoutes()
{
    static const std::vector<BenchmarkRoute> kRoutes{
        {.name  = "up_close",
         .about = "a train passing close by, the shore from low down, then up to the land overhead",
         .legs  = {{.name         = "the pass",
                    .bookmarks    = {"river_cut", "shore"},
                    .seconds      = 10.0,
                    .aboveM       = std::nullopt,
                    .followTrain  = true,
                    .trainAtS     = 4.0,
                    .pitchFromDeg = std::nullopt,
                    .pitchToDeg   = std::nullopt},
                   {.name         = "the shore",
                    .bookmarks    = {"shore"},
                    .seconds      = 5.0,
                    .atWater      = true,
                    .aboveM       = 0.5,
                    .turnFromDeg  = 50.0,
                    .turnDeg      = -20.0,
                    .pitchFromDeg = -14.0,
                    .pitchToDeg   = 0.0},
                   {.name         = "looking up",
                    .bookmarks    = {"shore"},
                    .seconds      = 6.0,
                    .aboveM       = std::nullopt,
                    .pitchFromDeg = std::nullopt,
                    .pitchToDeg   = 80.0}}}};
    return kRoutes;
}

const BenchmarkRoute* benchmarkRouteNamed(std::string_view name)
{
    const auto& routes = benchmarkRoutes();
    const auto  found  = std::ranges::find(routes, name, &BenchmarkRoute::name);
    return found != routes.end() ? &*found : nullptr;
}

std::optional<RouteMoment> routeAt(const BenchmarkRoute& route, int frame)
{
    int into = frame;
    for (std::size_t i = 0; i < route.legs.size(); ++i)
    {
        const RouteLeg& leg      = route.legs[i];
        const int       measured = measuredFramesOf(route, leg);
        const int       all      = route.warmupFrames + measured;
        if (into >= all)
        {
            into -= all;
            continue;
        }
        const int    done  = std::max(into - route.warmupFrames, 0);
        const double share = measured > 1 ? static_cast<double>(done) / (measured - 1) : 1.0;
        return RouteMoment{
            .leg       = i,
            .first     = into == 0,
            .measured  = into >= route.warmupFrames,
            .seconds   = done * route.tickSeconds,
            .turnDeg   = std::lerp(leg.turnFromDeg, leg.turnDeg, glm::smoothstep(0.0, 1.0, share)),
            .tilt      = glm::smoothstep(0.0, 1.0, share),
            .legIsOver = into + 1 == all};
    }
    return std::nullopt;
}

std::optional<WatersEdge> watersEdgeNear(const HabitatGeometry& geometry,
                                         const TerrainGrid& terrain, const LandBand& band,
                                         const Vec2d&                                   from,
                                         const std::function<bool(const SurfaceSpot&)>& builtOn)
{
    constexpr double kFarthestM = 80.0;
    constexpr double kStepM     = 0.25;
    constexpr double kWideM     = 4.0;  // of water in front of one, not a puddle
    constexpr double kDryM      = 0.7;  // from the edge to the feet
    constexpr int    kWays      = 96;
    const auto       wet        = [&](const Vec2d& way, double metres) {
        return underWater(geometry, terrain, band.toSurface(from + (way * metres)));
    };
    std::optional<double> nearest;
    Vec2d                 toward(0.0);
    for (int i = 0; i < kWays; ++i)
    {
        const double angle = (2.0 * kPi * i) / kWays;
        const Vec2d  way(std::cos(angle), std::sin(angle));
        // From the water, should one begin in it, first out onto the land.
        bool dry = !wet(way, 0.0);
        for (const double metres : evenSteps(kStepM, nearest.value_or(kFarthestM), kStepM))
        {
            const bool now = wet(way, metres);
            if (dry && now && wet(way, metres + (0.5 * kWideM)) && wet(way, metres + kWideM) &&
                !builtOn(band.toSurface(from + (way * metres))))
            {
                nearest = metres;
                toward  = way;
                break;
            }
            dry = !now;
        }
    }
    if (!nearest)
    {
        return std::nullopt;
    }
    // The edge itself lies somewhere in that last step.
    double land  = *nearest - kStepM;
    double water = *nearest;
    for (int i = 0; i < 8; ++i)
    {
        const double middle                  = 0.5 * (land + water);
        (wet(toward, middle) ? water : land) = middle;
    }
    WatersEdge edge;
    edge.spot              = band.toSurface(from + (toward * (land - kDryM)));
    edge.awayM             = std::abs(land - kDryM);
    const SurfaceSpot on   = band.toSurface(from + (toward * (land + 1.0)));
    const Vec3d       here = geometry.surfacePoint(edge.spot.z, edge.spot.theta);
    const Vec3d       up   = HabitatGeometry::localUp(here);
    const Vec3d       way  = geometry.surfacePoint(on.z, on.theta) - here;
    edge.outward           = glm::normalize(way - (up * glm::dot(way, up)));
    return edge;
}

std::optional<Vec3d> middleOfTrain(const std::vector<TramLine>& lines, std::size_t line,
                                   std::uint32_t train, double seconds)
{
    Vec3d sum(0.0);
    int   cars = 0;
    for (const Tram& car : tramsAt(lines, seconds))
    {
        if (car.line == line && car.train == train)
        {
            sum += car.position;
            ++cars;
        }
    }
    return cars > 0 ? std::optional<Vec3d>(sum / static_cast<double>(cars)) : std::nullopt;
}

std::optional<TrainPass> nextTrainPast(const std::vector<TramLine>& lines, const Vec3d& place,
                                       double fromS)
{
    // The longest a railway keeps anyone waiting, looked over in steps in which a train moves a
    // few metres, and then again closely around the best of them.
    constexpr double kLongestWaitS = 1500.0;
    constexpr double kStepS        = 0.5;
    constexpr double kFineS        = 0.02;

    std::optional<TrainPass> best;
    // By the middle of the train, which is what the camera follows: by the nearest of its cars the
    // pass would be timed as the last one goes by, with the train already on its way.
    // And only one that was still coming: a train that has just gone by when the search begins is
    // nearest at that very moment, and would be watched leaving.
    using Which = std::pair<std::size_t, std::uint32_t>;
    std::map<Which, double> before;
    const auto              look = [&](double seconds) {
        std::map<Which, std::pair<Vec3d, int>> trains;
        for (const Tram& car : tramsAt(lines, seconds))
        {
            if (car.kind != CarKind::TRAM)
            {
                auto& [sum, cars] = trains[{car.line, car.train}];
                sum += car.position;
                ++cars;
            }
        }
        for (const auto& [which, middle] : trains)
        {
            const Vec3d  at     = middle.first / static_cast<double>(middle.second);
            const double far    = glm::distance(at, place);
            const auto   was    = before.find(which);
            const bool   coming = was != before.end() && far < was->second;
            before[which]       = far;
            if (coming && (!best || far < best->nearestM - 1e-6))
            {
                best = TrainPass{
                    .line = which.first, .train = which.second, .atS = seconds, .nearestM = far};
            }
        }
    };
    for (const double t : evenSteps(fromS, fromS + kLongestWaitS, kStepS))
    {
        look(t);
        // Near enough to have passed, and now gone again: this is the next one, not the nearest
        // of all day.
        if (best && best->nearestM < 60.0 && t - best->atS > 20.0)
        {
            break;
        }
    }
    if (best)
    {
        const double around = best->atS;
        before.clear();
        for (const double t :
             evenSteps(std::max(around - kStepS, fromS), around + kStepS + (0.5 * kFineS), kFineS))
        {
            look(t);
        }
    }
    return best;
}

}  // namespace StarshipSimulator
