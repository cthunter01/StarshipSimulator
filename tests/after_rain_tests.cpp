#include <algorithm>
#include <cmath>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/app_options.h"
#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/day_schedule.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/mirror_optics.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"

// After Rain: two lakes drawn by hand on opposite sides of a cylinder, so that each can be seen,
// and recognised, from the shore of the other.
namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

Scenario afterRain()
{
    const auto scenario =
        loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" / "after_rain.toml");
    EXPECT_TRUE(scenario.has_value()) << scenario.error().describe();
    return scenario ? *scenario : Scenario{};
}

const HabitatGeometry& geometry()
{
    static const HabitatGeometry kGeometry{afterRain().habitat};
    return kGeometry;
}

/// The ground's height at a place on the plan (metres above the floor datum).
double heightAt(double acrossM, double alongM)
{
    const SurfaceSpot spot = geometry().band(0).toSurface(Vec2d(acrossM, alongM));
    return geometry().terrainHeight(spot.z, spot.theta);
}

TEST(AfterRain, TheTwoLakesLieOnOppositeSides)
{
    const auto& lakes = geometry().landscape().lakes();
    ASSERT_EQ(lakes.size(), 2U);
    const double apart = std::abs(std::remainder(lakes[0].theta - lakes[1].theta, 2.0 * kPi));
    EXPECT_NEAR(apart, kPi, 0.01);
    for (const Lake& lake : lakes)
    {
        EXPECT_TRUE(lake.drawn.has_value());
    }
}

TEST(AfterRain, TheForksIslandHasThreeArmsStandingInDeepWater)
{
    const LakeSpec fork = afterRain().habitat.terrain.lakes.at(1);
    const auto at = [&](double x, double y) { return heightAt(fork.acrossM + x, fork.alongM + y); };
    // The stem and both arms are land ...
    EXPECT_GT(at(0.0, -150.0), kWaterLevelM);
    EXPECT_GT(at(-110.0, 140.0), kWaterLevelM);
    EXPECT_GT(at(115.0, 120.0), kWaterLevelM);
    // ... and there is water between the arms and all round.
    EXPECT_LT(at(0.0, 200.0), kWaterLevelM);
    EXPECT_LT(at(-140.0, -60.0), kWaterLevelM);
    EXPECT_LT(at(160.0, -60.0), kWaterLevelM);
}

TEST(AfterRain, TheHourglassIsDeepInItsBasinsAndNarrowBetweenThem)
{
    const TerrainSpec& terrain = geometry().spec().terrain;
    const LakeSpec     lake    = terrain.lakes.at(0);
    const auto         width   = [&](double y) {
        int wet = 0;
        for (const double x : evenSteps(-400.0, 402.0, 4.0))
        {
            wet += heightAt(lake.acrossM + x, lake.alongM + y) < kWaterLevelM ? 4 : 0;
        }
        return wet;
    };
    EXPECT_GT(width(-170.0), 2 * width(10.0));
    EXPECT_GT(width(230.0), width(10.0) + 40);
    EXPECT_LT(heightAt(lake.acrossM, lake.alongM - 170.0),
              kWaterLevelM - (0.9 * terrain.lakeDepthM));
}

TEST(AfterRain, TheVisitStartsOnDryLandByTheWater)
{
    const Scenario    scenario = afterRain();
    const SurfaceSpot spot =
        geometry().band(0).toSurface(Vec2d(scenario.start.acrossM, scenario.start.alongM));
    const double shore = geometry().landscape().shoreDistance(spot.z, spot.theta, 500.0);
    EXPECT_GT(shore, 1.0);
    EXPECT_LT(shore, 40.0);
}

TEST(AfterRain, TheLandStaysWithinTheHeightsTheTerrainModelCanHold)
{
    double highest = 0.0;
    for (const double along : evenSteps(-6200.0, 6200.0, 97.0))
    {
        for (const double across : evenSteps(-2380.0, 2380.0, 61.0))
        {
            const double h = heightAt(across, along);
            EXPECT_GE(h, kWaterLevelM - geometry().landscape().deepestM() - 1e-6);
            highest = std::max(highest, h);
        }
    }
    EXPECT_LE(highest, geometry().highestGroundM());
    EXPECT_GT(highest, 120.0);  // there are mountains along the ends
}

TEST(AfterRain, OneSunLightsItSoShadowsFallOneWay)
{
    ASSERT_EQ(geometry().spec().mirrors.farEndShare, 0.0);
    double                     brightest = 0.0;
    double                     total     = 0.0;
    const std::vector<SunBeam> beams     = sunBeams(geometry(), degreesToRadians(45.0));
    for (const SunBeam& beam : beams)
    {
        brightest = std::max(brightest, beam.intensity);
        total += beam.intensity;
    }
    EXPECT_GT(brightest, 0.5);
    EXPECT_NEAR(total, brightest, 1e-9);
}

