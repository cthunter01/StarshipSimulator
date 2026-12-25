#pragma once

#include <optional>
#include <string>
#include <vector>

#include "StarshipSimulator/core/benchmark_route.h"
#include "StarshipSimulator/core/frame_times.h"

namespace StarshipSimulator
{

/// A benchmark route being walked (Application's part of it is in route_benchmark.cpp).
struct RouteRun
{
    struct Leg
    {
        std::string name;
        std::string where;  // which bookmark it stood at, and what it made do with
        FrameTimes  times;
    };

    const BenchmarkRoute*      route = nullptr;
    int                        frame = 0;  // the next to draw
    std::optional<RouteMoment> now;        // the one drawn last
    std::vector<double>        frameMs;    // of every measured frame
    std::vector<double>        legMs;      // and of this leg's
    std::vector<Leg>           legs;
    std::optional<TrainPass>   pass;         // the train being watched on this leg
    double                     yaw   = 0.0;  // of the view the leg starts from
    double                     pitch = 0.0;
};

}  // namespace StarshipSimulator
