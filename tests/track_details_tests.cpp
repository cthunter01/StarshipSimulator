#include "StarshipSimulator/core/procgen/track_details.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/train_mesh.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"

// What a railway shows to somebody crouching beside it: the stones, the sleepers and the bogies.
namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

/// Whether every index is good, every normal a unit and every triangle's winding agrees with them.
void expectSound(const CpuMesh& mesh)
{
    ASSERT_FALSE(mesh.indices.empty());
    ASSERT_EQ(mesh.indices.size() % 3, 0U);
    std::size_t against = 0;
    for (std::size_t k = 0; k < mesh.indices.size(); k += 3)
    {
        std::array<Vertex, 3> corner{};
        for (std::size_t c = 0; c < 3; ++c)
        {
            ASSERT_LT(mesh.indices.at(k + c), mesh.vertices.size());
            corner.at(c) = mesh.vertices.at(mesh.indices.at(k + c));
            ASSERT_NEAR(glm::length(Vec3f(corner.at(c).normal)), 1.0F, 1e-2F);
        }
        // In doubles, which hold it exactly: a triangle with no area faces neither way, whether or
        // not the processor multiplies and adds in one step (a Mac's does).
        const Vec3d across =
            glm::cross(Vec3d(corner.at(1).position) - Vec3d(corner.at(0).position),
                       Vec3d(corner.at(2).position) - Vec3d(corner.at(0).position));
        const Vec3d facing =
            Vec3d(corner.at(0).normal) + Vec3d(corner.at(1).normal) + Vec3d(corner.at(2).normal);
        against += glm::dot(across, facing) < 0.0 ? 1U : 0U;
    }
    EXPECT_EQ(against, 0U) << "of " << mesh.indices.size() / 3;
}

float lowest(const CpuMesh& mesh)
{
    return std::ranges::min_element(mesh.vertices, {}, [](const Vertex& v) { return v.position.y; })
        ->position.y;
}

TEST(TrackDetails, TheStonesReliefIsTheSameEveryTimeAndRepeatsWithoutASeam)
{
    const StoneRelief relief = makeStoneRelief(256);
    ASSERT_EQ(relief.size, 256U);
    ASSERT_EQ(relief.pixels.size(), std::size_t{256} * 256 * 4);
    EXPECT_EQ(relief.pixels, makeStoneRelief(256).pixels);

    // One edge follows from the other as any column of it does from the next.
    const auto height = [&](std::uint32_t x, std::uint32_t y) {
        return static_cast<int>(relief.pixels.at((((std::size_t{y} * relief.size) + x) * 4) + 2));
    };
    const auto step = [&](std::uint32_t from, std::uint32_t to) {
        double sum = 0.0;
        for (std::uint32_t y = 0; y < relief.size; ++y)
        {
            sum += std::abs(height(from, y) - height(to, y));
        }
        return sum / relief.size;
    };
    double inside = 0.0;
    for (std::uint32_t x = 0; x + 1 < relief.size; ++x)
    {
        inside = std::max(inside, step(x, x + 1));
    }
    EXPECT_LE(step(relief.size - 1, 0), inside);

    // It has gaps between the stones as well as stones.
    int low  = 255;
    int high = 0;
    for (std::size_t k = 2; k < relief.pixels.size(); k += 4)
    {
        low  = std::min(low, static_cast<int>(relief.pixels.at(k)));
        high = std::max(high, static_cast<int>(relief.pixels.at(k)));
    }
    EXPECT_LT(low, 60);
    EXPECT_GT(high, 220);
}

TEST(TrackDetails, LooseStonesKeepClearOfTheWheels)
{
    for (int variant = 0; variant < kStoneVariants; ++variant)
    {
        const CpuMesh crib     = buildCribStones(variant);
        const CpuMesh shoulder = buildShoulderStones(variant);
        expectSound(crib);
        expectSound(shoulder);
        for (const CpuMesh* mesh : {&crib, &shoulder})
        {
            for (const Vertex& v : mesh->vertices)
            {
                EXPECT_LT(v.position.y, -0.10F);
            }
        }
        for (const Vertex& v : crib.vertices)
        {
            // The rail's foot is 15 cm across.
            EXPECT_GT(std::abs(std::abs(static_cast<double>(v.position.x)) - (0.5 * kRailGaugeM)),
                      0.045);
        }
    }
    EXPECT_NE(buildCribStones(0).vertices.at(0).position,
              buildCribStones(1).vertices.at(0).position);
}

