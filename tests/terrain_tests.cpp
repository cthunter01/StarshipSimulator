#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/tree_species.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/TerrainLod.h"
#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/tree_models.h"
#include "StarshipSimulator/core/procgen/trees.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"

namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

const HabitatGeometry& islandThree()
{
    static const HabitatGeometry kGeometry{HabitatSpec{}};
    return kGeometry;
}

HabitatSpec playgroundSpec()
{
    HabitatSpec spec;
    spec.radiusM                      = 250.0;
    spec.lengthM                      = 800.0;
    spec.windowFraction               = 0.4;
    spec.partner.enabled              = false;
    spec.terrain.hillHeightM          = 3.0;
    spec.terrain.mountainHeightM      = 6.0;
    spec.terrain.featureSizeM         = 60.0;
    spec.terrain.riverWidthM          = 0.0;
    spec.terrain.lakesPerValley       = 1;
    spec.terrain.lakeRadiusM          = 20.0;
    spec.sunwardEndcap                = makeEndcap(EndcapShape::HEMISPHERE);
    spec.antisunwardEndcap.hubRadiusM = 10.0;
    return spec;
}

// ---- Water and woods --------------------------------------------------------------------------

TEST(Landscape, RiversRunDownTheMiddleOfEachValley)
{
    const HabitatGeometry& geometry  = islandThree();
    const Landscape&       landscape = geometry.landscape();
    ASSERT_TRUE(landscape.hasRivers());
    const double landHalfWidth = geometry.landHalfAngle() * geometry.radius();
    for (int valley = 0; valley < geometry.stripCount(); ++valley)
    {
        const auto steps =
            static_cast<int>((geometry.floorZMax() - geometry.floorZMin() - 2000.0) / 250.0);
        for (int step = 0; step < steps; ++step)
        {
            const double z     = geometry.floorZMin() + 1000.0 + (250.0 * step);
            const double theta = landscape.riverAngle(valley, z);
            // Well clear of the windows, with room for the floodplain.
            const double offCentre =
                HabitatGeometry::angularDistance(theta, geometry.landCenter(valley)) *
                geometry.radius();
            EXPECT_LT(offCentre, landHalfWidth - 800.0) << z;
            // In the water, at wading depth, and the land rises away from it.
            EXPECT_LT(landscape.shoreDistance(z, theta), 0.0);
            EXPECT_LT(landscape.riverBankDistance(z, theta), 0.0);
            EXPECT_NEAR(geometry.waterDepth(z, theta), kWaterDepthM, 0.05) << z;
            const bool   inLake = std::ranges::any_of(landscape.lakes(), [&](const Lake& lake) {
                return lake.valley == valley && std::abs(z - lake.z) < lake.halfLengthM + 100.0;
            });
            const double aside  = theta + (60.0 / geometry.radius());
            EXPECT_TRUE(inLake || geometry.terrainHeight(z, aside) > kWaterLevelM) << z;
            EXPECT_EQ(geometry.regionAt(z, theta).kind, RegionKind::LAND);
        }
    }
}

TEST(Landscape, LakesFitInTheirValleys)
{
    const HabitatGeometry& geometry = islandThree();
    const auto&            lakes    = geometry.landscape().lakes();
    EXPECT_EQ(lakes.size(), 6U);  // two per valley
    for (const Lake& lake : lakes)
    {
        EXPECT_GT(lake.halfWidthM, 100.0);
        EXPECT_GT(lake.halfLengthM, lake.halfWidthM);
        EXPECT_GT(lake.z - lake.halfLengthM, geometry.floorZMin());
        EXPECT_LT(lake.z + lake.halfLengthM, geometry.floorZMax());
        EXPECT_GT(geometry.waterDepth(lake.z, lake.theta), 1.0);
        // The shore is the waterline, rising to dry land.
        const double across = (lake.halfWidthM * 1.5) / geometry.radius();
        EXPECT_EQ(geometry.waterDepth(lake.z, lake.theta + across), 0.0);
    }
}

TEST(Landscape, SmallHabitatsGetAPondAndNoRiver)
{
    const HabitatGeometry geometry(playgroundSpec());
    EXPECT_FALSE(geometry.landscape().hasRivers());
    EXPECT_EQ(geometry.landscape().lakes().size(), 3U);
    EXPECT_EQ(geometry.landscape().riverBankDistance(0.0, 0.0, 500.0), 500.0);
}

