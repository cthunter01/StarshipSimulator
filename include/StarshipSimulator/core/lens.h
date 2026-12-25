#pragma once

#include <cstdint>
#include <vector>

#include "StarshipSimulator/core/math.h"

// The camera as a photographer knows it. A view's angle is given as the focal length that sees the
// same corner to corner on 35 mm film (36 x 24 mm), whatever the shape of the picture.
namespace StarshipSimulator
{

/// The focal lengths photo mode offers (mm): as wide as a fisheye's edge, and a long telephoto.
inline constexpr double kShortestLensMm = 10.0;
inline constexpr double kLongestLensMm  = 800.0;

/// The 35 mm equivalent focal length of a vertical field of view, for a picture `aspect` times as
/// wide as it is high.
[[nodiscard]] double focalLengthMm(double verticalFovDeg, double aspect);
/// And back again.
[[nodiscard]] double verticalFovDeg(double focalLengthMm, double aspect);

/// Where in a pixel (from -0.5 to 0.5 each way, from its middle) each of `count` exposures of one
/// picture looks, spread evenly. One alone looks through the middle.
[[nodiscard]] std::vector<Vec2d> subpixelOffsets(int count);

}  // namespace StarshipSimulator
