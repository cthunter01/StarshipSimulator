#pragma once

#include <cstdint>
#include <vector>

#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/core/procgen/mesh.h"

namespace StarshipSimulator
{

/// What a part of a plant is made of: Vertex::material, coloured in shaders/plant.vert.
namespace cover_material
{
inline constexpr std::uint32_t kStem     = 0;
inline constexpr std::uint32_t kLeaf     = 1;
inline constexpr std::uint32_t kPlume    = 2;  // a reed's flower head
inline constexpr std::uint32_t kCob      = 3;  // a bulrush's
inline constexpr std::uint32_t kPetal    = 4;  // coloured by the kind of flower
inline constexpr std::uint32_t kHeart    = 5;  // of a daisy
inline constexpr std::uint32_t kSeed     = 6;  // grass gone to seed
inline constexpr std::uint32_t kFrond    = 7;
inline constexpr std::uint32_t kBroad    = 8;  // big soft leaves
inline constexpr std::uint32_t kDeadLeaf = 9;
}  // namespace cover_material

/// A plant's mesh: +Y up, its foot at the origin, about one unit high (fallen leaves: about one
/// across), for a kind, one of its variants (CoverRecipe::variants) and a detail level (0 the
/// finest). uv.x is how far from its stem a point is, for fluttering; uv.y how far up it is.
/// Leaves are single sheets, seen from both sides. Deterministic.
[[nodiscard]] CpuMesh makePlantMesh(CoverKind kind, std::uint32_t variant, std::uint32_t detail);

/// A stone about one unit across, centred on the origin: a ball beaten out of shape and broken
/// along a few planes, the more so the bigger the kind of stone. Its triangles face outward.
[[nodiscard]] CpuMesh makeStoneMesh(CoverKind kind, std::uint32_t variant, std::uint32_t detail);

/// A bleached piece of a tree washed ashore, about one unit long along X, lying on y = 0.
[[nodiscard]] CpuMesh makeDriftwoodMesh(std::uint32_t variant, std::uint32_t detail);

/// The triangles of a tuft of `blades` blades of grass of `segments` segments each: a blade has
/// 2 * segments + 1 vertices, in pairs up from the foot with its tip last (shaders/grass.vert
/// works out where they are).
inline constexpr std::uint32_t        kBladesPerTuft = 10;
[[nodiscard]] constexpr std::uint32_t bladeSegments(std::uint32_t detail)
{
    return detail == 0 ? 4 : (detail == 1 ? 2 : 1);
}
[[nodiscard]] std::vector<std::uint32_t> makeTuftIndices(std::uint32_t blades,
                                                         std::uint32_t segments);

}  // namespace StarshipSimulator