TEST(Landscape, WoodsCoverAboutTheRequestedShareOfTheFloor)
{
    const HabitatGeometry& geometry = islandThree();
    SplitMix64             random(42);
    int                    wooded = 0;
    int                    land   = 0;
    for (int i = 0; i < 4000; ++i)
    {
        const double z     = random.uniform(geometry.floorZMin(), geometry.floorZMax());
        const double theta = random.uniform(0.0, 2.0 * kPi);
        if (geometry.regionAt(z, theta).kind != RegionKind::LAND)
        {
            continue;
        }
        ++land;
        wooded += geometry.forestDensity(z, theta) > 0.5 ? 1 : 0;
        // Never in the water or on the walkways by the windows.
        if (geometry.waterDepth(z, theta) > 0.0)
        {
            EXPECT_EQ(geometry.forestDensity(z, theta), 0.0);
        }
    }
    // Somewhat less than the woodland share: water, meadows and walkways take some of it.
    const double share = static_cast<double>(wooded) / land;
    EXPECT_GT(share, 0.2);
    EXPECT_LT(share, 0.4);
    EXPECT_EQ(geometry.forestDensity(0.0, geometry.windowCenter(0)), 0.0);
}

TEST(Landscape, ShapeNearWaterIsContinuous)
{
    double previous = Landscape::shapeNearWater(10.0, -50.0);
    for (int step = 0; step < 1400; ++step)
    {
        const double shore = -50.0 + (0.25 * step);
        const double h     = Landscape::shapeNearWater(10.0, shore);
        EXPECT_LT(std::abs(h - previous), 0.2) << shore;
        previous = h;
    }
    EXPECT_DOUBLE_EQ(Landscape::shapeNearWater(10.0, 500.0), 10.0);
    EXPECT_NEAR(Landscape::shapeNearWater(10.0, 0.0), kWaterLevelM, 1e-12);
}

// ---- The grid -----------------------------------------------------------------------------------

TEST(TerrainGrid, LayoutTilesWithWholeQuadtreeRoots)
{
    const TerrainGridLayout layout = makeTerrainLayout(islandThree(), 4.0);
    EXPECT_EQ(layout.columns % layout.rootCells(), 0U);
    EXPECT_EQ(layout.cells % layout.rootCells(), 0U);
    EXPECT_GE(layout.columns / layout.rootCells(), 3U);
    EXPECT_NEAR(layout.cellArcM, 4.0, 1.0);
    EXPECT_NEAR(layout.cellU, 4.0, 1.0);
    EXPECT_NEAR(layout.profileLength(), islandThree().profile().length(), 1e-6);
    EXPECT_NEAR(layout.theta(layout.columns), 2.0 * kPi, 1e-12);
}

TEST(TerrainGrid, HeightsMatchTheTerrainModel)
{
    const HabitatGeometry geometry(playgroundSpec());
    const TerrainGrid     grid = sampleTerrain(geometry, 1.0);
    ASSERT_EQ(grid.heights.size(),
              static_cast<std::size_t>(grid.layout.rows()) * grid.layout.columns);
    ASSERT_EQ(grid.profile.size(), grid.layout.rows());
    SplitMix64 random(7);
    for (int i = 0; i < 200; ++i)
    {
        const auto   column = static_cast<std::uint32_t>(random.next() % grid.layout.columns);
        const auto   row    = static_cast<std::uint32_t>(random.next() % grid.layout.rows());
        const auto   z      = static_cast<double>(grid.profile[row].x);
        const double h      = geometry.terrainHeight(z, grid.layout.theta(column));
        // Hills are sampled at every other grid point and interpolated in between.
        const bool exact = column % 2 == 0 && row % 2 == 0;
        EXPECT_NEAR(grid.height(column, row), h, exact ? 0.01 : 0.2);
    }
    // The profile table follows the meridian profile.
    const Vec2d start = geometry.profile().pointAt(0.0);
    EXPECT_NEAR(grid.profile.front().x, start.x, 1e-3);
    EXPECT_NEAR(grid.profile.front().y, start.y, 1e-3);
    EXPECT_NEAR(grid.arcByZ.front(), 0.0F, 1e-3F);
    EXPECT_NEAR(grid.arcByZ.back(), static_cast<float>(geometry.profile().length()), 0.1F);
}

