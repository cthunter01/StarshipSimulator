#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/benchmark_route.h"
#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/mirror_optics.h"
#include "StarshipSimulator/core/journey.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/town_plan.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"

// The four small habitats, composed as After Rain and Island Three are: lakes with shapes, towns on
// the slopes, a railway in a ring and a way across. Two of them have floors that curve up at the
// sides, where water, streets and rails still have to lie level.
namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

/// A preset's world, generated once for all the tests.
struct World
{
    Scenario              scenario;
    HabitatGeometry       geometry;
    TerrainGrid           grid;
    std::vector<TramLine> lines;
    Settlements           settlements;

    explicit World(const std::string& name)
      : scenario(loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" /
                              pathFromUtf8(name + ".toml"))
                     .value()),
        geometry(scenario.habitat),
        grid(sampleTerrain(geometry, 1.5)),
        lines(planTramLines(geometry, grid))
    {
        gradeForTrack(grid, lines);
        settlements =
            planSettlements(geometry, grid, [this](double z, double theta, double clearM) {
                return nearTrack(lines, z, theta, clearM);
            });
    }

    [[nodiscard]] const LandBand& bandOf(const Bookmark& mark) const
    {
        return geometry.band(mark.band.value_or(scenario.start.band));
    }
    [[nodiscard]] SurfaceSpot spotOf(const Bookmark& mark) const
    {
        return bandOf(mark).toSurface(Vec2d(mark.acrossM, mark.alongM));
    }
    [[nodiscard]] const Bookmark& mark(const std::string& name) const
    {
        return *std::ranges::find(scenario.bookmarks, name, &Bookmark::name);
    }
};

Vec2d from(const PlanStroke& stroke)
{
    return {stroke.x0, stroke.y0};
}

Vec2d to(const PlanStroke& stroke)
{
    return {stroke.x1, stroke.y1};
}

class DrawnWorld : public testing::TestWithParam<const char*>
{
protected:
    static const World& world()
    {
        static std::map<std::string, std::unique_ptr<World>> s_built;
        auto&                                                it = s_built[GetParam()];
        if (!it)
        {
            it = std::make_unique<World>(GetParam());
        }
        return *it;
    }
};

INSTANTIATE_TEST_SUITE_P(Presets, DrawnWorld,
                         testing::Values("kalpana_one", "island_one", "stanford_torus",
                                         "coriolis_playground"),
                         [](const auto& tested) { return std::string(tested.param); });

TEST_P(DrawnWorld, ItsLakesHoldWaterAndItsIslandsStandOutOfIt)
{
    const HabitatGeometry& geometry = world().geometry;
    ASSERT_GE(world().scenario.habitat.terrain.lakes.size(), 2U);
    for (const LakeSpec& lake : world().scenario.habitat.terrain.lakes)
    {
        const LandBand& band  = geometry.band(lake.band);
        const auto      depth = [&](const Vec2d& p) {
            const SurfaceSpot at = band.toSurface(Vec2d(lake.acrossM + p.x, lake.alongM + p.y));
            return kWaterLevelM -
                   (geometry.terrainHeight(at.z, at.theta) + geometry.floorRiseAt(at.z));
        };
        const auto onIsland = [&](const Vec2d& p) {
            return std::ranges::any_of(lake.islands, [&](const PlanStroke& stroke) {
                return planning::segmentDistance(p, from(stroke), to(stroke)) <
                       std::max(stroke.r0, stroke.r1) + 6.0;
            });
        };
        for (const PlanStroke& stroke : lake.water)
        {
            const Vec2d middle = 0.5 * (from(stroke) + to(stroke));
            if (!onIsland(middle))
            {
                EXPECT_GT(depth(middle), 0.3) << "at " << middle.x << ", " << middle.y;
            }
        }
        for (const PlanStroke& stroke : lake.islands)
        {
            EXPECT_LT(depth(0.5 * (from(stroke) + to(stroke))), -0.2);
        }
    }
}

