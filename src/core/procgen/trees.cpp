#include "StarshipSimulator/core/procgen/trees.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <thread>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/tree_species.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/SimplexNoise.h"
#include "StarshipSimulator/core/procgen/Woodland.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"

namespace StarshipSimulator
{

namespace
{

constexpr std::uint32_t kTileCells      = 64;  // trees are grouped in tiles of 64 x 64 grid cells
constexpr double        kSolitaryChance = 0.012;  // a lone tree on open land, per candidate spot
constexpr double        kSteepest       = 0.7;    // no trees on slopes steeper than this (tan)
constexpr double        kCrownMargin    = 30.0;   // tile bounds grow by this for crowns (m)

// ---- Planting ----------------------------------------------------------------------------------

struct PlantedTile
{
    TreeTile                                                 tile;
    std::array<std::vector<TreeInstance>, kTreeSpeciesCount> bySpecies;
};

using Growth = Woodland::Growth;

/// Heights in metres, by species: shortest and tallest.
constexpr std::array<Vec2d, kTreeSpeciesCount> kHeights{
    {Vec2d(11.0, 20.0), Vec2d(14.0, 26.0), Vec2d(16.0, 24.0), Vec2d(11.0, 19.0), Vec2d(7.0, 13.0),
     Vec2d(9.0, 17.0), Vec2d(13.0, 23.0), Vec2d(1.4, 3.8)}};

std::optional<Growth> growthAt(const HabitatGeometry& geometry, const TerrainGrid& grid,
                               const SimplexNoise& stands, double column, double row, double pick)
{
    const TerrainGridLayout& layout = grid.layout;
    const Vec4d              at(grid.profile[static_cast<std::size_t>(row)]);
    const double             z     = at.x;
    const double             theta = layout.theta(column);
    const bool               floor = z >= geometry.floorZMin() && z <= geometry.floorZMax();
    const Vec2d              cover = landCoverAt(grid, column, row);

    // Woods (pine stands among the broadleaves), poplars along the water, a lone tree in the open.
    double      chance   = glm::smoothstep(0.2, 0.75, cover.x);
    const bool  conifers = floor ? stands.sample(Vec3d(column / 180.0, row / 180.0, 0.5)) > 0.35
                                 : pick < 0.75 * chance;  // mostly pines up the mountains
    TreeSpecies species  = conifers ? TreeSpecies::CONIFER : TreeSpecies::BROADLEAF;
    if (floor && cover.y > 0.6)
    {
        const double shore = geometry.landscape().shoreDistance(z, theta, 60.0);
        if (shore > 6.0 && shore < 22.0)
        {
            chance  = 0.35;
            species = TreeSpecies::POPLAR;
        }
    }
    chance = std::max(chance, floor ? kSolitaryChance : 0.0);
    if (pick >= chance || geometry.regionAt(z, theta).kind == RegionKind::WINDOW)
    {
        return std::nullopt;
    }

    // Dry, not too steep ground.
    const double h = grid.heightAt(column, row);
    if (h < grid.waterLevelAtRow(static_cast<std::uint32_t>(row)) + 0.3)
    {
        return std::nullopt;
    }
    const double around = (grid.heightAt(column + 1.0, row) - grid.heightAt(column - 1.0, row)) /
                          (2.0 * layout.cellArcM * at.y / layout.radiusM);
    const double along  = (grid.heightAt(column, row + 1.0) - grid.heightAt(column, row - 1.0)) /
                          (2.0 * layout.cellU);
    if (std::hypot(around, along) > kSteepest)
    {
        return std::nullopt;
    }
    return Growth{.species = species, .position = groundSpot(grid, column, row).position};
}

PlantedTile plantTile(const HabitatGeometry& geometry, const TerrainGrid& grid,
                      const TreeSettings& settings, std::uint32_t tileX, std::uint32_t tileY,
                      const SimplexNoise& stands, const std::optional<Woodland>& woodland)
{
    const TerrainGridLayout& layout      = grid.layout;
    const std::uint32_t      tilesAcross = layout.columns / kTileCells;
    const auto               cells       = static_cast<double>(layout.cells);
    SplitMix64 random(hashSeed(geometry.spec().terrain.seed ^ 0x7EE5ULL,
                               (static_cast<std::uint64_t>(tileY) * tilesAcross) + tileX));

    // The tile's origin: its centre, on the profile surface.
    PlantedTile planted;
    const Vec4d centre(
        grid.profile[static_cast<std::size_t>(std::min((tileY + 0.5) * kTileCells, cells))]);
    const double centreTheta = layout.theta((tileX + 0.5) * kTileCells);
    planted.tile.origin =
        Vec3d(centre.y * std::cos(centreTheta), centre.y * std::sin(centreTheta), centre.x);
    Vec3d lowest(std::numeric_limits<double>::max());
    Vec3d highest(std::numeric_limits<double>::lowest());

    // Candidate spots on a jittered grid, spaced evenly in metres whatever the radius.
    const double spacing  = woodland ? Woodland::kSpacingM : settings.spacingM;
    const double rowStep  = spacing / layout.cellU;
    const double firstRow = tileY * kTileCells;
    const double lastRow  = std::min((tileY + 1.0) * kTileCells, cells);
    const auto   rows     = static_cast<int>(std::ceil((lastRow - firstRow) / rowStep));
    for (int i = 0; i < rows; ++i)
    {
        const double row    = firstRow + (i * rowStep);
        const auto   radius = static_cast<double>(grid.profile[static_cast<std::size_t>(row)].y);
        if (radius < 1.0)
        {
            continue;
        }
        const double columnStep = spacing * layout.columns / (2.0 * kPi * radius);
        const auto   columns    = static_cast<int>(std::ceil(kTileCells / columnStep));
        for (int j = 0; j < columns; ++j)
        {
            const double column = (tileX * kTileCells) + (j * columnStep);
            const double c      = column + (random.uniform(-0.4, 0.4) * columnStep);
            const double r = std::clamp(row + (random.uniform(-0.4, 0.4) * rowStep), 0.0, cells);
            std::optional<Growth> grow;
            if (woodland)
            {
                grow = woodland->growthAt(c, r, random);
            }
            else
            {
                grow = growthAt(geometry, grid, stands, c, r, random.uniform());
                if (grow)
                {
                    const Vec2d range = kHeights.at(static_cast<std::size_t>(grow->species));
                    grow->heightM     = random.uniform(range.x, range.y);
                }
            }
            if (!grow)
            {
                continue;
            }
            const bool cleared =
                std::ranges::any_of(settings.clearings, [&](const Clearing& clearing) {
                    return glm::distance(clearing.centre, grow->position) < clearing.radiusM;
                });
            if (cleared ||
                (settings.keepOff &&
                 settings.keepOff(grow->position.z, HabitatGeometry::angleOf(grow->position))))
            {
                continue;
            }
            const Vec3d local = grow->position - planted.tile.origin;
            lowest            = glm::min(lowest, local);
            highest           = glm::max(highest, local);
            // One draw to a line: C++ does not say which argument of a call is worked out first,
            // so two draws in one call would come out in a different order under another compiler
            // and the same habitat file would grow a different wood.
            const double turn = random.uniform();
            const double tint = random.uniform();
            planted.bySpecies.at(static_cast<std::size_t>(grow->species))
                .push_back({.position = Vec3f(local),
                            .packed   = packTree(grow->heightM, turn, grow->species, tint)});
        }
    }
    planted.tile.boundsMin = Vec3f(lowest - Vec3d(kCrownMargin));
    planted.tile.boundsMax = Vec3f(highest + Vec3d(kCrownMargin));
    return planted;
}

/// Adds the trees a habitat's file plants one by one, each in a tile of its own.
void plantByHand(const HabitatGeometry& geometry, const TerrainGrid& grid, TreeLayer& layer)
{
    for (const TreeSite& site : geometry.spec().terrain.trees)
    {
        const SurfaceSpot spot =
            geometry.band(site.band).toSurface(Vec2d(site.acrossM, site.alongM));
        const Vec2d  cell = grid.cellAt(spot.z, spot.theta);
        const double turn = (site.turnDeg / 360.0) - std::floor(site.turnDeg / 360.0);
        TreeTile     tile;
        tile.origin    = groundSpot(grid, cell.x, cell.y).position;
        tile.boundsMin = Vec3f(static_cast<float>(-kCrownMargin));
        tile.boundsMax = Vec3f(static_cast<float>(kCrownMargin));
        tile.first     = static_cast<std::uint32_t>(layer.instances.size());
        tile.counts.at(static_cast<std::size_t>(site.species)) = 1;
        layer.tiles.push_back(tile);
        layer.instances.push_back({.packed = packTree(site.heightM, turn, site.species, 0.5)});
    }
}

}  // namespace

std::uint32_t packTree(double heightM, double turn, TreeSpecies species, double tint)
{
    const auto height = static_cast<std::uint32_t>(std::clamp(heightM * 10.0, 0.0, 4095.0));
    const auto angle  = static_cast<std::uint32_t>(std::clamp(turn, 0.0, 1.0) * 255.0);
    const auto shade  = static_cast<std::uint32_t>(std::clamp(tint, 0.0, 1.0) * 255.0);
    return height | (angle << 12U) | (static_cast<std::uint32_t>(species) << 20U) | (shade << 24U);
}

TreeLayer plantTrees(const HabitatGeometry& geometry, const TerrainGrid& grid,
                     const TreeSettings& settings)
{
    const std::uint32_t across = grid.layout.columns / kTileCells;
    const std::uint32_t along  = (grid.layout.cells + kTileCells - 1) / kTileCells;
    const SimplexNoise  stands(hashSeed(geometry.spec().terrain.seed, 6));
    // Land with lakes drawn by hand has woods with more to them; the others keep the ones they have
    // always had.
    std::optional<Woodland> woodland;
    if (!geometry.spec().terrain.lakes.empty())
    {
        woodland.emplace(geometry, grid);
    }
    std::vector<PlantedTile> planted(static_cast<std::size_t>(across) * along);

    std::atomic<std::uint32_t> next{0};
    const auto                 work = [&] {
        for (std::uint32_t i = next++; i < planted.size(); i = next++)
        {
            planted[i] =
                plantTile(geometry, grid, settings, i % across, i / across, stands, woodland);
        }
    };
    {
        const unsigned            threads = settings.threads > 0
                                                ? settings.threads
                                                : std::max(1U, std::thread::hardware_concurrency());
        std::vector<std::jthread> workers;
        for (unsigned t = 1; t < threads; ++t)
        {
            workers.emplace_back(work);
        }
        work();
    }

    TreeLayer layer;
    for (PlantedTile& tile : planted)
    {
        tile.tile.first   = static_cast<std::uint32_t>(layer.instances.size());
        std::size_t total = 0;
        for (std::size_t s = 0; s < kTreeSpeciesCount; ++s)
        {
            tile.tile.counts.at(s) = static_cast<std::uint32_t>(tile.bySpecies.at(s).size());
            layer.instances.insert(layer.instances.end(), tile.bySpecies.at(s).begin(),
                                   tile.bySpecies.at(s).end());
            total += tile.bySpecies.at(s).size();
        }
        if (total > 0)
        {
            layer.tiles.push_back(tile.tile);
        }
    }
    plantByHand(geometry, grid, layer);
    return layer;
}

void stampTreeFeet(TerrainGrid& grid, const TreeLayer& trees)
{
    const double texelM = 2.0 * grid.layout.cellU;  // the cover map has half the heights' detail
    const auto   wide   = static_cast<std::int64_t>(grid.coverColumns);
    const auto   high   = static_cast<std::int64_t>(grid.coverRows);
    for (const TreeTile& tile : trees.tiles)
    {
        std::uint32_t count = 0;
        for (const std::uint32_t n : tile.counts)
        {
            count += n;
        }
        for (std::uint32_t i = tile.first; i < tile.first + count; ++i)
        {
            const TreeInstance& tree    = trees.instances[i];
            const Vec3d         foot    = tile.origin + Vec3d(tree.position);
            const double        heightM = 0.1 * static_cast<double>(tree.packed & 0xFFFU);
            const double        reachM  = 0.9 + (0.11 * heightM);
            // Where the map is coarser than that, a fainter mark over the nearest texels.
            const double spanM  = std::max(reachM, 0.9 * texelM);
            const double depth  = std::min(1.0, reachM / spanM);
            const Vec2d  cell   = grid.cellAt(foot.z, HabitatGeometry::angleOf(foot)) / 2.0;
            const double arcM   = 2.0 * grid.layout.cellArcM;
            const auto   across = static_cast<std::int64_t>(std::ceil(spanM / arcM));
            const auto   along  = static_cast<std::int64_t>(std::ceil(spanM / texelM));
            const auto   column = static_cast<std::int64_t>(std::llround(cell.x));
            const auto   row    = static_cast<std::int64_t>(std::llround(cell.y));
            for (std::int64_t r = std::max<std::int64_t>(row - along, 0);
                 r <= std::min(row + along, high - 1); ++r)
            {
                for (std::int64_t c = column - across; c <= column + across; ++c)
                {
                    const double away = std::hypot((static_cast<double>(c) - cell.x) * arcM,
                                                   (static_cast<double>(r) - cell.y) * texelM);
                    const double open =
                        1.0 - (depth * (1.0 - glm::smoothstep(0.15 * spanM, spanM, away)));
                    std::uint8_t& mark =
                        grid.cover[(static_cast<std::size_t>((r * wide) +
                                                             (((c % wide) + wide) % wide)) *
                                    4) +
                                   3];
                    mark = std::min(mark, static_cast<std::uint8_t>(std::lround(open * 255.0)));
                }
            }
        }
    }
}

}  // namespace StarshipSimulator