TEST(TerrainGrid, SamplingDoesNotDependOnTheThreadCount)
{
    const HabitatGeometry geometry(playgroundSpec());
    const TerrainGrid     one  = sampleTerrain(geometry, 2.0, 1);
    const TerrainGrid     many = sampleTerrain(geometry, 2.0, 5);
    EXPECT_EQ(one.heights, many.heights);
    EXPECT_EQ(one.cover, many.cover);
}

// ---- Level of detail ----------------------------------------------------------------------------

const TerrainGrid& coarseIslandThreeGrid()
{
    static const TerrainGrid kGrid = sampleTerrain(islandThree(), 16.0);  // coarse, for speed
    return kGrid;
}

struct Selection
{
    std::vector<TerrainPatch> patches;
    TerrainGridLayout         layout;
    Vec3d                     eye{0.0};
};

Selection selectFromValley(double pitchDeg)
{
    const TerrainGrid&      grid = coarseIslandThreeGrid();
    static const TerrainLod kLod(grid, islandThree(), 200.0);
    const HabitatGeometry&  geometry = islandThree();
    Camera                  camera;
    camera.position =
        geometry.surfacePoint(-2000.0, geometry.landCenter(1)) +
        (HabitatGeometry::localUp(geometry.surfacePoint(-2000.0, geometry.landCenter(1))) * 1.7);
    LookRig look(HabitatGeometry::localUp(camera.position), Vec3d(0.0, 0.0, 1.0));
    look.setAngles(0.0, degreesToRadians(pitchDeg));
    camera.orientation = look.orientation();
    const Frustum frustum(cameraRelativeViewProjection(camera, 16.0 / 9.0));
    return {.patches = kLod.select(camera.position, frustum),
            .layout  = grid.layout,
            .eye     = camera.position};
}

TEST(TerrainLod, PatchesNeverOverlap)
{
    for (const double pitch : {0.0, 60.0})
    {
        const Selection selection = selectFromValley(pitch);
        ASSERT_FALSE(selection.patches.empty());
        const auto& patches = selection.patches;
        for (std::size_t i = 0; i < patches.size(); ++i)
        {
            const std::uint32_t sizeI = selection.layout.nodeCells(patches[i].level);
            for (std::size_t j = i + 1; j < patches.size(); ++j)
            {
                const std::uint32_t sizeJ  = selection.layout.nodeCells(patches[j].level);
                const bool          apartX = patches[i].column + sizeI <= patches[j].column ||
                                             patches[j].column + sizeJ <= patches[i].column;
                const bool          apartY = patches[i].row + sizeI <= patches[j].row ||
                                             patches[j].row + sizeJ <= patches[i].row;
                EXPECT_TRUE(apartX || apartY) << i << " overlaps " << j;
            }
        }
    }
}

TEST(TerrainLod, FinestNearTheCameraCoarserFarAway)
{
    const Selection selection = selectFromValley(-10.0);
    const auto&     layout    = selection.layout;
    const double    eyeTheta  = HabitatGeometry::angleOf(selection.eye);
    const double    eyeRow    = islandThree().profile().arcAt(selection.eye.z) / layout.cellU;
    const double    eyeColumn = eyeTheta / (2.0 * kPi) * layout.columns;
    std::uint32_t   coarsest  = 0;
    bool            underEye  = false;
    for (const TerrainPatch& patch : selection.patches)
    {
        const double size = layout.nodeCells(patch.level);
        if (eyeColumn >= patch.column && eyeColumn < patch.column + size && eyeRow >= patch.row &&
            eyeRow < patch.row + size)
        {
            underEye = true;
            EXPECT_EQ(patch.level, 0U);
        }
        coarsest = std::max(coarsest, patch.level);
    }
    EXPECT_TRUE(underEye);
    EXPECT_GE(coarsest, 3U);
    EXPECT_LT(selection.patches.size(), 3000U);
}