TEST_P(DrawnWorld, ItsBookmarksStandOnOpenGround)
{
    const World& w = world();
    ASSERT_GE(w.scenario.bookmarks.size(), 5U);
    for (const Bookmark& mark : w.scenario.bookmarks)
    {
        EXPECT_FALSE(mark.caption.empty()) << mark.name;
        if (mark.aboveM > 0.0)
        {
            continue;
        }
        const SurfaceSpot at = w.spotOf(mark);
        // On dry land, or no more than paddling among the reeds.
        const double shore = w.geometry.landscape().shoreDistance(at.z, at.theta, 500.0);
        EXPECT_GT(shore, -2.0) << mark.name;
        EXPECT_GT(w.grid.groundHeight(at.z, at.theta), w.geometry.waterLevelAt(at.z) - 0.45)
            << mark.name;
        for (const Building& building : w.settlements.buildings)
        {
            const FloorPlane& plane = w.settlements.places.at(building.settlement).plane;
            if (glm::distance(plane.point(building.centre, 0.0),
                              w.geometry.surfacePoint(at.z, at.theta)) < 60.0)
            {
                EXPECT_GT(planning::boxDistance(plane.toPlan(at.z, at.theta), building.centre,
                                                building.halfSize, building.angle),
                          2.0)
                    << mark.name << " is in a house";
            }
        }
    }
}

TEST_P(DrawnWorld, ItsFirstTownIsBuilt)
{
    const TownSite& site = world().scenario.habitat.settlements.towns.at(0);
    const LandBand& band = world().geometry.band(site.band);
    EXPECT_TRUE(std::ranges::any_of(world().settlements.places, [&](const Settlement& place) {
        const Vec2d at = band.toPlan(place.plane.z0, place.plane.theta0);
        return place.kind == SettlementKind::TOWN && place.drawnWorld &&
               place.valley == site.band && place.buildingCount >= 8 &&
               std::hypot(at.x - site.acrossM, at.y - site.alongM) < 1.0;
    }));
}

/// Nothing is built where the file keeps the ground open for a view, but for what it put there.
TEST_P(DrawnWorld, NoBoathouseStandsInAViewKeptOpen)
{
    const World& w     = world();
    const auto&  towns = w.scenario.habitat.settlements.towns;
    for (const Building& building : w.settlements.buildings)
    {
        const Settlement& place = w.settlements.places[building.settlement];
        if (building.use != BuildingUse::BOATHOUSE || building.settlement < towns.size())
        {
            continue;
        }
        const LandBand&   band = w.geometry.band(place.valley);
        const SurfaceSpot spot = place.plane.surface(building.centre);
        const Vec2d       at   = band.toPlan(spot.z, spot.theta);
        for (const GladeSpec& glade : w.scenario.habitat.terrain.glades)
        {
            EXPECT_TRUE(glade.band != place.valley ||
                        std::hypot(at.x - glade.acrossM, band.alongGap(glade.alongM, at.y)) >
                            glade.radiusM - 2.0)
                << place.name << " has its boathouse at " << at.x << ", " << at.y;
        }
    }
}

TEST_P(DrawnWorld, ItsTownsAreLevelWhereTheFloorIsNot)
{
    for (const Settlement& place : world().settlements.places)
    {
        if (!place.drawnWorld)
        {
            continue;
        }
        // Everything one height above a town's own plan is equally far from the axis: a ball set
        // down on the square stays there.
        const auto radiusAt = [&](const Vec2d& p) {
            const Vec3d q = place.plane.point(p, 4.0);
            return std::hypot(q.x, q.y);
        };
        for (const Vec2d& p : {Vec2d(20.0, 0.0), Vec2d(-20.0, 5.0), Vec2d(0.0, 30.0)})
        {
            EXPECT_NEAR(radiusAt(p), radiusAt(Vec2d(0.0)), 1e-6) << place.name;
        }
        // And the plan and the floor agree about where things are.
        const SurfaceSpot at   = place.plane.surface(Vec2d(15.0, 12.0));
        const Vec2d       back = place.plane.toPlan(at.z, at.theta);
        EXPECT_NEAR(back.x, 15.0, 1e-6);
        EXPECT_NEAR(back.y, 12.0, 1e-6);
    }
}

