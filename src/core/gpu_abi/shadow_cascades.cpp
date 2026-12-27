#include "StarshipSimulator/core/gpu_abi/shadow_cascades.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/mirror_optics.h"
#include "StarshipSimulator/core/math.h"

namespace StarshipSimulator::gpu
{

namespace
{

// The clock moves the light in steps of this much elevation: the tip of a tall tree's shadow moves
// a few centimetres at each, less than its own blur.
constexpr double kLightStep = degreesToRadians(0.02);
// Light from a torus's hub comes from a different side at every place round the wheel: its maps are
// aimed again at each of these steps, and drawn from the axis at whole metres along it.
constexpr double kHubTurnStep  = degreesToRadians(6.0);
constexpr double kHubAlongStep = 1.0;
// Cascades are pushed this share of their half-width ahead of the camera.
constexpr double kAhead = 0.72;
// Texel sizes come from a ladder with this many rungs to a doubling.
constexpr double kRungs = 8.0;
// How far the windows slide at a time, in texels: the last one is only drawn again when it moves.
constexpr std::array<double, kShadowCascades> kSlideTexels{1.0, 1.0, 1.0, 128.0};
constexpr double kSunTangent = 0.00465;  // of half the Sun's 0.53 degrees: how shadows soften

double floorStep(double value, double step)
{
    return std::floor(value / step) * step;
}

/// A point on the light plane.
Vec2d onLightPlane(const ShadowLight& light, const Vec3d& p)
{
    const Vec3d  from = light.point ? p - light.image : p;
    const double w    = light.point ? glm::dot(light.forward, from) : 1.0;
    return Vec2d(glm::dot(light.right, from), glm::dot(light.up, from)) / w;
}

/// Where the camera is on the light plane: what everything else on it is measured from, so that
/// 32-bit floats will do near the eye. In a torus's hub the camera can be level with the light,
/// or behind it, where it is nowhere on the plane; then the plane's own middle serves.
Vec2d cameraOnLightPlane(const ShadowLight& light, const Vec3d& camera)
{
    const bool before =
        !light.point || glm::dot(light.forward, camera - light.image) > 0.5 * light.nearM;
    return before ? onLightPlane(light, camera) : Vec2d(0.0);
}

/// How big one unit of the light plane is at a point (m).
double planeScaleAt(const ShadowLight& light, const Vec3d& p)
{
    return light.point ? glm::dot(light.forward, p - light.image) : 1.0;
}

}  // namespace

double beamsTurned(const HabitatUniforms& from, const HabitatUniforms& to)
{
    constexpr double kOtherwise = std::numeric_limits<double>::infinity();
    if (from.light.x != to.light.x || from.light.y != to.light.y || from.strips.y != to.strips.y)
    {
        return kOtherwise;
    }
    const bool points = to.light.x > 0.5F && to.light.x < 1.5F;
    double     most   = 0.0;
    for (std::size_t i = 0; i < to.beams.size(); ++i)
    {
        const Vec3d  before(from.beams.at(i));
        const Vec3d  now(to.beams.at(i));
        const double moved = glm::distance(before, now);
        // A point off the ends of the axis has turned the most for whoever is nearest to it.
        const auto ends = static_cast<double>(std::max(std::abs(to.shape.y), std::abs(to.shape.z)));
        const double off = std::min(glm::length(before), glm::length(now)) - ends;
        const bool   lit = from.beams.at(i).w > 0.0F || to.beams.at(i).w > 0.0F;
        if (lit && moved > 0.0)
        {
            const double turned = off > 0.0 ? moved / off : kOtherwise;
            most                = std::max(most, points ? turned : moved);
        }
    }
    return most;
}

std::optional<ShadowLight> shadowLight(const HabitatGeometry& geometry, double openingAngle,
                                       const Vec3d& p)
{
    // The beams turn by twice as much as the mirrors do.
    const double angle = std::round(openingAngle / (0.5 * kLightStep)) * 0.5 * kLightStep;
    const auto   which = dominantBeam(geometry, angle, p);
    if (!which)
    {
        return std::nullopt;
    }
    const auto     beams = sunBeams(geometry, angle);
    const SunBeam& beam  = beams.at(static_cast<std::size_t>(*which));

    ShadowLight  light{.window = *which};
    const double zMin = geometry.profile().zMin();
    const double zMax = geometry.profile().zMax();
    if (beam.hubTilt)
    {
        // Straight out along every radius: from the axis, a little up or down it. The maps look
        // out from there toward the camera's side of the wheel.
        const double r    = std::max(std::hypot(p.x, p.y), 1.0);
        const double turn = std::round(HabitatGeometry::angleOf(p) / kHubTurnStep) * kHubTurnStep;
        const double z    = std::round(p.z / kHubAlongStep) * kHubAlongStep;
        light.point       = true;
        light.image       = Vec3d(0.0, 0.0, z + (r * std::tan(*beam.hubTilt)));
        light.forward     = Vec3d(std::cos(turn), std::sin(turn), 0.0);
        light.right       = Vec3d(-std::sin(turn), std::cos(turn), 0.0);
        light.up          = glm::cross(light.right, light.forward);
        light.nearM       = 0.25 * geometry.radius();
        light.farM        = 1.5 * geometry.radius();
        return light;
    }
    if (beam.image)
    {
        // A point on the axis: the maps look straight down the axis from it, whatever the camera
        // does, so the light plane is the same one all day.
        const double sign  = beam.image->z > 0.0 ? 1.0 : -1.0;
        const double glass = sign > 0.0 ? zMax : zMin;
        light.point        = true;
        light.image        = *beam.image;
        light.forward      = Vec3d(0.0, 0.0, -sign);
        light.right        = Vec3d(1.0, 0.0, 0.0);
        light.up           = glm::cross(light.right, light.forward);
        light.nearM        = 0.5 * std::abs(beam.image->z - glass);
        light.farM         = std::abs(beam.image->z) + std::max(std::abs(zMin), std::abs(zMax));
        return light;
    }
    // A mirror's beam: it swings in the plane through the axis and its window, so the direction
    // square to that plane never moves.
    const double turn = geometry.windowCenter(beam.window);
    light.forward     = -beam.towardSun;
    light.right       = Vec3d(-std::sin(turn), std::cos(turn), 0.0);
    light.up          = glm::cross(light.right, light.forward);
    light.farM  = std::hypot(geometry.radius(), std::max(std::abs(zMin), std::abs(zMax))) + 100.0;
    light.nearM = -light.farM;
    return light;
}

ShadowWindows fitShadowWindows(const ShadowLight& light, const ShadowViewer& viewer,
                               const ShadowSettings& settings)
{
    const Vec3d  up     = HabitatGeometry::localUp(viewer.position);
    const Vec3d  level  = viewer.forward - (up * glm::dot(viewer.forward, up));
    const double r      = std::max(std::hypot(viewer.position.x, viewer.position.y), 1.0);
    const Vec3d  around = glm::cross(up, Vec3d(0.0, 0.0, 1.0));  // spinward or back: either will do
    const double widen  = std::max(1.0, viewer.aboveGroundM / 20.0);
    const double farthest = settings.halfExtentM.back();

    ShadowWindows windows;
    for (std::size_t i = 0; i < kShadowCascades; ++i)
    {
        // The middle of the ground to cover: ahead of the camera, following the floor round.
        const double half   = std::min(settings.halfExtentM.at(i) * widen, farthest);
        const double ahead  = kAhead * half;
        const double turn   = ahead * glm::dot(level, around) / r;
        const Vec3d  middle = (-up * r * std::cos(turn)) + (around * r * std::sin(turn)) +
                              Vec3d(0.0, 0.0, viewer.position.z + (ahead * level.z));
        // Where the light stands high over the floor the ground is spread wide on the light plane.
        double spread = 1.0;
        if (light.point)
        {
            const Vec3d toward = glm::normalize(light.image - middle);
            spread = std::clamp(std::abs(glm::dot(toward, up) / glm::dot(toward, light.forward)),
                                1.0, 1.6);
        }
        const double scale = std::max(planeScaleAt(light, middle), 1.0);
        const double texel =
            2.0 * half * spread / (scale * static_cast<double>(settings.resolution));
        const double rung  = std::exp2(std::ceil(std::log2(texel) * kRungs) / kRungs);
        const double slide = rung * kSlideTexels.at(i);
        const Vec2d  at    = onLightPlane(light, middle);
        windows.at(i)      = {.centre     = Vec2d(floorStep(at.x, slide), floorStep(at.y, slide)),
                              .halfExtent = 0.5 * rung * static_cast<double>(settings.resolution)};
    }
    return windows;
}

namespace
{

/// The rows of the matrix from camera-relative positions to the light plane, relative to where the
/// camera is on it: x, y, depth and w.
struct LightRows
{
    Vec4d x{0.0};
    Vec4d y{0.0};
    Vec4d depth{0.0};
    Vec4d w{0.0, 0.0, 0.0, 1.0};
};

LightRows lightRows(const ShadowLight& light, const Vec3d& camera)
{
    const Vec2d  at    = cameraOnLightPlane(light, camera);
    const double range = light.farM - light.nearM;
    LightRows    rows;
    if (light.point)
    {
        const Vec3d  from = camera - light.image;
        const double away = glm::dot(light.forward, from);
        const double k    = light.farM / range;
        rows.x            = Vec4d(light.right - (at.x * light.forward),
                                  glm::dot(light.right, from) - (at.x * away));
        rows.y = Vec4d(light.up - (at.y * light.forward), glm::dot(light.up, from) - (at.y * away));
        rows.depth = Vec4d(k * light.forward, k * (away - light.nearM));
        rows.w     = Vec4d(light.forward, away);
    }
    else
    {
        rows.x = Vec4d(light.right, 0.0);
        rows.y = Vec4d(light.up, 0.0);
        rows.depth =
            Vec4d(light.forward / range, (glm::dot(light.forward, camera) - light.nearM) / range);
    }
    return rows;
}

}  // namespace

Mat4d shadowViewProjection(const ShadowLight& light, const ShadowWindow& window,
                           const Vec3d& camera)
{
    const LightRows rows   = lightRows(light, camera);
    const Vec2d     offset = cameraOnLightPlane(light, camera) - window.centre;
    const double    scale  = 1.0 / window.halfExtent;
    return glm::transpose(Mat4d((rows.x + (rows.w * offset.x)) * scale,
                                (rows.y + (rows.w * offset.y)) * scale, rows.depth, rows.w));
}

ShadowUniforms makeShadowUniforms(const ShadowLight& light, const ShadowWindows& windows,
                                  const ShadowSettings& settings, const HabitatGeometry& geometry,
                                  const Vec3d& camera)
{
    const LightRows rows  = lightRows(light, camera);
    const Vec2d     at    = cameraOnLightPlane(light, camera);
    const double    range = light.farM - light.nearM;

    ShadowUniforms shadow;
    shadow.lightFromCameraRelative =
        Mat4f(glm::transpose(Mat4d(rows.x, rows.y, rows.depth, rows.w)));
    for (std::size_t i = 0; i < kShadowCascades; ++i)
    {
        const ShadowWindow& window = windows.at(i);
        const double        scale  = 0.5 / window.halfExtent;
        const Vec2d         offset = (at - window.centre) * scale;
        shadow.cascades.at(i) =
            Vec4f(Vec4d(scale, 0.5 + offset.x, 0.5 - offset.y,
                        2.0 * window.halfExtent / static_cast<double>(settings.resolution)));
    }
    // Depth to metres along forward: metres apart = S (a - b) / ((1 - K a) (1 - K b)).
    const double k = light.point ? range / light.farM : 0.0;
    const double s = light.point ? light.nearM * k : range;
    const double p = light.point ? 1.0 : 0.0;
    shadow.params  = Vec4f(Vec4d(1.0, light.window, s, k));
    shadow.right   = Vec4f(Vec4d(light.right, p * at.x));
    shadow.up      = Vec4f(Vec4d(light.up, p * at.y));
    shadow.forward = Vec4f(Vec4d(light.forward, p));
    shadow.hills   = Vec4f(Vec4d(geometry.profile().zMin(), geometry.profile().zMax(),
                                 2.0 * geometry.radius(), kSunTangent));
    return shadow;
}

}  // namespace StarshipSimulator::gpu