TEST(TerrainLod, MorphBandsGrowWithDistance)
{
    const TerrainGrid& grid = coarseIslandThreeGrid();
    const TerrainLod   lod(grid, islandThree(), 200.0);
    const auto&        morphs = lod.morphs();
    ASSERT_EQ(morphs.size(), grid.layout.rootLevel + 1);
    for (std::size_t level = 1; level + 1 < morphs.size(); ++level)
    {
        EXPECT_LT(morphs[level].start, morphs[level].end);
        EXPECT_NEAR(morphs[level].end, 2.0 * morphs[level - 1].end, 1e-9);
        EXPECT_GT(morphs[level].start, morphs[level - 1].end);
    }
}

TEST(TerrainLod, RockCloseByIsDrawnFinerAndCoversItsLeafExactly)
{
    // A flat floor with one crag in it: only the ground round the crag is drawn finer than the
    // grid, and its patches still cover the land without gaps or overlaps.
    HabitatSpec spec;
    spec.radiusM = 400.0;
    spec.lengthM = 3000.0;
    const HabitatGeometry geometry(spec);
    TerrainGrid           grid = sampleTerrain(geometry, 2.0);
    const std::uint32_t   crag = (grid.layout.columns / 2) + 40;
    for (std::uint32_t row = 0; row < grid.layout.rows(); ++row)
    {
        for (std::uint32_t column = 0; column < grid.layout.columns; ++column)
        {
            const bool up = row / 8 == 60 && column >= crag && column < crag + 6;
            grid.setHeight(column, row, up ? 9.0 : 1.0);
        }
    }
    const TerrainLod lod(grid, geometry, 200.0);
    const double     theta = grid.layout.theta(crag);
    Camera           camera;
    camera.position = Vec3d((spec.radiusM - 5.0) * std::cos(theta),
                            (spec.radiusM - 5.0) * std::sin(theta), grid.profile[486].x);
    LookRig look(HabitatGeometry::localUp(camera.position), Vec3d(0.0, 0.0, 1.0));
    look.setAngles(0.0, degreesToRadians(-40.0));
    camera.orientation = look.orientation();
    const auto patches =
        lod.select(camera.position, Frustum(cameraRelativeViewProjection(camera, 1.6)));

    std::vector<int> covered(static_cast<std::size_t>(grid.layout.columns) * grid.layout.rows(), 0);
    std::uint32_t    finest = 0;
    for (const TerrainPatch& patch : patches)
    {
        finest = std::max(finest, patch.finer);
        EXPECT_TRUE(patch.finer == 0 || (patch.level == 0 && patch.fineRangeM > 0.0));
        const std::uint32_t cells = grid.layout.nodeCells(patch.level) >> patch.finer;
        for (std::uint32_t r = patch.row; r < patch.row + cells; ++r)
        {
            for (std::uint32_t c = patch.column; c < patch.column + cells; ++c)
            {
                ++covered.at((static_cast<std::size_t>(r) * grid.layout.columns) + c);
            }
        }
    }
    EXPECT_EQ(finest, 3U);
    EXPECT_EQ(*std::ranges::max_element(covered), 1);
    // The leaf that holds the crag's foot is whole.
    EXPECT_EQ(covered.at((std::size_t{486} * grid.layout.columns) + crag), 1);
    EXPECT_LT(lod.fineRange(3), lod.fineRange(2));
    EXPECT_LT(lod.fineRange(1), lod.morphs().front().start + 1e-9);
}

// ---- Trees
// ----------------------------------------------------------------------------------------

TEST(Trees, FewerStandForAllOfThemFarOff)
{
    constexpr double kAllToM = 3200.0;
    // Ranks are spread evenly over a wood, whatever grows in it.
    std::vector<int> tenths(10, 0);
    constexpr int    kTrees = 20000;
    SplitMix64       random(7);
    for (int i = 0; i < kTrees; ++i)
    {
        const std::uint32_t packed =
            packTree(12.0, 2.0 * kPi * random.uniform(), TreeSpecies::BROADLEAF, random.uniform());
        const float rank = treeRank(packed);
        ASSERT_GT(rank, 0.0F);
        ASSERT_LT(rank, 1.0F);
        ++tenths.at(static_cast<std::size_t>(rank * 10.0F));
    }
    for (const int count : tenths)
    {
        EXPECT_NEAR(count, 0.1 * kTrees, 0.02 * kTrees);
    }
    // Every tree as far as they are told apart, then steadily fewer, but never none.
    EXPECT_GE(treesKept(kAllToM, kAllToM), 1.2);
    double seen = 100.0;
    while (seen < 60000.0)
    {
        EXPECT_GE(treesKept(seen, kAllToM), treesKept(seen * 1.3, kAllToM));
        seen *= 1.3;
    }
    EXPECT_NEAR(treesKept(2.0 * kAllToM, kAllToM), 1.25 / 4.0, 1e-9);
    EXPECT_GT(treesKept(1e6, kAllToM), 0.0);
}

