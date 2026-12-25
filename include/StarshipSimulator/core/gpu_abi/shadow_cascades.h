#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"

// Where the sun's shadow maps look. All of them see the habitat from the light itself: a sun image
// on the axis is a point, so its maps are perspective views from that point, and every tree, near
// or far, throws its shadow the way the light really passes it. A mirror's beam is a direction, and
// its maps are orthographic.
//
// Either way the maps lie on one plane fixed in the habitat (the light plane), cut into texels that
// never move. Each cascade is a window onto that plane which slides by whole texels as the camera
// moves, so walking about re-draws exactly the same shadows. The light itself moves in small steps.
namespace StarshipSimulator::gpu
{

/// The beam that casts shadows, and the light plane its maps are drawn on.
struct ShadowLight
{
    int   window = 0;      // which beam (SunBeam::window)
    bool  point  = false;  // a sun image at a point (else a direction)
    Vec3d image{0.0};      // the point, in the habitat frame
    // The light plane's axes and the way the light goes. For a point, a position p is seen at
    // (dot(right, p - image), dot(up, p - image)) / dot(forward, p - image).
    Vec3d  right{1.0, 0.0, 0.0};
    Vec3d  up{0.0, 1.0, 0.0};
    Vec3d  forward{0.0, 0.0, -1.0};
    double nearM = 1.0;  // the depths the maps hold: along forward, from the image or the origin
    double farM  = 2.0;

    [[nodiscard]] bool operator==(const ShadowLight&) const = default;
};

/// The light that casts at a point: the beam that lights it most strongly, in the steps the shadows
/// follow the clock by. Nothing when no light gets in.
[[nodiscard]] std::optional<ShadowLight> shadowLight(const HabitatGeometry& geometry,
                                                     double openingAngle, const Vec3d& p);

/// The steps the hills' shade follows the light by (radians), as shadowLight does the clock.
inline constexpr double kHillShadeStep = 0.02 * kPi / 180.0;
/// How many of them hillReach (shaders/include/shadow.glsl) can fall behind by, and not be wrong:
/// shaders/hill_reach.frag leaves room for half a Sun's radius more than the disc, 6.7 steps.
inline constexpr double kHillReachSpare = 4.0;
inline constexpr double kHillReachMost  = 6.0;

/// The most (radians) that any place in a habitat has seen the light turn by, from one state of its
/// lighting to another. Infinite when it now gets in some other way.
[[nodiscard]] double beamsTurned(const HabitatUniforms& from, const HabitatUniforms& to);

/// How far the cascades reach and how finely they are drawn.
struct ShadowSettings
{
    std::uint32_t resolution = 3072;  // texels across each cascade
    // Half the width of the ground each covers (m). They are pushed ahead of the camera, so they
    // reach about 1.7 times this far in front of it.
    std::array<double, kShadowCascades> halfExtentM{20.0, 95.0, 400.0, 1700.0};
};

/// Where the viewer stands: what the cascades are arranged round.
struct ShadowViewer
{
    Vec3d  position{0.0};       // habitat frame
    Vec3d  forward{0.0};        // the view direction
    double aboveGroundM = 1.7;  // high up, the near cascades widen: there is nothing near to shade
};

/// One cascade's window onto the light plane, in the plane's own units (metres for a direction,
/// tangents for a point).
struct ShadowWindow
{
    Vec2d  centre{0.0};
    double halfExtent = 1.0;

    [[nodiscard]] bool operator==(const ShadowWindow&) const = default;
};

using ShadowWindows = std::array<ShadowWindow, kShadowCascades>;

/// Fits the windows round a viewer. Their texels are sizes from a fixed ladder and their centres
/// whole numbers of texels, so what is drawn inside one does not change as it moves; the last one
/// moves in big steps, so it only has to be drawn again now and then.
[[nodiscard]] ShadowWindows fitShadowWindows(const ShadowLight& light, const ShadowViewer& viewer,
                                             const ShadowSettings& settings);

/// Camera-relative positions to a window's clip space (ordinary depth, 0 near the light).
[[nodiscard]] Mat4d shadowViewProjection(const ShadowLight& light, const ShadowWindow& window,
                                         const Vec3d& camera);

/// What shaders/include/shadow.glsl needs to read the maps for a camera position.
[[nodiscard]] ShadowUniforms makeShadowUniforms(const ShadowLight&     light,
                                                const ShadowWindows&   windows,
                                                const ShadowSettings&  settings,
                                                const HabitatGeometry& geometry,
                                                const Vec3d&           camera);

}  // namespace StarshipSimulator::gpu
