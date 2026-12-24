#include "StarshipSimulator/core/procgen/field_pattern.h"

#include <algorithm>
#include <cmath>

#include "StarshipSimulator/core/math.h"

namespace StarshipSimulator
{

namespace
{

// hash12, hash13, valueNoise3 and fbm3 of shaders/include/noise.glsl.

float hash12(const Vec2f& p)
{
    Vec3f p3 = glm::fract(Vec3f(p.x, p.y, p.x) * 0.1031F);
    p3 += glm::dot(p3, Vec3f(p3.y, p3.z, p3.x) + 33.33F);
    return glm::fract((p3.x + p3.y) * p3.z);
}

float hash13(const Vec3f& p)
{
    Vec3f p3 = glm::fract(p * 0.1031F);
    p3 += glm::dot(p3, Vec3f(p3.z, p3.y, p3.x) + 31.32F);
    return glm::fract((p3.x + p3.y) * p3.z);
}

float valueNoise3(const Vec3f& p)
{
    const Vec3f i  = glm::floor(p);
    const Vec3f f  = glm::fract(p);
    const Vec3f u  = f * f * (3.0F - (2.0F * f));
    const auto  at = [&](float x, float y, float z) { return hash13(i + Vec3f(x, y, z)); };
    const float a  = glm::mix(at(0, 0, 0), at(1, 0, 0), u.x);
    const float b  = glm::mix(at(0, 1, 0), at(1, 1, 0), u.x);
    const float c  = glm::mix(at(0, 0, 1), at(1, 0, 1), u.x);
    const float d  = glm::mix(at(0, 1, 1), at(1, 1, 1), u.x);
    return glm::mix(glm::mix(a, b, u.y), glm::mix(c, d, u.y), u.z);
}

float fbm3(Vec3f p)
{
    float sum       = 0.0F;
    float amplitude = 0.5F;
    for (int i = 0; i < 4; ++i)
    {
        sum += amplitude * valueNoise3(p);
        p = (p * 2.03F) + Vec3f(17.1F, 9.7F, 3.3F);
        amplitude *= 0.5F;
    }
    return sum / 0.9375F;
}

constexpr double kFieldLengthM = 240.0;
constexpr double kFieldWidthM  = 170.0;  // about: a whole number of them goes round
constexpr double kWarpM        = 60.0;

}  // namespace

FieldSpot fieldAt(const Vec2d& uv, const Vec3d& p, double roundM)
{
    const double fields = std::max(std::floor((roundM / kFieldWidthM) + 0.5), 1.0);
    const Vec2d  size(roundM / fields, kFieldLengthM);
    const Vec3f  q(p / 900.0);
    const Vec2d  warped = uv + (kWarpM * Vec2d(Vec2f(fbm3(q), fbm3(q + 7.3F))));
    const Vec2d  cell   = warped / size;
    Vec2d        id     = glm::floor(cell);
    const Vec2d  inside = cell - id;
    id.x -= fields * std::floor(id.x / fields);

    FieldSpot spot;
    spot.pick    = hash12(Vec2f(id));
    spot.inField = inside * size;
    // The nearer of the edges either way: around at whole cell.x, along at whole cell.y.
    const Vec2d nearest = glm::round(inside) - inside;
    const Vec2d away    = nearest * size;
    const bool  side    = std::abs(away.x) < std::abs(away.y);
    spot.toEdge         = side ? Vec2d(away.x, 0.0) : Vec2d(0.0, away.y);
    // Each side of each field is a hedge of its own.
    const auto column = static_cast<int>(id.x + (side ? std::round(inside.x) : 0.0));
    const auto row    = static_cast<int>(id.y + (side ? 0.0 : std::round(inside.y)));
    const int  wrap   = static_cast<int>(fields);
    spot.edgeKey      = ((((column % wrap) + wrap) % wrap) * 4096) + (row * 2) + (side ? 1 : 0);
    return spot;
}

}  // namespace StarshipSimulator
