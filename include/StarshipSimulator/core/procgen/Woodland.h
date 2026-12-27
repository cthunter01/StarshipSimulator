#pragma once

#include <optional>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/SimplexNoise.h"
#include "StarshipSimulator/core/procgen/field_pattern.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/trees.h"

namespace StarshipSimulator
{

/// Land cover at fractional grid coordinates: (woods, wetness), 0..1.
[[nodiscard]] Vec2d landCoverAt(const TerrainGrid& grid, double column, double row);

/// A place on the terrain grid, as the planting sees it.
struct GroundSpot
{
    double z     = 0.0;
    double theta = 0.0;
    Vec3d  position{0.0};  // on the ground, habitat frame
    double height = 0.0;   // of the ground over the floor's datum
    double slope  = 0.0;   // tangent
    double water  = 0.0;   // the water's surface there, measured like the height
};
[[nodiscard]] GroundSpot groundSpot(const TerrainGrid& grid, double column, double row);

/// What grows where on land whose lakes are drawn by hand: woods in stands of a kind and an age,
/// with glades in them and thickets round their edges; willow, alder and birch in groups along the
/// shores, with open stretches between and the shore path left clear; hedges and orchards on the
/// painted fields; and a few old trees alone in the meadows.
class Woodland
{
public:
    Woodland(const HabitatGeometry& geometry, const TerrainGrid& grid);

    /// One tree to plant.
    struct Growth
    {
        TreeSpecies species = TreeSpecies::BROADLEAF;
        double      heightM = 15.0;
        Vec3d       position{0.0};  // habitat frame
    };
    /// What grows at a candidate spot, if anything. `random` is the tile's own; the number of draws
    /// varies from spot to spot.
    [[nodiscard]] std::optional<Growth> growthAt(double column, double row,
                                                 SplitMix64& random) const;

    /// Between candidate spots (m).
    static constexpr double kSpacingM = 6.4;

private:
    /// What a spot is like, for the rules below.
    struct Site;

    [[nodiscard]] std::optional<Growth> inWoods(const Site& site, SplitMix64& random) const;
    [[nodiscard]] std::optional<Growth> byWater(const Site& site, SplitMix64& random) const;
    [[nodiscard]] std::optional<Growth> onFields(const Site& site, SplitMix64& random) const;
    /// What was drawn for a spot on the fields, each 0 to 1.
    struct Lot
    {
        double pick = 0.0;  // whether anything grows
        double kind = 0.0;
        double size = 0.0;
    };
    [[nodiscard]] std::optional<Growth> onHedge(const Site& site, const FieldSpot& field,
                                                const Lot& lot) const;
    [[nodiscard]] std::optional<Growth> inOrchard(const Site& site, const FieldSpot& field,
                                                  const Lot& lot) const;
    /// The ground this far round and along from a spot: on a hedge's line, or in an orchard's rows.
    [[nodiscard]] Vec3d  beside(const Site& site, const Vec2d& metres) const;
    [[nodiscard]] double noise(const Vec3d& p, double sizeM, double offset) const;
    [[nodiscard]] bool   inGlade(const Vec3d& p) const;

    const HabitatGeometry* geometry_;
    const TerrainGrid*     grid_;
    SimplexNoise           noise_;
    std::vector<Clearing>  glades_;
};

}  // namespace StarshipSimulator
