#include "StarshipSimulator/core/lens.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "StarshipSimulator/core/math.h"

namespace StarshipSimulator
{

namespace
{

/// Half the diagonal of a frame of 35 mm film (mm).
const double kHalfDiagonalMm = 0.5 * std::hypot(36.0, 24.0);

/// How much longer a picture's diagonal is than its height.
double diagonalOverHeight(double aspect)
{
    return std::hypot(1.0, std::max(aspect, 1e-3));
}

/// The digits of `index` in `base`, mirrored behind the point: the Halton sequence, which fills a
/// square evenly however many points of it are taken.
double halton(int index, int base)
{
    double value    = 0.0;
    double fraction = 1.0;
    for (int rest = index; rest > 0; rest /= base)
    {
        fraction /= base;
        value += fraction * (rest % base);
    }
    return value;
}

}  // namespace

double focalLengthMm(double verticalFovDeg, double aspect)
{
    const double half = std::tan(0.5 * degreesToRadians(std::clamp(verticalFovDeg, 0.01, 179.0)));
    return kHalfDiagonalMm / (half * diagonalOverHeight(aspect));
}

double verticalFovDeg(double focalLengthMm, double aspect)
{
    const double half =
        kHalfDiagonalMm / (std::max(focalLengthMm, 0.1) * diagonalOverHeight(aspect));
    return radiansToDegrees(2.0 * std::atan(half));
}

std::vector<Vec2d> subpixelOffsets(int count)
{
    if (count <= 1)
    {
        return {Vec2d(0.0)};
    }
    // Each exposure's own samples already spread over the pixel, so together they would reach well
    // into the next ones and blur the picture: they look a little less far apart.
    constexpr double   kSpread = 0.75;
    std::vector<Vec2d> offsets;
    Vec2d              sum(0.0);
    for (int i = 1; i <= count; ++i)
    {
        offsets.push_back(Vec2d(halton(i, 2) - 0.5, halton(i, 3) - 0.5) * kSpread);
        sum += offsets.back();
    }
    // Their middle is the pixel's, so the picture does not shift against the view it was taken of.
    for (Vec2d& offset : offsets)
    {
        offset -= sum / static_cast<double>(count);
    }
    return offsets;
}

}  // namespace StarshipSimulator
