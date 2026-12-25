#include "StarshipSimulator/core/procgen/ground_cover.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/quality_level.h"

namespace StarshipSimulator
{

namespace
{

constexpr double      kFineTileM   = 4.0;
constexpr double      kCoarseTileM = 16.0;
constexpr double      kTallestM    = 2.8;  // of what stands on a tile, for culling
constexpr double      kStepRatio   = 0.75;
constexpr std::size_t kMostFacts   = 60000;  // tiles remembered before starting afresh

using Recipes = std::array<CoverRecipe, kCoverKindCount>;

constexpr Recipes kRecipes{{
    // Grass, in tufts of ten blades.
    {.perM2      = 170.0,
     .fullOutToM = 6.0,
     .thinPower  = 1.5,
     .reachM     = 75.0,
     .detailEndM = {7.0, 20.0}},
    // Flowers and grass in seed.
    {.perM2      = 9.0,
     .fullOutToM = 12.0,
     .thinPower  = 1.2,
     .reachM     = 60.0,
     .detailEndM = {14.0, 60.0},
     .variants   = 6},
    // Reeds.
    {.coarse     = true,
     .perM2      = 26.0,
     .fullOutToM = 18.0,
     .thinPower  = 1.15,
     .reachM     = 280.0,
     .detailEndM = {22.0, 80.0},
     .variants   = 4},
    // Sedges and rushes.
    {.perM2      = 1.6,
     .fullOutToM = 22.0,
     .thinPower  = 1.0,
     .reachM     = 110.0,
     .detailEndM = {18.0, 50.0},
     .variants   = 2},
    // Ferns, broad leaves and young growth.
    {.perM2      = 8.0,
     .fullOutToM = 22.0,
     .thinPower  = 1.0,
     .reachM     = 75.0,
     .detailEndM = {16.0, 75.0},
     .variants   = 5},
    // Gravel.
    {.perM2      = 230.0,
     .fullOutToM = 3.5,
     .thinPower  = 1.9,
     .reachM     = 18.0,
     .detailEndM = {5.0, 18.0},
     .variants   = 3},
    // Stones up to the size of a loaf.
    {.perM2      = 34.0,
     .fullOutToM = 12.0,
     .thinPower  = 1.4,
     .reachM     = 80.0,
     .detailEndM = {9.0, 26.0},
     .variants   = 5},
    // Boulders.
    {.coarse     = true,
     .perM2      = 0.16,
     .fullOutToM = 70.0,
     .thinPower  = 1.0,
     .reachM     = 280.0,
     .detailEndM = {24.0, 70.0},
     .variants   = 5},
    // Driftwood.
    {.coarse     = true,
     .perM2      = 0.025,
     .fullOutToM = 60.0,
     .thinPower  = 1.0,
     .reachM     = 160.0,
     .detailEndM = {40.0, 160.0},
     .variants   = 3},
    // Fallen leaves.
    {.perM2      = 34.0,
     .fullOutToM = 4.5,
     .thinPower  = 1.7,
     .reachM     = 24.0,
     .detailEndM = {24.0, 24.0},
     .variants   = 1},
}};

/// The same with its distances so many times as long, in the same proportions.
constexpr CoverRecipe stretched(CoverRecipe recipe, double by)
{
    recipe.fullOutToM *= by;
    recipe.reachM *= by;
    recipe.detailEndM[0] *= by;
    recipe.detailEndM[1] *= by;
    return recipe;
}

/// What stands out from afar, reeds and boulders and driftwood, keeps its reach at every level.
constexpr Recipes lighterRecipes()
{
    Recipes recipes = kRecipes;
    for (CoverRecipe& recipe : recipes)
    {
        const double reachM = recipe.reachM;
        recipe              = stretched(recipe, 0.7);
        recipe.reachM       = recipe.coarse ? reachM : recipe.reachM;
    }
    // The ground is painted to match the blades that stand on it as far as they do (COVER_GRASS_M
    // in landscape.frag), so the grass keeps its reach too, and is thinned out there instead.
    CoverRecipe& grass = recipes.at(static_cast<std::size_t>(CoverKind::GRASS));
    grass.fullOutToM   = 5.0;
    grass.thinPower    = 1.85;
    grass.reachM       = kRecipes.at(static_cast<std::size_t>(CoverKind::GRASS)).reachM;
    return recipes;
}

constexpr Recipes highRecipes()
{
    Recipes recipes = kRecipes;
    for (CoverRecipe& recipe : recipes)
    {
        const double reachM = recipe.reachM;
        recipe              = stretched(recipe, 1.5);
        recipe.reachM       = recipe.coarse ? reachM : recipe.reachM;
    }
    // More blades are added to those there are already, which stay where they stand.
    CoverRecipe& grass = recipes.at(static_cast<std::size_t>(CoverKind::GRASS));
    grass.perM2        = 220.0;
    grass.reachM       = 100.0;
    return recipes;
}

constexpr Recipes kLighterRecipes = lighterRecipes();
constexpr Recipes kHighRecipes    = highRecipes();

const Recipes& recipesAt(QualityLevel level)
{
    switch (level)
    {
        case QualityLevel::LIGHTER:
            return kLighterRecipes;
        case QualityLevel::STANDARD:
            return kRecipes;
        case QualityLevel::HIGH:
            return kHighRecipes;
    }
    return kRecipes;
}

CoverTiling makeTiling(double circumferenceM, double lengthM, double tileM)
{
    CoverTiling tiling;
    tiling.round  = std::max(1U, static_cast<std::uint32_t>(std::lround(circumferenceM / tileM)));
    tiling.along  = std::max(1U, static_cast<std::uint32_t>(std::lround(lengthM / tileM)));
    tiling.roundM = circumferenceM / tiling.round;
    tiling.alongM = lengthM / tiling.along;
    return tiling;
}

/// The first step that keeps at least this share of a tile.
std::size_t stepFor(double share)
{
    if (share >= 1.0)
    {
        return 0;
    }
    return static_cast<std::size_t>(std::floor(std::log(share) / std::log(kStepRatio)));
}

}  // namespace

const CoverRecipe& coverRecipe(CoverKind kind, QualityLevel level)
{
    return recipesAt(level).at(static_cast<std::size_t>(kind));
}

bool isStone(CoverKind kind)
{
    return kind == CoverKind::GRAVEL || kind == CoverKind::COBBLES || kind == CoverKind::BOULDERS ||
           kind == CoverKind::DRIFTWOOD;
}

std::uint32_t coverDetails(CoverKind kind, QualityLevel level)
{
    const CoverRecipe& recipe = coverRecipe(kind, level);
    // How near a stone's meshes change depends on its size.
    if (isStone(kind) || recipe.detailEndM[1] < recipe.reachM)
    {
        return kCoverDetails;
    }
    return recipe.detailEndM[0] < recipe.reachM ? 2 : 1;
}

CoverRoom coverRoom(QualityLevel level)
{
    // At the standard about 80000 are in view on a shore.
    return level == QualityLevel::HIGH ? CoverRoom{.placed = 400000, .listed = 6000000}
                                       : CoverRoom{.placed = 200000, .listed = 3000000};
}

std::uint32_t coverCandidates(const CoverBatch& batch)
{
    const std::uint32_t variants = coverRecipe(batch.kind).variants;
    return batch.tileCount * ((batch.instancesPerTile + variants - 1) / variants);
}

std::uint32_t coverListed(const CoverBatch& batch)
{
    return coverCandidates(batch) * coverRecipe(batch.kind).variants * (kCoverDetails + 1);
}

double coverStepShare(std::size_t step)
{
    return std::pow(kStepRatio, static_cast<double>(step));
}

GroundCover::GroundCover(std::shared_ptr<const HabitatGeometry> geometry,
                         std::shared_ptr<const TerrainGrid> terrain, KeepOff keepOff)
  : geometry_(std::move(geometry)), terrain_(std::move(terrain)), keepOff_(std::move(keepOff))
{
    const double circumference = 2.0 * kPi * terrain_->layout.radiusM;
    const double length        = terrain_->layout.profileLength();
    fine_                      = makeTiling(circumference, length, kFineTileM);
    coarse_                    = makeTiling(circumference, length, kCoarseTileM);
    shorePath_ = std::ranges::any_of(geometry_->landscape().lakes(),
                                     [](const Lake& lake) { return lake.drawn.has_value(); });
}

std::uint32_t GroundCover::fullTile(CoverKind kind, QualityLevel level) const
{
    const CoverRecipe& recipe = coverRecipe(kind, level);
    const CoverTiling& tiles  = tiling(recipe.coarse);
    return std::max(
        1U, static_cast<std::uint32_t>(std::lround(recipe.perM2 * tiles.roundM * tiles.alongM)));
}

double GroundCover::shoreAt(const Vec2d& cell) const
{
    // Half the resolution of the heights, texel k at cell 2k.
    const auto        column = static_cast<std::int64_t>(std::llround(cell.x / 2.0));
    const auto        row    = static_cast<std::int64_t>(std::llround(cell.y / 2.0));
    const auto        wide   = static_cast<std::int64_t>(terrain_->coverColumns);
    const auto        high   = static_cast<std::int64_t>(terrain_->coverRows);
    const std::size_t at     = static_cast<std::size_t>(
        (std::clamp<std::int64_t>(row, 0, high - 1) * wide) + (((column % wide) + wide) % wide));
    return static_cast<double>(terrain_->shore[at]) / 32767.0 * kShoreMapReachM;
}

double GroundCover::woodsAt(const Vec2d& cell) const
{
    const auto        column = static_cast<std::int64_t>(std::llround(cell.x / 2.0));
    const auto        row    = static_cast<std::int64_t>(std::llround(cell.y / 2.0));
    const auto        wide   = static_cast<std::int64_t>(terrain_->coverColumns);
    const auto        high   = static_cast<std::int64_t>(terrain_->coverRows);
    const std::size_t at     = static_cast<std::size_t>(
        (std::clamp<std::int64_t>(row, 0, high - 1) * wide) + (((column % wide) + wide) % wide));
    // Under a lone tree it is much as in a wood (stampTreeFeet).
    return static_cast<double>(
               std::max<int>(terrain_->cover[at * 4], 255 - terrain_->cover[(at * 4) + 3])) /
           255.0;
}

GroundCover::Facts GroundCover::survey(const CoverTiling& tiling, std::uint32_t round,
                                       std::uint32_t along) const
{
    Facts                    facts;
    const TerrainGridLayout& layout  = terrain_->layout;
    const MeridianProfile&   profile = geometry_->profile();
    const auto               cellAt  = [&](double x, double y) {
        return Vec2d((round + x) * tiling.roundM / layout.cellArcM,
                     (along + y) * tiling.alongM / layout.cellU);
    };
    const auto zOf     = [&](double y) { return profile.pointAt((along + y) * tiling.alongM).x; };
    const auto thetaOf = [&](double x) {
        return (round + x) * tiling.roundM / terrain_->layout.radiusM;
    };
    const double z = zOf(0.5);
    facts.land     = zOf(0.0) >= geometry_->floorZMin() && zOf(1.0) <= geometry_->floorZMax() &&
                     geometry_->onLand(z, thetaOf(0.5));
    if (!facts.land)
    {
        return facts;
    }
    // Heights and shore over the tile, looked up closely enough to miss nothing the maps hold.
    const int steps =
        std::max(2, static_cast<int>(std::ceil(tiling.roundM / (2.0 * layout.cellArcM))));
    double low    = 1e9;
    double high   = -1e9;
    double nearer = 1e9;
    double off    = -1e9;
    double woods  = 0.0;
    for (int j = 0; j <= steps; ++j)
    {
        for (int i = 0; i <= steps; ++i)
        {
            const Vec2d cell =
                cellAt(static_cast<double>(i) / steps, static_cast<double>(j) / steps);
            const double h     = terrain_->heightAt(cell.x, cell.y);
            const double shore = shoreAt(cell);
            low                = std::min(low, h);
            high               = std::max(high, h);
            nearer             = std::min(nearer, shore);
            off                = std::max(off, shore);
            woods              = std::max(woods, woodsAt(cell));
        }
    }
    const double texel   = layout.cellArcM;  // half of one: the map between its texels
    const double middle  = 0.5 * (low + high);
    const double theta   = thetaOf(0.5);
    const double radius  = profile.pointAt((along + 0.5) * tiling.alongM).y - middle;
    facts.centre         = Vec3d(radius * std::cos(theta), radius * std::sin(theta), z);
    facts.halfHeightM    = 0.5 * (high - low);
    facts.shoreMin       = static_cast<float>(nearer - texel);
    facts.shoreMax       = static_cast<float>(off + texel);
    facts.woods          = static_cast<float>(woods);
    const double reachM  = 0.75 * std::max(tiling.roundM, tiling.alongM);
    const bool   anyNear = keepOff_ && keepOff_(z, theta, reachM);
    if (anyNear)
    {
        for (std::uint32_t j = 0; j < 4; ++j)
        {
            for (std::uint32_t i = 0; i < 4; ++i)
            {
                if (keepOff_(zOf((j + 0.5) / 4.0), thetaOf((i + 0.5) / 4.0), 0.0))
                {
                    facts.barred = static_cast<std::uint16_t>(facts.barred | (1U << ((j * 4) + i)));
                }
            }
        }
    }
    return facts;
}

const GroundCover::Facts& GroundCover::factsOf(bool coarse, std::uint32_t round,
                                               std::uint32_t along)
{
    FactsCache&         cache = facts_.at(coarse ? 1 : 0);
    const std::uint64_t key   = (static_cast<std::uint64_t>(along) << 32U) | round;
    const auto          found = cache.find(key);
    if (found != cache.end())
    {
        return found->second;
    }
    return cache.emplace(key, survey(tiling(coarse), round, along)).first->second;
}

bool GroundCover::likes(CoverKind kind, const Facts& facts, bool shorePath)
{
    const auto nearest  = static_cast<double>(facts.shoreMin);
    const auto farthest = static_cast<double>(facts.shoreMax);
    switch (kind)
    {
        case CoverKind::GRASS:
        case CoverKind::FLOWERS:
            return farthest > 0.3;
        case CoverKind::REEDS:
            return nearest < 1.5 && farthest > -8.0;
        case CoverKind::SEDGE:
            return nearest < 9.0 && farthest > -2.5;
        case CoverKind::FERNS:
        case CoverKind::LITTER:
            return facts.woods > 0.3F && farthest > 2.0;
        case CoverKind::GRAVEL:
            return (nearest < 6.0 && farthest > -4.0) ||
                   (shorePath && nearest < kShorePathM + 1.8 && farthest > kShorePathM - 1.8);
        case CoverKind::COBBLES:
        case CoverKind::BOULDERS:
            return nearest < 6.5 && farthest > -8.0;
        case CoverKind::DRIFTWOOD:
            return nearest < 5.0 && farthest > 0.0;
    }
    return false;
}

void GroundCover::selectFrom(bool coarse, const Vec3d& camera, const Frustum& frustum,
                             const CoverSettings& settings)
{
    const Recipes& recipes = recipesAt(settings.level);
    double         reach   = 0.0;
    for (const CoverRecipe& recipe : recipes)
    {
        reach = recipe.coarse == coarse ? std::max(reach, recipe.reachM) : reach;
    }
    const TerrainGridLayout& layout = terrain_->layout;
    const CoverTiling&       tiles  = tiling(coarse);
    const double             theta  = HabitatGeometry::angleOf(camera);
    const Vec2d              cell   = terrain_->cellAt(camera.z, theta);
    const double             arcM   = theta * layout.radiusM;
    const double             alongM = cell.y * layout.cellU;
    // From high up nothing this small is in reach.
    const double heightM =
        geometry_->floorRadiusAt(camera.z) - glm::length(Vec2d(camera.x, camera.y));
    if (heightM > reach + geometry_->highestGroundM())
    {
        return;
    }
    const auto   middleRound = static_cast<std::int64_t>(std::floor(arcM / tiles.roundM));
    const auto   middleAlong = static_cast<std::int64_t>(std::floor(alongM / tiles.alongM));
    const auto   spanRound   = static_cast<std::int64_t>(std::ceil(reach / tiles.roundM)) + 1;
    const auto   spanAlong   = static_cast<std::int64_t>(std::ceil(reach / tiles.alongM)) + 1;
    const auto   round       = static_cast<std::int64_t>(tiles.round);
    const double diagonal    = 0.5 * std::hypot(tiles.roundM, tiles.alongM);
    for (std::int64_t j = middleAlong - spanAlong; j <= middleAlong + spanAlong; ++j)
    {
        if (j < 0 || j >= static_cast<std::int64_t>(tiles.along))
        {
            continue;
        }
        for (std::int64_t i = middleRound - spanRound; i <= middleRound + spanRound; ++i)
        {
            const auto  wrapped = static_cast<std::uint32_t>(((i % round) + round) % round);
            const Vec2d gap((static_cast<double>(i) + 0.5) * tiles.roundM - arcM,
                            (static_cast<double>(j) + 0.5) * tiles.alongM - alongM);
            if (glm::length(gap) > reach + (2.0 * diagonal))
            {
                continue;
            }
            const Facts& facts = factsOf(coarse, wrapped, static_cast<std::uint32_t>(j));
            if (!facts.land || facts.barred == 0xFFFFU)
            {
                continue;
            }
            const Vec3d  centre = facts.centre - camera;
            const double size   = diagonal + facts.halfHeightM;
            const Vec3d  half(size + kTallestM);
            if (!frustum.intersects(centre - half, centre + half))
            {
                continue;
            }
            const double nearest = std::max(glm::length(centre) - size - 0.5, 0.0);
            const Vec4f  tile(Vec4d((static_cast<double>(i) * tiles.roundM) - arcM, wrapped,
                                    static_cast<double>(j), facts.barred));
            for (std::size_t k = 0; k < kCoverKindCount; ++k)
            {
                const CoverRecipe& recipe = recipes.at(k);
                if (recipe.coarse != coarse || nearest >= recipe.reachM ||
                    !likes(static_cast<CoverKind>(k), facts, shorePath_))
                {
                    continue;
                }
                const double share =
                    std::clamp(settings.density, 0.0, 1.0) *
                    std::pow(std::min(recipe.fullOutToM / std::max(nearest, 0.01), 1.0),
                             recipe.thinPower);
                if (share <= 0.0)
                {
                    continue;
                }
                buckets_.at(k).at(std::min(stepFor(share), kSteps - 1)).push_back(tile);
            }
        }
    }
}

void GroundCover::select(const Vec3d& camera, const Frustum& frustum, const CoverSettings& settings,
                         CoverSelection& out)
{
    out.tiles.clear();
    out.batches.clear();
    for (FactsCache& cache : facts_)
    {
        if (cache.size() > kMostFacts)
        {
            cache.clear();
        }
    }
    for (auto& steps : buckets_)
    {
        for (std::vector<Vec4f>& bucket : steps)
        {
            bucket.clear();
        }
    }
    if (settings.density <= 0.0)
    {
        return;
    }
    selectFrom(false, camera, frustum, settings);
    selectFrom(true, camera, frustum, settings);
    for (std::size_t k = 0; k < kCoverKindCount; ++k)
    {
        const auto          kind = static_cast<CoverKind>(k);
        const std::uint32_t full = fullTile(kind, settings.level);
        for (std::size_t step = 0; step < kSteps; ++step)
        {
            const std::vector<Vec4f>& bucket = buckets_.at(k).at(step);
            if (bucket.empty())
            {
                continue;
            }
            const double share = coverStepShare(step);
            out.batches.push_back({.kind             = kind,
                                   .firstTile        = static_cast<std::uint32_t>(out.tiles.size()),
                                   .tileCount        = static_cast<std::uint32_t>(bucket.size()),
                                   .instancesPerTile = std::min(
                                       full, static_cast<std::uint32_t>(std::ceil(full * share)))});
            out.tiles.insert(out.tiles.end(), bucket.begin(), bucket.end());
        }
    }
}

}  // namespace StarshipSimulator