TEST(TrackDetails, SleepersAndFasteningsAreSoundAndLieUnderTheRails)
{
    expectSound(buildSleeper(true));
    expectSound(buildSleeper(false));
    expectSound(buildFastenings());
    expectSound(buildRailJoint());
    EXPECT_LT(buildSleeper(false).indices.size(), buildSleeper(true).indices.size());
    for (const Vertex& v : buildSleeper(true).vertices)
    {
        EXPECT_LE(v.position.y, static_cast<float>(kSleeperTopM) + 1e-4F);
    }
    // Neither would be struck by a wheel's flange.
    for (const CpuMesh& mesh : {buildFastenings(), buildRailJoint()})
    {
        for (const Vertex& v : mesh.vertices)
        {
            EXPECT_LT(v.position.y, -0.035F);
        }
    }
}

TEST(TrackDetails, BogiesStandOnTheRailsNearAndFar)
{
    const CpuMesh near = buildBogie(true);
    const CpuMesh far  = buildBogie(false);
    expectSound(near);
    expectSound(far);
    EXPECT_GT(near.indices.size(), 4 * far.indices.size());
    // Its flanges reach below the rail's head, and nothing reaches the sleepers.
    for (const CpuMesh* mesh : {&near, &far})
    {
        EXPECT_LT(lowest(*mesh), 0.02F);
        EXPECT_GT(lowest(*mesh), static_cast<float>(kSleeperTopM));
    }
    expectSound(buildDrivingCar());
    expectSound(buildCoach());
}

TEST(TrackDetails, ARailwaysSleepersAreEvenlySpacedAllTheWayRound)
{
    const Scenario scenario =
        loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" / "kalpana_one.toml")
            .value();
    const HabitatGeometry       geometry(scenario.habitat);
    const TerrainGrid           grid  = sampleTerrain(geometry, 3.0);
    const std::vector<TramLine> lines = planTramLines(geometry, grid);
    const auto                  drawn = std::ranges::find_if(lines, &TramLine::drawn);
    ASSERT_NE(drawn, lines.end());

    struct Laid
    {
        std::uint32_t number = 0;
        std::uint32_t lies   = 0;
        Vec3d         at{0.0};
    };
    std::vector<Laid> laid;
    for (const TrackChunk& chunk : buildTrackMeshes({*drawn}))
    {
        for (const TrackSpot& spot : chunk.sleepers)
        {
            laid.push_back(Laid{.number = spot.number,
                                .lies   = spot.lies,
                                .at     = chunk.origin + Vec3d(spot.position)});
        }
    }
    std::ranges::sort(laid, {}, &Laid::number);
    ASSERT_GT(static_cast<double>(laid.size()) * kSleeperStepM, 0.5 * drawn->lengthM);
    int joints = 0;
    for (std::size_t k = 0; k + 1 < laid.size(); ++k)
    {
        const Laid& here = laid.at(k);
        const Laid& next = laid.at(k + 1);
        ASSERT_NE(here.number, next.number) << "laid twice";
        joints += (here.lies & TrackSpot::kJoint) != 0 ? 1 : 0;
        if (next.number == here.number + 1)
        {
            ASSERT_NEAR(glm::distance(here.at, next.at), kSleeperStepM, 0.03) << here.number;
        }
    }
    EXPECT_NEAR(joints, static_cast<double>(laid.size()) / kRailSleepers, 6.0);
}

