#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/trees.h"

// The trees one can walk up to: a trunk and boughs grown toward the crown's clumps of foliage, and
// the foliage itself as many small cards, each a spray of leaves from the leaf atlas.
//
// One model serves every distance. Its cards and its boughs are listed most important first, so a
// tree farther away draws only the front of each list; the shader grows what is left to fill the
// same crown and shrinks the next ones away to nothing before they are dropped, and nothing pops.
namespace StarshipSimulator
{

/// Different trees of each species, so that neighbours do not match.
inline constexpr std::size_t kTreeVariants = 3;

/// A vertex of a tree model, in a frame one unit tall with the foot of the trunk at the origin and
/// +Y up. Must match the vertex inputs of shaders/tree.vert.
struct TreeVertex
{
    Vec3f position{0.0F};
    // What the vertex shrinks to: the middle of its card, or of its bough at that point.
    Vec3f anchor{0.0F};
    // Leaves: the way the crown faces here (softer than the card's own face), and w = 1. Bark: its
    // surface, and w = 0.
    std::array<std::int8_t, 4> normal{};
    // The card's texture axes, u and up the spray; on a bough, `along` runs up it.
    std::array<std::int8_t, 4> across{};
    std::array<std::int8_t, 4> along{};
    // Leaves: in the atlas. Bark: the bough's radius here and the distance along it.
    Vec2f uv{0.0F};
    // How soon it is dropped with distance (0: last); how open to the sky it is (0: buried in the
    // crown); a phase of its own for the wind; how freely the wind moves it.
    std::array<std::uint8_t, 4> traits{};
};
static_assert(sizeof(TreeVertex) == 48, "TreeVertex must match the GPU vertex input description");

/// The crown as a simple solid, for trees too far away to have branches: an ellipsoid, or (taper 1)
/// a cone. Heights and radii are shares of the tree's height.
struct TreeCrown
{
    double middle     = 0.6;
    double halfHeight = 0.35;
    double radius     = 0.3;
    double taper      = 0.0;
};

struct TreeModel
{
    std::vector<TreeVertex>    vertices;
    std::vector<std::uint32_t> wood;      // triangles, thickest boughs first
    std::vector<std::uint32_t> leaves;    // two triangles per card, most important card first
    std::size_t                stem = 0;  // of the wood's indices, the first that are the stem
    TreeCrown                  crown;

    [[nodiscard]] std::size_t cardCount() const { return leaves.size() / 6; }
};

/// Grows one of the kTreeVariants models of a species. Deterministic.
[[nodiscard]] TreeModel growTree(TreeSpecies species, std::size_t variant);

/// Which of the variants a planted tree is, from its packed word.
[[nodiscard]] std::size_t treeVariant(std::uint32_t packed);

/// The share of a model's cards drawn for a tree at `distanceM` (as seen through a 50 degree lens
/// on a 1080-line picture): all of them up close, then fewer. shaders/include/tree.glsl has the
/// same rule.
[[nodiscard]] double treeCardShare(double distanceM);

/// The order in which trees are left out with distance, 0..1 (treeRank in tree.glsl).
[[nodiscard]] float treeRank(std::uint32_t packed);
/// Trees with a rank below this are drawn at a distance, all of them up to `allToM`; those left
/// cover as much as they all did (treesKept in tree.glsl).
[[nodiscard]] double treesKept(double seenM, double allToM);
/// The share of its boughs (by triangles, thickest first) drawn there.
[[nodiscard]] double treeWoodShare(double distanceM);

}  // namespace StarshipSimulator