TEST(Trees, ModelsStandOneUnitTallAndThinOutWithDistance)
{
    for (std::size_t s = 0; s < kTreeSpeciesCount; ++s)
    {
        for (std::size_t variant = 0; variant < kTreeVariants; ++variant)
        {
            const TreeModel model = growTree(static_cast<TreeSpecies>(s), variant);
            ASSERT_FALSE(model.wood.empty());
            ASSERT_GT(model.cardCount(), 20U);
            EXPECT_EQ(model.wood.size() % 3, 0U);
            EXPECT_EQ(model.leaves.size() % 6, 0U);
            EXPECT_LE(model.stem, model.wood.size());
            float top = 0.0F;
            for (const TreeVertex& v : model.vertices)
            {
                ASSERT_TRUE(std::isfinite(v.position.x + v.position.y + v.position.z));
                // A zero normal would light up as NaN.
                EXPECT_GT(std::abs(v.normal[0]) + std::abs(v.normal[1]) + std::abs(v.normal[2]),
                          60);
                top = std::max(top, v.position.y);
            }
            EXPECT_GT(top, 0.8F);
            EXPECT_LT(top, 1.25F);
            for (const std::uint32_t index : model.wood)
            {
                ASSERT_LT(index, model.vertices.size());
                EXPECT_EQ(model.vertices[index].normal[3], 0);
            }
            for (const std::uint32_t index : model.leaves)
            {
                ASSERT_LT(index, model.vertices.size());
                EXPECT_NE(model.vertices[index].normal[3], 0);
            }
        }
    }
    EXPECT_NEAR(treeCardShare(0.0), 1.0, 1e-9);
    for (const double distance : evenSteps(0.0, 2000.0, 10.0))
    {
        EXPECT_GE(treeCardShare(distance), treeCardShare(distance + 10.0));
        EXPECT_GE(treeWoodShare(distance), treeWoodShare(distance + 10.0));
    }
}

TEST(Trees, PackingKeepsHeightAndSpecies)
{
    const std::uint32_t packed = packTree(18.3, 0.5, TreeSpecies::POPLAR, 1.0);
    EXPECT_EQ(packed & 0xFFFU, 183U);
    EXPECT_EQ((packed >> 20U) & 0xFU, static_cast<std::uint32_t>(TreeSpecies::POPLAR));
    EXPECT_EQ(packed >> 24U, 255U);
}

TEST(Trees, WoodsRiverbanksAndLoneTrees)
{
    const HabitatGeometry& geometry = islandThree();
    const TerrainGrid&     grid     = coarseIslandThreeGrid();
    const TreeLayer        layer =
        plantTrees(geometry, grid,
                   TreeSettings{.spacingM = 20.0, .threads = 0, .clearings = {}, .keepOff = {}});
    ASSERT_FALSE(layer.tiles.empty());
    std::array<std::size_t, kTreeSpeciesCount> bySpecies{};
    for (const TreeTile& tile : layer.tiles)
    {
        std::uint32_t index = tile.first;
        for (std::size_t s = 0; s < kTreeSpeciesCount; ++s)
        {
            bySpecies.at(s) += tile.counts.at(s);
            for (std::uint32_t k = 0; k < tile.counts.at(s); ++k, ++index)
            {
                const TreeInstance& tree  = layer.instances[index];
                const Vec3d         world = tile.origin + Vec3d(tree.position);
                const double        theta = HabitatGeometry::angleOf(world);
                // On dry land, never on the window glass, inside the tile's bounds.
                EXPECT_NE(geometry.regionAt(world.z, theta).kind, RegionKind::WINDOW);
                EXPECT_LT(geometry.waterDepth(world.z, theta), 0.3);
                EXPECT_TRUE(glm::all(glm::greaterThanEqual(tree.position, tile.boundsMin)));
                EXPECT_TRUE(glm::all(glm::lessThanEqual(tree.position, tile.boundsMax)));
                EXPECT_EQ((tree.packed >> 20U) & 0xFU, s);
            }
        }
    }
    // Hundreds of thousands at full density; here a sparse sample of every kind.
    EXPECT_GT(bySpecies[0], 1000U);
    EXPECT_GT(bySpecies[1], 1000U);
    EXPECT_GT(bySpecies[2], 20U);
}

