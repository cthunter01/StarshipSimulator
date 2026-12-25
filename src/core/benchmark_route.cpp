#include "StarshipSimulator/core/benchmark_route.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/transit.h"

namespace StarshipSimulator
{

namespace
{

int measuredFramesOf(const BenchmarkRoute& route, const RouteLeg& leg)
{
    return std::max(1, static_cast<int>(std::lround(leg.seconds / route.tickSeconds)));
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
         .legs  = {
             {.name        = "the pass",
              .bookmarks   = {"river_cut", "shore"},
              .seconds     = 10.0,
              .followTrain = true,
              .trainAtS    = 4.0},
             {.name         = "the shore",
              .bookmarks    = {"shore"},
              .seconds      = 5.0,
              .aboveM       = 0.7,
              .turnDeg      = -30.0,
              .pitchFromDeg = -6.0,
              .pitchToDeg   = 2.0},
             {.name = "looking up", .bookmarks = {"shore"}, .seconds = 6.0, .pitchToDeg = 80.0}}}};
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
        return RouteMoment{.leg       = i,
                           .first     = into == 0,
                           .measured  = into >= route.warmupFrames,
                           .seconds   = done * route.tickSeconds,
                           .turnDeg   = leg.turnDeg * glm::smoothstep(0.0, 1.0, share),
                           .tilt      = glm::smoothstep(0.0, 1.0, share),
                           .legIsOver = into + 1 == all};
    }
    return std::nullopt;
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
    const auto               look = [&](double seconds) {
        for (const Tram& car : tramsAt(lines, seconds))
        {
            const double far = glm::distance(car.position, place);
            if (car.kind != CarKind::TRAM && (!best || far < best->nearestM - 1e-6))
            {
                best = TrainPass{
                    .line = car.line, .train = car.train, .atS = seconds, .nearestM = far};
            }
        }
    };
    for (double t = fromS; t < fromS + kLongestWaitS; t += kStepS)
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
        for (double t = std::max(around - kStepS, fromS); t <= around + kStepS; t += kFineS)
        {
            look(t);
        }
    }
    return best;
}

}  // namespace StarshipSimulator
