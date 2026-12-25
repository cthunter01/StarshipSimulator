#pragma once

#include <cstddef>
#include <optional>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/town_plan.h"

// The towns of drawn worlds (a habitat file with towns of its own, SettlementSpec::towns): built
// the way hill towns by Alpine lakes are. The streets run along the contours, one above another;
// the houses stand along them with their gables to the valley, dug into the slope on one side and
// carried out over it on foundations on the other; stone walls hold up the streets, the gardens and
// the terrace of the square; steps and steep lanes join it all together. On level ground the same
// rules give a village of gently curving lanes.
namespace StarshipSimulator::planning
{

/// Where a town is to be built.
struct HillTownSite
{
    FloorPlane plane;                // centred on the middle of its main street
    int        valley = 0;           // the band of land it is on
    Vec2d      along{0.0, 1.0};      // the main street's direction on the plan
    double     halfLengthM = 160.0;  // along that street
    double     halfWidthM  = 90.0;
    bool       drawn       = true;  // put here, landing and all, by the habitat's file
    bool       landmark = false;  // the town the view is composed round: a church with a tall spire
    std::optional<Vec2d> landing;  // on the plan: where its boats lie
};

/// A town, and what its ground looks like.
struct HillTown
{
    TownPlan  plan;
    GroundMap ground;
    double    radiusM = 0.0;
};

/// Lays out a town and moves the ground it stands on (`ground`, which is the site's own terrain
/// grid). Nothing when hardly anything can be built there.
[[nodiscard]] std::optional<HillTown> buildHillTown(const Site& site, const HillTownSite& town,
                                                    const KeepClear& keepClear, TerrainGrid& ground,
                                                    std::size_t index, SplitMix64& random);

/// Finishes a farm's building (planned as ever) in the drawn worlds' style.
void finishFarm(Building& building, const GroundCheck& check);

}  // namespace StarshipSimulator::planning