TEST(Trees, PlantingDoesNotDependOnTheThreadCount)
{
    const HabitatGeometry geometry(playgroundSpec());
    const TerrainGrid     grid = sampleTerrain(geometry, 2.0);
    const TreeLayer       one =
        plantTrees(geometry, grid,
                   TreeSettings{.spacingM = 4.0, .threads = 1, .clearings = {}, .keepOff = {}});
    const TreeLayer many =
        plantTrees(geometry, grid,
                   TreeSettings{.spacingM = 4.0, .threads = 6, .clearings = {}, .keepOff = {}});
    ASSERT_EQ(one.instances.size(), many.instances.size());
    for (std::size_t i = 0; i < one.instances.size(); ++i)
    {
        EXPECT_EQ(one.instances[i].packed, many.instances[i].packed);
        EXPECT_EQ(one.instances[i].position, many.instances[i].position);
    }
}

TEST(Trees, TheirFeetAreMarkedInTheLandCover)
{
    const HabitatGeometry geometry(playgroundSpec());
    TerrainGrid           grid = sampleTerrain(geometry, 2.0);
    const TreeLayer       layer =
        plantTrees(geometry, grid,
                   TreeSettings{.spacingM = 25.0, .threads = 0, .clearings = {}, .keepOff = {}});
    ASSERT_FALSE(layer.instances.empty());
    const std::vector<std::uint8_t> before = grid.cover;
    stampTreeFeet(grid, layer);
    ASSERT_EQ(grid.cover.size(), before.size());

    std::size_t marked = 0;
    for (std::size_t i = 0; i < before.size(); ++i)
    {
        if (i % 4 == 3)
        {
            EXPECT_EQ(before[i], 255U);  // open ground until a tree stands there
            marked += grid.cover[i] < 255U ? 1U : 0U;
        }
        else
        {
            ASSERT_EQ(grid.cover[i], before[i]);  // woods, wetness and town stay as they were
        }
    }
    EXPECT_GT(marked, 0U);
    EXPECT_LT(marked, before.size() / 8);  // the feet of trees, not half the land

    for (const TreeTile& tile : layer.tiles)
    {
        std::uint32_t count = 0;
        for (const std::uint32_t n : tile.counts)
        {
            count += n;
        }
        for (std::uint32_t i = tile.first; i < tile.first + count; ++i)
        {
            const Vec3d foot = tile.origin + Vec3d(layer.instances[i].position);
            const Vec2d cell = grid.cellAt(foot.z, HabitatGeometry::angleOf(foot)) / 2.0;
            const auto  row =
                std::clamp<std::int64_t>(std::llround(cell.y), 0, std::int64_t{grid.coverRows} - 1);
            const auto column = std::llround(cell.x) % std::int64_t{grid.coverColumns};
            const auto texel  = static_cast<std::size_t>((row * grid.coverColumns) + column);
            EXPECT_LT(grid.cover[(texel * 4) + 3], 255U);
        }
    }
}

TEST(GroundCover, ATracksLineSurvivesBeingPacked)
{
    const CoverTiling tiling{.round = 393, .along = 200, .roundM = 3.997, .alongM = 4.0};
    for (int turn = 0; turn < 64; ++turn)
    {
        for (const double offset : {-7.9, -2.31, 0.0, 0.004, 3.3, 7.9})
        {
            const double      angle  = (turn * 2.0 * kPi / 64.0) + 0.0007;
            const float       packed = packTrack({.angle = angle, .offsetM = offset}, tiling);
            const TrackAcross back   = unpackTrack(packed, tiling);
            EXPECT_LT(packed, 0.0F);
            EXPECT_NEAR(std::remainder(back.angle - angle, 2.0 * kPi), 0.0, 0.0016);
            EXPECT_NEAR(back.offsetM, offset, 0.0020);
        }
    }
}

