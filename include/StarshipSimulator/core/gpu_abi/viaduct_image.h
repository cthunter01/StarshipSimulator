#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/transit.h"

// What the water knows of a railway's viaducts, so that they and the train on them can be mirrored
// in it while they are out of view (shaders/include/viaduct.glsl): the water marches the picture
// for everything that is in it, and has only this for what is not. A viaduct is a wall with round
// arches standing along a gentle curve, so its curve is all there is to store: for each, a row of a
// small floating-point texture.
//
// A row lies in the bridge's own straight frame: x along the chord from one end to the other, y up
// at its middle, z to the side. The first kViaductHeader texels:
//   0: the frame's origin, on the rail head at the middle; w: half the length the samples span (m)
//   1, 2, 3: its x, y and z axes; w: from pier to pier (m), the bridge's length, half a train's
//   4..7: spare
// Then kViaductSamples texels evenly spaced along x: the track's z and y there, how far along it
// is from the bridge's first abutment (m), and dz/dx. Then as many again for its dy/dx: on a small
// cylinder the piers at the ends lean well away from those in the middle.
namespace StarshipSimulator::gpu
{

inline constexpr std::uint32_t kViaductHeader  = 8;
inline constexpr std::uint32_t kViaductSamples = 128;
inline constexpr std::uint32_t kViaductWidth   = kViaductHeader + (2 * kViaductSamples);
/// How far the samples run on past the abutments, for a train is seen over the banks too: at least
/// so far, and at most so far where the track goes on much the way the bridge does. Where it soon
/// turns away, on a small cylinder, its place along the chord would no longer tell where it is.
inline constexpr double kViaductRunOnM        = 45.0;
inline constexpr double kViaductLongestRunOnM = 130.0;

/// Which bridge a row is.
struct ViaductRow
{
    std::size_t line     = 0;
    double      fromM    = 0.0;  // along the line
    double      lineM    = 0.0;  // how long the line is
    Vec3d       middle   = Vec3d(0.0);
    double      reachM   = 0.0;  // how far from its middle it stretches
    std::size_t carCount = 0;    // of a train on it
};

struct ViaductImage
{
    std::vector<ViaductRow> rows;
    std::vector<Vec4f>      texels;  // kViaductWidth to a row
};

[[nodiscard]] ViaductImage imageViaducts(const std::vector<TramLine>& lines);

/// What the water reflects at a camera: the nearest viaduct's row and where the train nearest to
/// it is (the middle of the train, metres along from the first abutment). Row -1: none near enough.
struct ViaductView
{
    float row    = -1.0F;
    float trainM = 1.0e6F;
};
[[nodiscard]] ViaductView viaductFor(const ViaductImage& image, const Vec3d& camera,
                                     std::span<const Tram> trams);

}  // namespace StarshipSimulator::gpu
