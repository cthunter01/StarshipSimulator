#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/journey.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"

// Island Three, composed as After Rain is, but in valleys: a lake and a town in one, a second lake
// in the next, a railway in a ring down each, and mountains along the glass between them.
namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

const Scenario& island()
{
    static const Scenario kIsland =
        loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" / "island_three.toml")
            .value();
    return kIsland;
}

const HabitatGeometry& geometry()
{
    static const HabitatGeometry kGeometry{island().habitat};
    return kGeometry;
}

double heightAt(int band, double acrossM, double alongM)
{
    const SurfaceSpot spot = geometry().band(band).toSurface(Vec2d(acrossM, alongM));
    return geometry().terrainHeight(spot.z, spot.theta);
}

double shoreAt(int band, double acrossM, double alongM)
{
    const SurfaceSpot spot = geometry().band(band).toSurface(Vec2d(acrossM, alongM));
    return geometry().landscape().shoreDistance(spot.z, spot.theta, 500.0);
}

TEST(IslandThree, TheDrawnLakesLieInNeighbouringValleysAndTheThirdKeepsItsOwn)
{
    std::vector<int> drawn;
    std::vector<int> byChance;
    for (const Lake& lake : geometry().landscape().lakes())
    {
        (lake.drawn ? drawn : byChance).push_back(lake.valley);
    }
    std::ranges::sort(drawn);
    EXPECT_EQ(drawn, (std::vector<int>{0, 1}));
    ASSERT_FALSE(byChance.empty());
    EXPECT_TRUE(std::ranges::all_of(byChance, [](int valley) { return valley == 2; }));
}

TEST(IslandThree, TheFarLakesIslandHasThreeArmsStandingInWater)
{
    const LakeSpec& lake = island().habitat.terrain.lakes.at(1);
    ASSERT_EQ(lake.islands.size(), 3U);
    for (const PlanStroke& arm : lake.islands)
    {
        const double x = 0.5 * (arm.x0 + arm.x1);
        const double y = 0.5 * (arm.y0 + arm.y1);
        EXPECT_GT(heightAt(lake.band, lake.acrossM + x, lake.alongM + y), kWaterLevelM);
    }
    EXPECT_LT(heightAt(lake.band, lake.acrossM, lake.alongM + 330.0), kWaterLevelM);
    EXPECT_LT(heightAt(lake.band, lake.acrossM + 260.0, lake.alongM - 200.0), kWaterLevelM);
    EXPECT_LT(heightAt(lake.band, lake.acrossM - 260.0, lake.alongM - 200.0), kWaterLevelM);
}

TEST(IslandThree, TheRiversRunIntoTheDrawnLakesAndNeverJump)
{
    for (const LakeSpec& lake : island().habitat.terrain.lakes)
    {
        const LandBand& band = geometry().band(lake.band);
        double          last = 0.0;
        for (const double z : evenSteps(lake.alongM - 2500.0, lake.alongM + 2502.0, 5.0))
        {
            const double x = band.toPlan(z, geometry().landscape().riverAngle(lake.band, z)).x;
            if (z > lake.alongM - 2500.0)
            {
                EXPECT_LT(std::abs(x - last), 14.0) << "in valley " << lake.band << " at " << z;
            }
            last = x;
            if (std::abs(z - lake.alongM) > 1000.0)  // (an island stands clear of the river)
            {
                EXPECT_LT(shoreAt(lake.band, x, z), 0.0)
                    << "in valley " << lake.band << " at " << z;
            }
        }
    }
}

TEST(IslandThree, MountainsStandAlongTheGlassAndLeaveItsPromenadeLevel)
{
    for (int band = 0; band < 3; ++band)
    {
        const double edge    = geometry().band(band).halfWidthM;
        double       highest = 0.0;
        for (const double z : evenSteps(-6000.0, 14000.0, 170.0))
        {
            for (const double side : {-1.0, 1.0})
            {
                EXPECT_NEAR(heightAt(band, side * (edge - 4.0), z), 0.0, 4.0);
                for (const double in : evenSteps(200.0, 710.0, 50.0))
                {
                    highest = std::max(highest, heightAt(band, side * (edge - in), z));
                }
            }
        }
        EXPECT_GT(highest, 200.0) << "in valley " << band;
        EXPECT_LE(highest, geometry().highestGroundM());
    }
}

TEST(IslandThree, ItsBookmarksStandOnDryLandInTheirOwnValleys)
{
    ASSERT_GE(island().bookmarks.size(), 5U);
    int elsewhere = 0;
    for (const Bookmark& mark : island().bookmarks)
    {
        const int band = mark.band.value_or(island().start.band);
        elsewhere += band != island().start.band ? 1 : 0;
        EXPECT_FALSE(mark.caption.empty()) << mark.name;
        if (mark.aboveM == 0.0)
        {
            EXPECT_GT(shoreAt(band, mark.acrossM, mark.alongM), 0.5) << mark.name;
            const SurfaceSpot at =
                geometry().band(band).toSurface(Vec2d(mark.acrossM, mark.alongM));
            EXPECT_GT(geometry().distanceToWindow(at.z, at.theta, geometry().radius()), 5.0)
                << mark.name;
        }
    }
    const Bookmark& shore = island().bookmarks.front();
    EXPECT_LT(shoreAt(island().start.band, shore.acrossM, shore.alongM), 40.0);
    EXPECT_GE(elsewhere, 1);
}