TEST_P(DrawnWorld, ABenchmarkFindsTheWatersEdgeByTheShore)
{
    const World&           w        = world();
    const Bookmark&        shore    = w.mark("shore");
    const LandBand&        band     = w.bandOf(shore);
    const HabitatGeometry& geometry = w.geometry;
    const auto             builtOn  = [&](const SurfaceSpot& spot) {
        return nearTrack(w.lines, spot.z, spot.theta, 12.0);
    };
    const auto edge =
        watersEdgeNear(geometry, w.grid, band, Vec2d(shore.acrossM, shore.alongM), builtOn);
    ASSERT_TRUE(edge.has_value());
    EXPECT_LT(edge->awayM, 60.0);
    EXPECT_FALSE(builtOn(edge->spot));
    // Dry feet, and a couple of steps out along the way it looks, wet ones: the ground as drawn.
    const auto depth = [&](const Vec3d& p) {
        const double theta = HabitatGeometry::angleOf(p);
        return geometry.waterLevelAt(p.z) - w.grid.groundHeight(p.z, theta);
    };
    const Vec3d here = geometry.surfacePoint(edge->spot.z, edge->spot.theta);
    EXPECT_LT(depth(here), 0.0);
    EXPECT_GT(depth(here), -0.6) << "low, by the water";
    EXPECT_GT(depth(here + (edge->outward * 1.5)), 0.0);
    EXPECT_NEAR(glm::length(edge->outward), 1.0, 1e-9);
    EXPECT_NEAR(glm::dot(edge->outward, HabitatGeometry::localUp(here)), 0.0, 1e-9);
    // With everything built on there is no such place.
    EXPECT_FALSE(watersEdgeNear(geometry, w.grid, band, Vec2d(shore.acrossM, shore.alongM),
                                [](const SurfaceSpot&) { return true; })
                     .has_value());
}

TEST_P(DrawnWorld, ABenchmarkFindsATrainAsItPassesTheShore)
{
    const SurfaceSpot     shore = world().spotOf(world().mark("shore"));
    const Vec3d           eye   = world().geometry.surfacePoint(shore.z, shore.theta);
    std::vector<TramLine> lines = world().lines;
    addTramStops(lines, world().settlements);  // without a timetable nothing runs
    const auto pass = nextTrainPast(lines, eye, 4.0);
    ASSERT_TRUE(pass.has_value());
    EXPECT_GE(pass->atS, 4.0);
    const auto far = [&](double seconds) {
        const auto middle = middleOfTrain(lines, pass->line, pass->train, seconds);
        return middle ? glm::distance(*middle, eye) : 1e9;
    };
    EXPECT_NEAR(far(pass->atS), pass->nearestM, 1e-9);
    // Coming nearer before, and going away after.
    EXPECT_GE(far(pass->atS + 3.0), pass->nearestM);
    EXPECT_GT(far(pass->atS - 1.0), pass->nearestM);
}

TEST_P(DrawnWorld, ItsRailwaysAreRingsOverDryGroundWithoutSteepPlaces)
{
    int rings = 0;
    for (const TramLine& line : world().lines)
    {
        if (!line.drawn)
        {
            continue;
        }
        ++rings;
        EXPECT_FALSE(line.platforms.empty());
        ASSERT_GT(line.track.size(), 50U);
        EXPECT_LT(glm::distance(line.track.front().position, line.track.back().position), 0.01);
        for (std::size_t i = 1; i < line.track.size(); ++i)
        {
            const Vec3d& here = line.track[i].position;
            const Vec3d& last = line.track[i - 1].position;
            const double run  = glm::distance(here, last);
            ASSERT_LT(run, 30.0);
            // Up is toward the axis, whatever the floor beside the track does.
            const double climb = std::hypot(here.x, here.y) - std::hypot(last.x, last.y);
            EXPECT_LT(std::abs(climb), (0.05 * run) + 0.02) << "at " << i;
            EXPECT_LT(std::hypot(here.x, here.y), line.band.radiusM - kWaterLevelM - 0.5);
            EXPECT_LT(std::abs(line.track[i].plan.x), line.band.halfWidthM);
        }
    }
    EXPECT_EQ(rings, static_cast<int>(world().scenario.habitat.railways.size()));
    EXPECT_GE(rings, 1);
}