TEST(TrackDetails, KilometresAlongTheLineThereAreStillDigitsForAStone)
{
    // Everything that is laid out in whole steps along the track starts over with each repeat.
    EXPECT_NEAR(std::remainder(kTrackRepeatM, kStoneTileM), 0.0, 1e-9);
    EXPECT_EQ(kRepeatSleepers % kRailSleepers, 0);

    const Scenario scenario =
        loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" / "after_rain.toml")
            .value();
    const HabitatGeometry       geometry(scenario.habitat);
    const TerrainGrid           grid  = sampleTerrain(geometry, 6.0);
    const std::vector<TramLine> lines = planTramLines(geometry, grid);
    const auto                  drawn = std::ranges::find_if(lines, &TramLine::drawn);
    ASSERT_NE(drawn, lines.end());
    ASSERT_GT(drawn->lengthM, 10000.0);

    double farthest = 0.0;
    for (const TrackChunk& chunk : buildTrackMeshes({*drawn}))
    {
        if (chunk.sleepers.empty())
        {
            continue;
        }
        ASSERT_LT(chunk.repeats, 256U) << "the shader's share of an instance's tint";
        const double from = static_cast<double>(chunk.sleepers.front().number) * kSleeperStepM;
        const double to   = static_cast<double>(chunk.sleepers.back().number) * kSleeperStepM;
        for (const Vertex& vertex : chunk.mesh.vertices)
        {
            if (vertex.material != transit_material::kStones)
            {
                continue;
            }
            // Less than a tenth of a millimetre from one float to the next, and with the repeats
            // put back it is where the sleepers are.
            ASSERT_LT(std::nextafter(vertex.uv.x, 1.0e6F) - vertex.uv.x, 1.0e-4F);
            const double along = static_cast<double>(vertex.uv.x) + (chunk.repeats * kTrackRepeatM);
            ASSERT_GT(along, from - 8.0);
            ASSERT_LT(along, to + 8.0);
            farthest = std::max(farthest, along);
        }
    }
    EXPECT_NEAR(farthest, drawn->lengthM, 130.0);
}

TEST(TrackDetails, SleepersAreDrawnWhereverTheirTrackIs)
{
    // The close level of a stretch, the middle one that takes over from it, and its wires.
    constexpr double kRange = 6000.0;
    EXPECT_TRUE(trackShows(0.0, 260.0, 60.0, false, 300.0, kRange)) << "part of it is nearer";
    EXPECT_FALSE(trackShows(0.0, 260.0, 60.0, false, 330.0, kRange));
    EXPECT_FALSE(trackShows(260.0, 1300.0, 60.0, false, 250.0, kRange));
    EXPECT_TRUE(trackShows(260.0, 1300.0, 60.0, false, 300.0, kRange));
    EXPECT_FALSE(trackShows(260.0, 1300.0, 60.0, false, 1310.0, kRange));
    EXPECT_FALSE(trackShows(0.0, 420.0, 60.0, true, 430.0, kRange));
    EXPECT_FALSE(trackShows(0.0, 1.0e9, 60.0, false, 6100.0, kRange));
}

TEST(TrackDetails, ReachesAsFarAsTheLevelOfDetailSays)
{
    const TrackReach lighter  = trackReach(QualityLevel::LIGHTER);
    const TrackReach standard = trackReach(QualityLevel::STANDARD);
    const TrackReach high     = trackReach(QualityLevel::HIGH);
    EXPECT_EQ(standard.looseStonesM, 15.0);
    EXPECT_EQ(standard.fasteningsM, 24.0);
    EXPECT_EQ(standard.sleeperShapeM, 45.0);
    EXPECT_EQ(standard.trueBogiesM, 75.0);
    for (const auto reach : {&TrackReach::looseStonesM, &TrackReach::fasteningsM,
                             &TrackReach::sleeperShapeM, &TrackReach::trueBogiesM})
    {
        EXPECT_LT(lighter.*reach, standard.*reach);
        EXPECT_LT(standard.*reach, high.*reach);
        // Whole metres in eight bits, as the vertex shader is told how far things sink.
        EXPECT_EQ(high.*reach, std::floor(high.*reach));
        EXPECT_LT(high.*reach, 256.0);
    }
}

}  // namespace