TEST(IslandThree, WhatIsDrawnInItsValleysSurvivesSavingAndLoading)
{
    const auto copy = parseScenario(serializeScenario(island()));
    ASSERT_TRUE(copy.has_value()) << copy.error().describe();
    EXPECT_EQ(serializeScenario(*copy), serializeScenario(island()));
    const HabitatSpec& was = island().habitat;
    const HabitatSpec& is  = copy->habitat;
    ASSERT_EQ(is.terrain.lakes.size(), was.terrain.lakes.size());
    EXPECT_EQ(is.terrain.lakes[0].band, 1);
    EXPECT_EQ(is.settlements.towns.at(0).band, 1);
    ASSERT_EQ(is.railways.size(), was.railways.size());
    for (std::size_t i = 0; i < is.railways.size(); ++i)
    {
        EXPECT_EQ(is.railways[i].band, was.railways[i].band);
        EXPECT_EQ(is.railways[i].showAcrossM, was.railways[i].showAcrossM);
    }
    const auto other = std::ranges::find(copy->bookmarks, "other_shore", &Bookmark::name);
    ASSERT_NE(other, copy->bookmarks.end());
    EXPECT_EQ(other->band, 0);
}

TEST(IslandThree, NothingCanBeDrawnOnLandThatIsNotThere)
{
    HabitatSpec spec = island().habitat;
    ASSERT_TRUE(validate(spec).empty());
    spec.terrain.lakes[0].band = 3;
    EXPECT_FALSE(validate(spec).empty());
    spec                  = island().habitat;
    spec.railways[1].band = spec.railways[0].band;  // two in one valley
    EXPECT_FALSE(validate(spec).empty());
}

TEST(IslandThree, EachValleysRailwayIsARingThatKeepsToIt)
{
    const TerrainGrid           grid  = sampleTerrain(geometry(), 16.0);
    const std::vector<TramLine> lines = planTramLines(geometry(), grid);
    int                         rings = 0;
    for (const TramLine& line : lines)
    {
        if (!line.drawn)
        {
            continue;
        }
        ++rings;
        EXPECT_GT(line.lengthM, 9000.0);
        EXPECT_FALSE(line.platforms.empty());
        ASSERT_GT(line.track.size(), 100U);
        EXPECT_LT(glm::distance(line.track.front().position, line.track.back().position), 0.01);
        for (std::size_t i = 1; i < line.track.size(); ++i)
        {
            EXPECT_LT(glm::distance(line.track[i].position, line.track[i - 1].position), 30.0);
            EXPECT_LT(std::abs(line.track[i].plan.x), line.band.halfWidthM - 100.0);
            EXPECT_GT(line.track[i].railHeightM, kWaterLevelM + 0.5);
        }
    }
    EXPECT_EQ(rings, 3);
}

TEST(IslandThree, TheCrossingIsSmoothAtThisSizeAndPassesOverTheGlass)
{
    const auto end = [](const char* name, const Vec2d& landmark) {
        const auto  mark  = std::ranges::find(island().bookmarks, name, &Bookmark::name);
        const auto& band  = geometry().band(mark->band.value_or(island().start.band));
        const auto  at    = band.toSurface(Vec2d(mark->acrossM, mark->alongM));
        const auto  there = band.toSurface(landmark);
        const Vec3d foot  = geometry().surfacePoint(at.z, at.theta);
        return JourneyEnd{.eye      = foot + (HabitatGeometry::localUp(foot) * 1.7),
                          .forward  = band.alongDirection(at.theta),
                          .landmark = geometry().surfacePoint(there.z, there.theta)};
    };
    ASSERT_TRUE(island().journey.has_value());
    const Journey journey(end("shore", island().journey->fromLandmark),
                          end("other_shore", island().journey->toLandmark));
    EXPECT_LE(journey.lengthS(), 100.0);
    const double dt        = 1.0 / 60.0;
    JourneyPose  last      = journey.at(0.0);
    double       overGlass = 0.0;
    for (const double t : evenSteps(dt, journey.lengthS(), dt))
    {
        const JourneyPose here = journey.at(t);
        const double      turn =
            2.0 *
            std::acos(std::clamp(std::abs(glm::dot(here.orientation, last.orientation)), 0.0, 1.0));
        EXPECT_LT(radiansToDegrees(turn) / dt, 32.0) << "turning too fast at " << t << " s";
        const Vec3d ground = here.eye;
        EXPECT_LT(std::hypot(ground.x, ground.y), geometry().radius()) << t;
        overGlass += geometry().distanceToWindow(ground.z, HabitatGeometry::angleOf(ground),
                                                 geometry().radius()) <= 0.0
                         ? dt
                         : 0.0;
        last = here;
    }
    EXPECT_GT(overGlass, 3.0);
}

}  // namespace