TEST_P(DrawnWorld, NothingGrowsThroughAPlatform)
{
    constexpr double kBedM     = GroundCover::kTrackBedM;
    constexpr double kFarM     = kPlatformEdgeM + kPlatformWidthM;
    int              platforms = 0;
    for (const TramLine& line : world().lines)
    {
        for (const RailPlatform& platform : line.platforms)
        {
            ++platforms;
            const auto edgeAt = [&](double alongM, double outM) {
                const Vec3d at =
                    railFrameAt(line, platform.alongM + alongM).at(platform.side * outM, 0.0);
                return trackbedDistance(world().lines, at.z, HabitatGeometry::angleOf(at), kBedM,
                                        6.0);
            };
            for (const double share : {-0.48, -0.2, 0.0, 0.31, 0.48})
            {
                const double alongM = share * platform.lengthM;
                EXPECT_LT(edgeAt(alongM, kPlatformEdgeM + 0.1), 0.0) << platform.name;
                // Nearly up to its back edge, though grass has roots under a track's stones.
                EXPECT_LT(edgeAt(alongM, kFarM - 0.25), -kRootsUnderBedM) << platform.name;
                EXPECT_NEAR(edgeAt(alongM, kFarM + 1.0), 0.83, 0.25) << platform.name;
                // Across the track there is no platform, only the edge of the stones.
                EXPECT_NEAR(edgeAt(alongM, -(kBedM + 1.0)), 1.0, 0.25) << platform.name;
            }
            EXPECT_GT(edgeAt((0.5 * platform.lengthM) + 2.0, kFarM), 1.0) << platform.name;
        }
    }
    EXPECT_GE(platforms, 2);
}

TEST_P(DrawnWorld, NoRockStandsUpUnderAPlatform)
{
    // Steep ground is drawn as rock, and its blocks would come up through the track's stones.
    const TerrainGrid& grid = world().grid;
    for (const TramLine& line : world().lines)
    {
        for (const RailPlatform& platform : line.platforms)
        {
            const auto groundAt = [&](double alongM, double outM) {
                const Vec3d at =
                    railFrameAt(line, platform.alongM + alongM).at(platform.side * outM, 0.0);
                // Up is toward the axis.
                return grid.groundHeight(at.z, HabitatGeometry::angleOf(at)) -
                       grid.floorRadius(at.z);
            };
            for (const double share : {-0.45, -0.2, 0.0, 0.2, 0.45})
            {
                const double alongM = share * platform.lengthM;
                for (const double outM : evenSteps(1.0, kPlatformEdgeM + kPlatformWidthM, 0.5))
                {
                    const double rise = groundAt(alongM, outM + 0.5) - groundAt(alongM, outM);
                    EXPECT_LT(std::abs(rise) / 0.5, 0.5)
                        << platform.name << ", " << outM << " m from the track";
                }
            }
        }
    }
}

TEST_P(DrawnWorld, NoBankDropsStraightIntoTheWater)
{
    // Where a river runs close under a line there is no room for a bank to lie at its own slope,
    // and nothing may be left standing upright instead: it is a crag, with a foot in the water.
    const TerrainGrid& grid = world().grid;
    for (const TramLine& line : world().lines)
    {
        for (const TrackPoint& point : line.track)
        {
            if (!line.drawn || point.carried)
            {
                continue;
            }
            const Vec2d cell =
                grid.cellAt(point.position.z, HabitatGeometry::angleOf(point.position));
            for (int side = -1; side <= 1; side += 2)
            {
                // Twelve metres straight out to either side, across the land and along it.
                for (int out = 2; out < 8; ++out)
                {
                    const double a = grid.heightAt(cell.x + (side * out), cell.y);
                    const double b = grid.heightAt(cell.x + (side * (out + 1)), cell.y);
                    const double c = grid.heightAt(cell.x, cell.y + (side * out));
                    const double d = grid.heightAt(cell.x, cell.y + (side * (out + 1)));
                    EXPECT_LT(std::abs(b - a) / grid.layout.cellArcM, 3.6) << point.alongM;
                    EXPECT_LT(std::abs(d - c) / grid.layout.cellU, 3.6) << point.alongM;
                }
            }
        }
    }
}

TEST_P(DrawnWorld, TheSunReachesTheGroundWhereItsVisitStarts)
{
    // At the first bookmark's hour some of the light falls on the place itself.
    const World&      w       = world();
    const SurfaceSpot at      = w.spotOf(w.scenario.bookmarks.front());
    double            most    = 0.0;
    const double      opening = degreesToRadians(w.scenario.habitat.mirrors.openingAngleDeg);
    for (const SunBeam& beam : sunBeams(w.geometry, opening))
    {
        const Vec3d ground = w.geometry.surfacePoint(at.z, at.theta);
        most               = std::max(
            most, beam.intensity * beamReach(w.geometry, ground, beam) *
                      glm::dot(HabitatGeometry::localUp(ground), towardSunFrom(beam, ground)));
    }
    EXPECT_GT(most, 0.25);
}

