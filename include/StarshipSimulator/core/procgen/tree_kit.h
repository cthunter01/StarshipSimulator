#pragma once

#include <array>

#include "StarshipSimulator/core/procgen/leaf_atlas.h"
#include "StarshipSimulator/core/procgen/tree_models.h"
#include "StarshipSimulator/core/procgen/trees.h"

namespace StarshipSimulator
{

/// Everything the near trees are drawn from: a few models of each species and the leaves they wear.
/// The same for every habitat.
struct TreeKit
{
    std::array<std::array<TreeModel, kTreeVariants>, kTreeSpeciesCount> models;
    LeafAtlas                                                           leaves;
};

/// The kit, made on all cores the first time it is asked for (a fifth of a second).
[[nodiscard]] const TreeKit& treeKit();

}  // namespace StarshipSimulator