/// How far a place on a tile is from the edge of a railway's bed: bedEdge in cover.glsl.
double bedEdge(float code, const Vec2d& within, const CoverTiling& tiling)
{
    const TrackAcross track = unpackTrack(code, tiling);
    const Vec2d       from  = within - (0.5 * Vec2d(tiling.roundM, tiling.alongM));
    return std::abs(glm::dot(from, Vec2d(std::cos(track.angle), std::sin(track.angle))) -
                    track.offsetM) -
           GroundCover::kTrackBedM;
}

TEST(GroundCover, GrassComesRightUpToARailwayAndNoFarther)
{
    const auto geometry = std::make_shared<const HabitatGeometry>(playgroundSpec());
    const auto grid     = std::make_shared<const TerrainGrid>(sampleTerrain(*geometry, 2.0));
    const auto profile  = geometry->profile();
    // A straight track slanting across the first valley.
    const double middle = geometry->landCenter(0);
    const Vec2d  square = glm::normalize(Vec2d(1.0, 0.35));  // to the track: (round, along)
    const auto   edgeAt = [&](double z, double theta, double /*reachM*/) {
        const double round = std::remainder(theta - middle, 2.0 * kPi) * geometry->radius();
        return std::abs(glm::dot(Vec2d(round, z), square)) - GroundCover::kTrackBedM;
    };
    GroundCover    cover(geometry, grid, edgeAt);
    const Vec3d    camera = geometry->surfacePoint(0.0, middle) * Vec3d(0.99, 0.99, 1.0);
    const Mat4d    all    = glm::scale(Mat4d(1.0), Vec3d(1.0e-4));  // everything is in view
    CoverSelection chosen;
    cover.select(camera, Frustum(all), {}, chosen);

    const CoverTiling& tiling  = cover.tiling(false);
    std::size_t        crossed = 0;
    for (const CoverBatch& batch : chosen.batches)
    {
        if (batch.kind != CoverKind::GRASS)
        {
            continue;
        }
        for (std::uint32_t t = batch.firstTile; t < batch.firstTile + batch.tileCount; ++t)
        {
            const Vec4f& tile = chosen.tiles.at(t);
            if (tile.w == 0.0F)
            {
                continue;
            }
            ASSERT_LT(tile.w, 0.0F) << "a straight track is a line, not squares";
            ++crossed;
            for (const Vec2d& share : {Vec2d(0.02, 0.05), Vec2d(0.5, 0.5), Vec2d(0.97, 0.3)})
            {
                const Vec2d  within = share * Vec2d(tiling.roundM, tiling.alongM);
                const double theta =
                    (static_cast<double>(tile.y) + share.x) * tiling.roundM / geometry->radius();
                const double z =
                    profile.pointAt((static_cast<double>(tile.z) + share.y) * tiling.alongM).x;
                EXPECT_NEAR(bedEdge(tile.w, within, tiling), edgeAt(z, theta, 0.0), 0.02);
            }
        }
    }
    EXPECT_GT(crossed, 20U);
}

TEST(GroundCover, DrawsNoMoreDetailLevelsThanItsReachNeeds)
{
    for (std::size_t k = 0; k < kCoverKindCount * kQualityLevels.size(); ++k)
    {
        const auto          kind    = static_cast<CoverKind>(k % kCoverKindCount);
        const QualityLevel  level   = kQualityLevels.at(k / kCoverKindCount);
        const std::uint32_t details = coverDetails(kind, level);
        ASSERT_GE(details, 1U);
        ASSERT_LE(details, 3U);
        if (isStone(kind))
        {
            EXPECT_EQ(details, 3U);  // how near their meshes change depends on their size
            continue;
        }
        const CoverRecipe& recipe = coverRecipe(kind, level);
        // The last level drawn begins within the reach, and the next one would begin beyond it.
        if (details > 1)
        {
            EXPECT_LT(recipe.detailEndM.at(details - 2), recipe.reachM);
        }
        if (details < 3)
        {
            EXPECT_GE(recipe.detailEndM.at(details - 1), recipe.reachM);
        }
    }
}