TEST_P(DrawnWorld, ItsCrossingStaysInTheOpenAndEndsLookingBack)
{
    const World& w = world();
    ASSERT_TRUE(w.scenario.journey.has_value());
    const auto end = [&](const char* name, const Vec2d& landmark) {
        const Bookmark&   mark  = w.mark(name);
        const LandBand&   band  = w.bandOf(mark);
        const SurfaceSpot at    = w.spotOf(mark);
        const SurfaceSpot there = band.toSurface(landmark);
        const Vec3d       foot  = w.geometry.surfacePoint(at.z, at.theta);
        return JourneyEnd{.eye      = foot + (HabitatGeometry::localUp(foot) * 1.7),
                          .forward  = band.alongDirection(at.theta),
                          .landmark = w.geometry.surfacePoint(there.z, there.theta)};
    };
    const auto                 torus = w.geometry.enclosure().torus();
    std::optional<JourneyTube> tube;
    if (torus)
    {
        tube =
            JourneyTube{.centreRadiusM = torus->centreRadiusM, .tubeRadiusM = torus->tubeRadiusM};
    }
    const Journey journey(end("shore", w.scenario.journey->fromLandmark),
                          end("other_shore", w.scenario.journey->toLandmark), JourneyPace{}, tube);
    EXPECT_LE(journey.lengthS(), 90.0);
    const double dt   = 1.0 / 60.0;
    JourneyPose  last = journey.at(0.0);
    for (const double t : evenSteps(dt, journey.lengthS(), dt))
    {
        const JourneyPose here = journey.at(t);
        const double      turn =
            2.0 *
            std::acos(std::clamp(std::abs(glm::dot(here.orientation, last.orientation)), 0.0, 1.0));
        ASSERT_LT(radiansToDegrees(turn) / dt, 38.0) << "turning too fast at " << t << " s";
        const double r = std::hypot(here.eye.x, here.eye.y);
        ASSERT_LT(r, w.geometry.radius()) << t;
        if (torus)
        {
            ASSERT_LT(std::hypot(r - torus->centreRadiusM, here.eye.z), torus->tubeRadiusM - 1.0)
                << "through the wall at " << t << " s";
            for (int spoke = 0; spoke < torus->spokes; ++spoke)
            {
                const double angle = torus->spokeAngle(spoke);
                const double off = (here.eye.y * std::cos(angle)) - (here.eye.x * std::sin(angle));
                const bool   side =
                    (here.eye.x * std::cos(angle)) + (here.eye.y * std::sin(angle)) > 0.0;
                ASSERT_TRUE(!side || std::hypot(off, here.eye.z) >
                                         w.scenario.habitat.torus.spokeRadiusM + 1.0)
                    << "into a spoke at " << t << " s";
            }
        }
        last = here;
    }
    // It ends looking at the lake it came from, and that is far away.
    const JourneyPose arrived = journey.at(journey.lengthS());
    const JourneyEnd  home    = end("shore", w.scenario.journey->fromLandmark);
    EXPECT_GT(glm::dot(arrived.orientation * Vec3d(0.0, 0.0, -1.0),
                       glm::normalize(home.landmark - arrived.eye)),
              std::cos(degreesToRadians(4.0)));
    EXPECT_GT(glm::distance(home.landmark, arrived.eye), 350.0);
}

TEST_P(DrawnWorld, WhatIsDrawnSurvivesSavingAndLoading)
{
    const auto copy = parseScenario(serializeScenario(world().scenario));
    ASSERT_TRUE(copy.has_value()) << copy.error().describe();
    EXPECT_EQ(serializeScenario(*copy), serializeScenario(world().scenario));
    ASSERT_FALSE(copy->habitat.railways.empty());
    EXPECT_EQ(copy->habitat.railways[0].tightestCurveM,
              world().scenario.habitat.railways[0].tightestCurveM);
}

}  // namespace
