#pragma once

#include "StarshipSimulator/core/math.h"

// The patchwork of fields painted on land that runs round the axis, worked out here too so that
// hedges and orchards can be planted on it. valleyAlbedo in shaders/include/terrain_colors.glsl
// paints it: the two must agree, down to the hash and the noise (all in single precision, as
// there).
namespace StarshipSimulator
{

/// Which field a place lies in and where in it.
struct FieldSpot
{
    float pick = 0.0F;   // which crop the field grows (cropColor), 0..1
    Vec2d toEdge{0.0};   // from the place to the nearest field edge: metres (around, along)
    int   edgeKey = 0;   // names that edge, or the row of the grid it belongs to
    Vec2d inField{0.0};  // metres from the field's own corner
};

/// `uv` is the place on the unrolled floor (metres around the axis and along the profile, as the
/// landscape shader has it), `p` the same place in the habitat's frame, `roundM` the way round.
[[nodiscard]] FieldSpot fieldAt(const Vec2d& uv, const Vec3d& p, double roundM);

/// Whether the shader paints an orchard on a field with this pick.
[[nodiscard]] constexpr bool isOrchard(float pick)
{
    return pick >= 0.84F;
}

}  // namespace StarshipSimulator