TEST(GroundCover, TheLevelOfDetailOnlyAddsToWhatStandsAtOnesFeet)
{
    for (std::size_t k = 0; k < kCoverKindCount; ++k)
    {
        const auto         kind     = static_cast<CoverKind>(k);
        const CoverRecipe& lighter  = coverRecipe(kind, QualityLevel::LIGHTER);
        const CoverRecipe& standard = coverRecipe(kind);
        const CoverRecipe& high     = coverRecipe(kind, QualityLevel::HIGH);
        // The same tiles and meshes, or everything would stand somewhere else at another level.
        EXPECT_EQ(lighter.coarse, standard.coarse);
        EXPECT_EQ(high.coarse, standard.coarse);
        EXPECT_EQ(lighter.variants, standard.variants);
        EXPECT_EQ(high.variants, standard.variants);
        EXPECT_LE(lighter.perM2, standard.perM2);
        EXPECT_GE(high.perM2, standard.perM2);
        // Never fewer of them at the finer level, at any distance.
        for (const double away : {1.0, 6.0, 15.0, 40.0, 74.0, 150.0})
        {
            const auto dense = [&](const CoverRecipe& recipe) {
                return away >= recipe.reachM
                           ? 0.0
                           : recipe.perM2 * std::pow(std::min(recipe.fullOutToM / away, 1.0),
                                                     recipe.thinPower);
            };
            EXPECT_LE(dense(lighter), dense(standard)) << k << " at " << away;
            EXPECT_LE(dense(standard), dense(high)) << k << " at " << away;
        }
    }
}

TEST(GroundCover, ThereIsRoomForAllOfItAtEveryLevel)
{
    // Whatever there is no room for is left out, and as one turns round it would come and go.
    const Scenario scenario =
        loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" / "kalpana_one.toml")
            .value();
    const auto  geometry = std::make_shared<const HabitatGeometry>(scenario.habitat);
    const auto  terrain  = std::make_shared<const TerrainGrid>(sampleTerrain(*geometry, 2.0));
    GroundCover cover(geometry, terrain, {});
    // At most so many instances looked at, by level: what does not like its place is not placed.
    std::array<std::uint64_t, kQualityLevels.size()> most{};
    for (const QualityLevel level : kQualityLevels)
    {
        const CoverRoom room = coverRoom(level);
        CoverSelection  picked;
        for (const Bookmark& mark : scenario.bookmarks)
        {
            const LandBand&   band  = geometry->band(mark.band.value_or(0));
            const SurfaceSpot spot  = band.toSurface(Vec2d(mark.acrossM, mark.alongM));
            const Vec3d       foot  = geometry->surfacePoint(spot.z, spot.theta);
            const Vec3d       up    = HabitatGeometry::localUp(foot);
            const Vec3d       ahead = band.alongDirection(spot.theta);
            for (int k = 0; k < 8; ++k)
            {
                const Vec3d way = glm::angleAxis(k * kPi / 4.0, up) * ahead;
                Camera      camera;
                camera.position    = foot + (up * 1.7);
                camera.orientation = glm::quat_cast(
                    glm::transpose(Mat3d(glm::lookAt(Vec3d(0.0), way - (up * 0.15), up))));
                camera.verticalFovRadians = glm::radians(75.0);
                cover.select(camera.position, Frustum(cameraRelativeViewProjection(camera, 1.8)),
                             CoverSettings{.level = level}, picked);
                std::uint64_t placed = 0;
                std::uint64_t listed = 0;
                for (const CoverBatch& batch : picked.batches)
                {
                    placed += std::uint64_t{batch.tileCount} * batch.instancesPerTile;
                    listed += coverListed(batch);
                }
                std::uint64_t& known = most.at(static_cast<std::size_t>(level));
                known                = std::max(known, placed);
                EXPECT_LT(listed, room.listed) << mark.name << ", turned " << k;
                EXPECT_LT(picked.tiles.size(), 32768U);
            }
        }
    }
    // About a fifth of those looked at on a shore at the standard level are placed, 80000 of them.
    // A level that looks at more of them has as much more room, with half of it to spare.
    constexpr double kPlacedShare = 0.2;
    for (const QualityLevel level : kQualityLevels)
    {
        const auto looked = static_cast<double>(most.at(static_cast<std::size_t>(level)));
        EXPECT_GT(looked, 1.0e5);
        EXPECT_LT(looked * kPlacedShare, 0.5 * coverRoom(level).placed);
    }
}

}  // namespace
