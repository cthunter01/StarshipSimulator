#pragma once

#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/MeshWriter.h"
#include "StarshipSimulator/core/procgen/transit.h"

// The platforms of a drawn railway: an edge that follows the track, a station house or a shelter,
// lamps, benches, a clock and the name on its boards.
namespace StarshipSimulator
{

/// How far apart a platform's lamps stand; the shader lights the paving under them.
inline constexpr double kPlatformLampM = 14.0;

void addPlatform(MeshWriter& mesh, const TramLine& line, const RailPlatform& platform);

/// The platform's slab and what stands on it, to walk on and into.
void addPlatformColliders(StaticColliders& colliders, const TramLine& line,
                          const RailPlatform& platform);

/// Writes a line of capitals as strokes on a board, its middle at `centre`; `right` and `up` lie in
/// the board and `height` is that of a letter. Returns how wide it is. Letters it does not know
/// leave a gap.
double addLettering(MeshWriter& mesh, const std::string& text, const Vec3d& centre,
                    const Vec3d& right, const Vec3d& up, double height, std::uint32_t material);

}  // namespace StarshipSimulator
