#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "StarshipSimulator/core/math.h"

// The sprays of leaves that near trees are dressed in: a small set of pictures drawn at start-up,
// leaf by leaf and needle by needle, so the program ships no images.
namespace StarshipSimulator
{

/// The kinds of spray in the atlas, two drawings of each side by side.
enum class LeafSpray : std::uint8_t
{
    OAK,     // lobed leaves, crowded at the ends of short twigs
    BIRCH,   // small pointed leaves strung along drooping twigs
    WILLOW,  // long narrow leaves hanging from long twigs
    SPRUCE,  // a flat branch of needled shoots
    PINE,    // tufts of long needles
    POPLAR,  // round leaves standing off the twig
    ALDER,   // blunt round leaves
    BUSH,    // small leaves on a tangle of twigs
};
inline constexpr std::size_t kLeafSprayCount = 8;
inline constexpr std::size_t kSprayDrawings  = 2;

/// The atlas: kLeafTilesAcross x kLeafTilesAcross square tiles, RGBA8 with its own mip chain.
///
/// R: 0 for twigs, else how light this leaf is, from 0.25 to 1; G, B: how the leaf's face leans
/// across and along the spray (0.5: flat); A: coverage. Every mip covers as much of its tile at the
/// 0.5 threshold as the first, so a tree neither thins out nor fills in with distance.
struct LeafAtlas
{
    std::uint32_t                          size = 0;  // texels along each side of the first mip
    std::vector<std::vector<std::uint8_t>> mips;
};
inline constexpr std::uint32_t kLeafTilesAcross = 4;

/// Draws the atlas with tiles of `tileSize` texels (a power of two). Deterministic.
[[nodiscard]] LeafAtlas makeLeafAtlas(std::uint32_t tileSize = 512, unsigned threads = 0);

/// The top left corner of a spray's drawing in the atlas, and its side (texture coordinates). The
/// twig comes in at the middle of the bottom edge (v = corner + side) and grows to the top.
struct LeafTile
{
    Vec2d  corner{0.0};
    double side = 0.0;
};
[[nodiscard]] LeafTile leafTile(LeafSpray spray, std::size_t drawing);

}  // namespace StarshipSimulator
