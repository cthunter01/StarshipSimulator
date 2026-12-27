#include "StarshipSimulator/core/procgen/Woodland.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/tree_species.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/field_pattern.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/trees.h"

namespace StarshipSimulator
{

namespace
{

constexpr double kSteepest   = 1.0;   // tangent: only pines stand on anything near it
constexpr double kDryM       = 0.25;  // the least a tree stands above the water
constexpr double kFromGlassM = 24.5;  // or from the edge of a window: behind the promenade
constexpr double kPathClearM = 2.6;   // trunks keep this far from the middle of the shore path

/// Picks one of a few species by weight, from a draw in [0, 1).
struct Share
{
    TreeSpecies species = TreeSpecies::BROADLEAF;
    double      weight  = 1.0;
};

template <std::size_t N>
TreeSpecies choose(const std::array<Share, N>& shares, double draw)
{
    double total = 0.0;
    for (const Share& share : shares)
    {
        total += share.weight;
    }
    double at = draw * total;
    for (const Share& share : shares)
    {
        at -= share.weight;
        if (at < 0.0)
        {
            return share.species;
        }
    }
    return shares.back().species;
}

/// Heights in metres of a grown tree of each species in the open, shortest and tallest.
constexpr std::array<Vec2d, kTreeSpeciesCount> kGrown{
    {Vec2d(13.0, 21.0), Vec2d(16.0, 29.0), Vec2d(18.0, 26.0), Vec2d(11.0, 18.0), Vec2d(7.0, 12.5),
     Vec2d(9.0, 16.0), Vec2d(14.0, 23.0), Vec2d(1.3, 3.6)}};

}  // namespace

Vec2d landCoverAt(const TerrainGrid& grid, double column, double row)
{
    const double c  = column / 2.0;
    const double r  = std::clamp(row / 2.0, 0.0, static_cast<double>(grid.coverRows - 1));
    const auto   c0 = static_cast<std::int64_t>(std::floor(c));
    const auto   r0 = static_cast<std::int64_t>(std::floor(r));
    const double fc = c - static_cast<double>(c0);
    const double fr = r - static_cast<double>(r0);
    const auto   at = [&](std::int64_t cc, std::int64_t rr) {
        const auto columns = static_cast<std::int64_t>(grid.coverColumns);
        const auto x       = static_cast<std::size_t>(((cc % columns) + columns) % columns);
        const auto y       = static_cast<std::size_t>(
            std::clamp<std::int64_t>(rr, 0, static_cast<std::int64_t>(grid.coverRows) - 1));
        const std::size_t i = ((y * grid.coverColumns) + x) * 4;
        return Vec2d(grid.cover[i], grid.cover[i + 1]) / 255.0;
    };
    return glm::mix(glm::mix(at(c0, r0), at(c0 + 1, r0), fc),
                    glm::mix(at(c0, r0 + 1), at(c0 + 1, r0 + 1), fc), fr);
}

GroundSpot groundSpot(const TerrainGrid& grid, double column, double row)
{
    // The profile between the grid's rows, not the nearest row's: trees are not planted in ranks,
    // and a tree on a slope stands on the ground that is drawn under it.
    const auto   last    = static_cast<double>(grid.layout.cells);
    const double at      = std::clamp(row, 0.0, last);
    const auto   below   = static_cast<std::size_t>(std::min(std::floor(at), last - 1.0));
    const Vec4d  profile = glm::mix(Vec4d(grid.profile[below]), Vec4d(grid.profile[below + 1]),
                                    at - static_cast<double>(below));
    GroundSpot   spot;
    spot.z              = profile.x;
    spot.theta          = grid.layout.theta(column);
    spot.height         = grid.heightAt(column, at);
    spot.water          = grid.waterLevelAtRow(static_cast<std::uint32_t>(at));
    const double radius = profile.y - spot.height;
    spot.position = Vec3d(radius * std::cos(spot.theta), radius * std::sin(spot.theta), profile.x);
    const double around =
        (grid.heightAt(column + 1.0, at) - grid.heightAt(column - 1.0, at)) /
        (2.0 * grid.layout.cellArcM * std::max(profile.y, 1.0) / grid.layout.radiusM);
    const double along = (grid.heightAt(column, at + 1.0) - grid.heightAt(column, at - 1.0)) /
                         (2.0 * grid.layout.cellU);
    spot.slope         = std::hypot(around, along);
    return spot;
}

struct Woodland::Site
{
    GroundSpot ground;
    double     column = 0.0;
    double     row    = 0.0;
    double     woods  = 0.0;  // the land-cover map's
    double     wet    = 0.0;
    double     shore  = 0.0;  // metres to the nearest water
};

Woodland::Woodland(const HabitatGeometry& geometry, const TerrainGrid& grid)
  : geometry_(&geometry), grid_(&grid), noise_(hashSeed(geometry.spec().terrain.seed, 0x300D))
{
    for (const GladeSpec& glade : geometry.spec().terrain.glades)
    {
        const SurfaceSpot spot =
            geometry.band(glade.band).toSurface(Vec2d(glade.acrossM, glade.alongM));
        glades_.push_back(
            {.centre = geometry.surfacePoint(spot.z, spot.theta), .radiusM = glade.radiusM});
    }
}

double Woodland::noise(const Vec3d& p, double sizeM, double offset) const
{
    return noise_.sample((p / sizeM) + Vec3d(offset));
}

bool Woodland::inGlade(const Vec3d& p) const
{
    return std::ranges::any_of(glades_, [&](const Clearing& glade) {
        return glm::distance(glade.centre, p) < glade.radiusM;
    });
}

std::optional<Woodland::Growth> Woodland::growthAt(double column, double row,
                                                   SplitMix64& random) const
{
    Site site;
    site.column = column;
    site.row    = row;
    site.ground = groundSpot(*grid_, column, row);
    if (site.ground.height < site.ground.water + kDryM || site.ground.slope > kSteepest ||
        site.ground.z < geometry_->floorZMin() || site.ground.z > geometry_->floorZMax() ||
        geometry_->distanceToWindow(site.ground.z, site.ground.theta, geometry_->radius()) <
            std::min(kFromGlassM, geometry_->windowWalkwayM() - 1.0) ||
        inGlade(site.ground.position))
    {
        return std::nullopt;
    }
    const Vec2d cover = landCoverAt(*grid_, column, row);
    site.woods        = cover.x;
    site.wet          = cover.y;
    site.shore = geometry_->landscape().shoreDistance(site.ground.z, site.ground.theta, 60.0);
    if (site.shore < 44.0)
    {
        return byWater(site, random);
    }
    // The edge of the woods wanders between the trees, so it is never a drawn line.
    const double ragged = 0.10 * noise(site.ground.position, 24.0, 3.1);
    if (site.woods + ragged > 0.24)
    {
        return inWoods(site, random);
    }
    return onFields(site, random);
}

std::optional<Woodland::Growth> Woodland::inWoods(const Site& site, SplitMix64& random) const
{
    const Vec3d& p      = site.ground.position;
    const double depth  = glm::smoothstep(0.26, 0.62, site.woods);  // 0 at the edge, 1 inside
    const double stand  = noise(p, 270.0, 11.0);                    // what grows here
    const double age    = noise(p, 165.0, 23.0);                    // and how old it is
    const double glade  = glm::smoothstep(0.48, 0.60, noise(p, 105.0, 37.0));
    const double pick   = random.uniform();
    const double kind   = random.uniform();
    const double size   = random.uniform();
    const double bushes = random.uniform();
    Growth       growth{.position = p};

    // Thorn and hazel round the edges of the woods and of the glades, thinning out inside.
    const double rim = std::max(1.0 - std::abs((depth * 2.0) - 0.55), glade * (1.0 - glade) * 4.0);
    if (bushes < 0.55 * std::clamp(rim, 0.0, 1.0))
    {
        const bool small = pick < 0.80;
        growth.species   = small ? TreeSpecies::BUSH : TreeSpecies::BIRCH;
        growth.heightM   = small ? glm::mix(1.5, 4.0, size) : glm::mix(6.0, 11.0, size);
        return growth;
    }
    const bool  dry     = site.ground.slope > 0.38 || site.ground.height > 95.0;
    const bool  spruces = stand > 0.16 || (site.ground.height > 70.0 && stand > -0.10);
    const bool  birches = stand < -0.52;
    double      chance  = 0.0;
    TreeSpecies species = TreeSpecies::BROADLEAF;
    if (dry && kind < 0.55)
    {
        species = TreeSpecies::PINE;
        chance  = 0.60;
    }
    else if (spruces)
    {
        species = choose(std::array{Share{.species = TreeSpecies::CONIFER, .weight = 0.88},
                                    Share{.species = TreeSpecies::PINE, .weight = 0.07},
                                    Share{.species = TreeSpecies::BIRCH, .weight = 0.05}},
                         kind);
        chance  = 0.92;
    }
    else if (birches)
    {
        species = choose(std::array{Share{.species = TreeSpecies::BIRCH, .weight = 0.62},
                                    Share{.species = TreeSpecies::PINE, .weight = 0.24},
                                    Share{.species = TreeSpecies::BROADLEAF, .weight = 0.14}},
                         kind);
        chance  = 0.66;
    }
    else
    {
        species = choose(std::array{Share{.species = TreeSpecies::BROADLEAF, .weight = 0.80},
                                    Share{.species = TreeSpecies::BIRCH, .weight = 0.07},
                                    Share{.species = TreeSpecies::CONIFER, .weight = 0.10},
                                    Share{.species = TreeSpecies::PINE, .weight = 0.03}},
                         kind);
        chance  = 0.62;
    }
    if (pick >= chance * glm::mix(0.45, 1.0, depth) * (1.0 - (0.93 * glade)))
    {
        return std::nullopt;
    }
    const Vec2d  range = kGrown.at(static_cast<std::size_t>(species));
    const double grown = glm::mix(0.72, 1.06, glm::smoothstep(-0.6, 0.6, age));
    growth.species     = species;
    growth.heightM     = glm::mix(range.x, range.y, size) * grown * glm::mix(0.72, 1.0, depth);
    return growth;
}

std::optional<Woodland::Growth> Woodland::byWater(const Site& site, SplitMix64& random) const
{
    const Vec3d& p        = site.ground.position;
    const double pick     = random.uniform();
    const double kind     = random.uniform();
    const double size     = random.uniform();
    const double groups   = noise(p, 62.0, 51.0);  // where the shore is grown over and where open
    const double fromPath = std::abs(site.shore - kShorePathM);
    if (site.shore < 1.6 || fromPath < kPathClearM)
    {
        return std::nullopt;
    }
    Growth growth{.position = p};
    double chance = 0.0;
    if (site.shore < kShorePathM)
    {
        // Between the path and the water: willow and alder with their feet in it.
        growth.species = choose(std::array{Share{.species = TreeSpecies::WILLOW, .weight = 0.36},
                                           Share{.species = TreeSpecies::ALDER, .weight = 0.30},
                                           Share{.species = TreeSpecies::BUSH, .weight = 0.34}},
                                kind);
        chance         = groups > 0.12 ? 0.50 : 0.012;
    }
    else
    {
        const double rows = noise(p, 190.0, 67.0);
        if (rows > 0.42 && site.shore < 19.0)
        {
            growth.species = TreeSpecies::POPLAR;  // planted in a line along the path
            chance         = 0.55;
        }
        else
        {
            growth.species =
                choose(std::array{Share{.species = TreeSpecies::BIRCH, .weight = 0.32},
                                  Share{.species = TreeSpecies::ALDER, .weight = 0.26},
                                  Share{.species = TreeSpecies::BROADLEAF, .weight = 0.16},
                                  Share{.species = TreeSpecies::BUSH, .weight = 0.26}},
                       kind);
            chance = groups > 0.02 ? glm::mix(0.34, 0.20, (site.shore - 12.0) / 32.0) : 0.014;
        }
        chance = std::max(chance, 0.5 * glm::smoothstep(0.3, 0.7, site.woods));
    }
    if (pick >= chance)
    {
        return std::nullopt;
    }
    const Vec2d range = kGrown.at(static_cast<std::size_t>(growth.species));
    growth.heightM    = glm::mix(range.x, range.y, size) * 0.94;
    return growth;
}

std::optional<Woodland::Growth> Woodland::onHedge(const Site& site, const FieldSpot& field,
                                                  const Lot& lot) const
{
    // Every hedge has its own ways: some are gone, some clipped, some grown up into trees.
    SplitMix64   own(hashSeed(0x4ED6E, static_cast<std::uint64_t>(field.edgeKey)));
    const double fate = own.uniform();
    const double gaps = noise(site.ground.position, 48.0, 83.0);
    if (fate < 0.22 || gaps > 0.45)
    {
        return std::nullopt;
    }
    double trees = 0.05;
    if (fate > 0.50)
    {
        trees = fate > 0.80 ? 0.55 : 0.16;
    }
    const bool tall = lot.kind < trees;
    if (lot.pick > (tall ? 0.85 : 0.72))
    {
        return std::nullopt;
    }
    Growth growth{.species = TreeSpecies::BUSH, .position = beside(site, field.toEdge)};
    if (tall)
    {
        growth.species = choose(std::array{Share{.species = TreeSpecies::BROADLEAF, .weight = 0.62},
                                           Share{.species = TreeSpecies::BIRCH, .weight = 0.20},
                                           Share{.species = TreeSpecies::POPLAR, .weight = 0.18}},
                                own.uniform());
    }
    const Vec2d range = kGrown.at(static_cast<std::size_t>(growth.species));
    growth.heightM    = glm::mix(range.x, range.y, lot.size) * (tall ? 0.80 : 0.95);
    return growth;
}

std::optional<Woodland::Growth> Woodland::inOrchard(const Site& site, const FieldSpot& field,
                                                    const Lot& lot) const
{
    // Fruit trees in rows, a little closer along them than between.
    constexpr double kRowM   = 7.6;
    const Vec2d      nearest = glm::round(field.inField / kRowM) * kRowM;
    const Vec2d      shift   = nearest - field.inField;
    // Several candidates lie near some places in the rows and none near others: only one that is
    // already close plants its tree.
    if (std::abs(shift.x) > 0.5 * kSpacingM || std::abs(shift.y) > 0.5 * kSpacingM ||
        lot.pick > 0.93)
    {
        return std::nullopt;
    }
    return Growth{.species  = TreeSpecies::BROADLEAF,
                  .heightM  = glm::mix(4.0, 5.6, lot.size),
                  .position = beside(site, shift)};
}

Vec3d Woodland::beside(const Site& site, const Vec2d& metres) const
{
    const TerrainGridLayout& layout = grid_->layout;
    return groundSpot(*grid_, site.column + (metres.x / layout.cellArcM),
                      site.row + (metres.y / layout.cellU))
        .position;
}

std::optional<Woodland::Growth> Woodland::onFields(const Site& site, SplitMix64& random) const
{
    Lot lot;
    lot.pick = random.uniform();
    lot.kind = random.uniform();
    lot.size = random.uniform();

    const TerrainGridLayout& layout = grid_->layout;
    const double             round  = 2.0 * kPi * layout.radiusM;
    const Vec2d              uv(site.ground.theta * layout.radiusM, site.row * layout.cellU);
    const FieldSpot          field  = fieldAt(uv, site.ground.position, round);
    const bool               meadow = site.wet > 0.42;  // unploughed: no fields are painted there
    const double             toEdge = glm::length(field.toEdge);
    if (!meadow && toEdge < 0.5 * kSpacingM)
    {
        return onHedge(site, field, lot);
    }
    if (!meadow && isOrchard(field.pick) && toEdge > 9.0 && site.ground.slope < 0.35)
    {
        return inOrchard(site, field, lot);
    }
    // An old tree left standing alone, more of them in the meadows than on ploughed land.
    if (lot.pick < (meadow ? 0.0055 : 0.0016))
    {
        const TreeSpecies species = lot.kind < 0.80 ? TreeSpecies::BROADLEAF : TreeSpecies::BIRCH;
        const Vec2d       range   = kGrown.at(static_cast<std::size_t>(species));
        return Growth{.species  = species,
                      .heightM  = glm::mix(range.x, range.y, lot.size),
                      .position = site.ground.position};
    }
    if (lot.pick > (meadow ? 0.988 : 0.998))
    {
        return Growth{.species  = TreeSpecies::BUSH,
                      .heightM  = glm::mix(1.2, 3.0, lot.size),
                      .position = site.ground.position};
    }
    return std::nullopt;
}

}  // namespace StarshipSimulator
