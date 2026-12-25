#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/benchmark_route.h"
#include "StarshipSimulator/core/frame_times.h"

namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

TEST(FrameTimes, PercentilesAreFramesThatWereDrawn)
{
    std::vector<double> ms;
    for (int i = 100; i >= 1; --i)
    {
        ms.push_back(i);
    }
    const FrameTimes times = summarizeFrameTimes(ms);
    EXPECT_EQ(times.frames, 100U);
    EXPECT_DOUBLE_EQ(times.averageMs, 50.5);
    EXPECT_DOUBLE_EQ(times.medianMs, 50.0);
    EXPECT_DOUBLE_EQ(times.p95Ms, 95.0);
    EXPECT_DOUBLE_EQ(times.p99Ms, 99.0);
    EXPECT_DOUBLE_EQ(times.worstMs, 100.0);
    EXPECT_EQ(summarizeFrameTimes({}).frames, 0U);
    EXPECT_DOUBLE_EQ(summarizeFrameTimes(std::vector<double>{7.0}).p99Ms, 7.0);
}

TEST(FrameTimes, TellsAPacedDisplayFromAFreeOne)
{
    std::vector<double> paced;
    std::vector<double> free;
    for (int i = 0; i < 1000; ++i)
    {
        paced.push_back((i % 3 == 0 ? 3.0 : 2.0) * 1000.0 / 165.0);
        free.push_back(20.0 + (i * 0.0137));
    }
    EXPECT_GT(shareOnRefresh(paced, 165.0), 0.99);
    EXPECT_NEAR(shareOnRefresh(free, 165.0), 0.08, 0.03);
    EXPECT_DOUBLE_EQ(shareOnRefresh(free, 0.0), 0.0);
}

TEST(FrameTimes, FindsAProcessInNvidiaSmisList)
{
    const std::string list =
        "# gpu         pid   type     fb   ccpm    command \n"
        "# Idx           #    C/G     MB     MB    name \n"
        "    0       1403     G      4      0    Xorg           \n"
        "    0      29718   C+G   1238      0    StarshipSimulator\n";
    EXPECT_DOUBLE_EQ(graphicsMemoryOf(list, 29718), 1238.0);
    EXPECT_LT(graphicsMemoryOf(list, 1), 0.0);
    EXPECT_LT(graphicsMemoryOf("", 1), 0.0);
    EXPECT_LT(graphicsMemoryOf("    0      -      -      -      -    -\n", 1), 0.0);
}

TEST(BenchmarkRoute, IsTheSamePicturesEveryTime)
{
    const BenchmarkRoute* route = benchmarkRouteNamed("up_close");
    ASSERT_NE(route, nullptr);
    EXPECT_EQ(benchmarkRouteNamed("nowhere"), nullptr);
    std::size_t leg      = 0;
    int         measured = 0;
    int         arrivals = 0;
    double      before   = -1.0;
    for (int frame = 0; frame < route->frames(); ++frame)
    {
        const auto moment = routeAt(*route, frame);
        ASSERT_TRUE(moment.has_value());
        arrivals += moment->first ? 1 : 0;
        measured += moment->measured ? 1 : 0;
        if (moment->leg != leg)
        {
            leg    = moment->leg;
            before = -1.0;
            EXPECT_TRUE(moment->first);
        }
        // The world holds still while a place warms up, then goes on step by step.
        EXPECT_TRUE(moment->measured || moment->seconds == 0.0);
        EXPECT_GE(moment->seconds, before);
        before = moment->seconds;
        if (moment->legIsOver)
        {
            EXPECT_DOUBLE_EQ(moment->tilt, 1.0);
            EXPECT_DOUBLE_EQ(moment->turnDeg, route->legs[leg].turnDeg);
        }
    }
    // One of its places is down at the water, lower than anyone stands.
    EXPECT_TRUE(std::ranges::any_of(
        route->legs, [](const RouteLeg& low) { return low.atWater && low.aboveM < 1.0; }));
    EXPECT_EQ(arrivals, static_cast<int>(route->legs.size()));
    EXPECT_EQ(measured, route->measuredFrames());
    EXPECT_FALSE(routeAt(*route, route->frames()).has_value());
}

}  // namespace