TEST(AfterRain, ItsLandmarksSurviveSavingAndLoading)
{
    const Scenario original = afterRain();
    const auto     copy     = parseScenario(serializeScenario(original));
    ASSERT_TRUE(copy.has_value()) << copy.error().describe();
    EXPECT_EQ(serializeScenario(*copy), serializeScenario(original));
    const TerrainSpec& terrain = copy->habitat.terrain;
    ASSERT_EQ(terrain.lakes.size(), 2U);
    EXPECT_EQ(terrain.lakes[1].islands.size(), 3U);
    EXPECT_EQ(terrain.lakes[0].water.at(1).y1, original.habitat.terrain.lakes[0].water.at(1).y1);
    EXPECT_EQ(terrain.hills.size(), original.habitat.terrain.hills.size());
    EXPECT_EQ(copy->habitat.settlements.towns.size(), 1U);
    ASSERT_EQ(copy->habitat.railways.size(), 1U);
    EXPECT_EQ(copy->habitat.railways[0].route.size(), original.habitat.railways.at(0).route.size());
    EXPECT_EQ(copy->habitat.railways[0].carsPerTrain, original.habitat.railways[0].carsPerTrain);
}

TEST(AfterRain, ItsBookmarksStandOnDryLandInsideTheHabitat)
{
    const Scenario scenario = afterRain();
    ASSERT_GE(scenario.bookmarks.size(), 5U);
    for (const Bookmark& mark : scenario.bookmarks)
    {
        const SurfaceSpot spot = geometry().band(0).toSurface(Vec2d(mark.acrossM, mark.alongM));
        EXPECT_GT(spot.z, geometry().floorZMin()) << mark.name;
        EXPECT_LT(spot.z, geometry().floorZMax()) << mark.name;
        EXPECT_FALSE(mark.caption.empty()) << mark.name;
        EXPECT_TRUE(mark.weather.empty() || weatherNamed(mark.weather).has_value()) << mark.name;
        if (mark.aboveM == 0.0)
        {
            EXPECT_GT(geometry().landscape().shoreDistance(spot.z, spot.theta), 0.5) << mark.name;
        }
    }
    const auto copy = parseScenario(serializeScenario(scenario));
    ASSERT_TRUE(copy.has_value()) << copy.error().describe();
    ASSERT_EQ(copy->bookmarks.size(), scenario.bookmarks.size());
    EXPECT_EQ(copy->bookmarks.back().localHour, scenario.bookmarks.back().localHour);
    EXPECT_FALSE(parseScenario("[[bookmarks]]\nname = \"up\"\npitch_deg = 120\n").has_value());
}

TEST(AfterRain, MistakesInADrawnLakeAreReportedWithTheirLine)
{
    const auto shortRow = parseScenario(
        "[habitat]\ntype = \"kalpana_cylinder\"\n[[habitat.terrain.lakes]]\nwater = [[0, 0, "
        "10]]\n");
    ASSERT_FALSE(shortRow.has_value());
    EXPECT_EQ(shortRow.error().line, 4);

    HabitatSpec broken = afterRain().habitat;
    broken.terrain.lakes[0].water.clear();
    broken.railways.at(0).carsPerTrain = 40;
    EXPECT_GE(validate(broken).size(), 2U);
}

TEST(AfterRain, TheGlassGlowsOnAfterSunsetAndThenGoesDark)
{
    EXPECT_DOUBLE_EQ(afterglow(degreesToRadians(45.0)), 0.0);  // by day the sun does the work
    EXPECT_NEAR(afterglow(degreesToRadians(90.0)), 1.0, 1e-6);
    EXPECT_DOUBLE_EQ(afterglow(degreesToRadians(105.0)), 0.0);

    // The blue hour's bookmark falls inside it, with the sun already gone.
    const Scenario scenario = afterRain();
    const auto     blue     = std::ranges::find(scenario.bookmarks, "blue_hour", &Bookmark::name);
    ASSERT_NE(blue, scenario.bookmarks.end());
    ASSERT_TRUE(blue->localHour.has_value());
    const double angle = degreesToRadians(scheduledMirrorAngleDeg(scenario.day, *blue->localHour));
    EXPECT_DOUBLE_EQ(daylightFactor(angle), 0.0);
    EXPECT_GT(afterglow(angle), 0.5);
}

TEST(AfterRain, ItsJourneyAndGlassSurviveBeingWrittenOutAndReadBack)
{
    const Scenario scenario = afterRain();
    ASSERT_TRUE(scenario.journey.has_value());
    const auto again = parseScenario(serializeScenario(scenario));
    ASSERT_TRUE(again.has_value()) << again.error().describe();
    ASSERT_TRUE(again->journey.has_value());
    EXPECT_EQ(again->journey->from, scenario.journey->from);
    EXPECT_EQ(again->journey->to, scenario.journey->to);
    EXPECT_EQ(again->journey->toLandmark, scenario.journey->toLandmark);
    EXPECT_DOUBLE_EQ(again->habitat.mirrors.skyGlass, scenario.habitat.mirrors.skyGlass);
    EXPECT_DOUBLE_EQ(again->habitat.atmosphere.aerosolPerKm,
                     scenario.habitat.atmosphere.aerosolPerKm);
}

}  // namespace
