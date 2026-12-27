#include "StarshipSimulator/core/gpu_abi/shadow_cascades.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/weather.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"

// Where the sun's shadow maps look: the same shadows whatever the camera does, in each kind of
// habitat (a sun at the end of the axis, mirrors along the sides, light from a hub).
namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

constexpr double kNoon = degreesToRadians(45.0);

/// A viewer standing on the floor of a habitat, looking along the ground.
struct Stand
{
    HabitatGeometry   geometry;
    gpu::ShadowViewer viewer;
};

Stand standIn(std::string_view preset)
{
    const auto file     = std::string(preset) + ".toml";
    const auto scenario = loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" / file);
    EXPECT_TRUE(scenario.has_value()) << scenario.error().describe();
    Stand             stand{.geometry = HabitatGeometry(scenario->habitat), .viewer = {}};
    const SurfaceSpot spot = stand.geometry.band(0).toSurface(Vec2d(0.0, 0.0));
    const Vec3d       feet = stand.geometry.surfacePoint(spot.z, spot.theta);
    const Vec3d       up   = HabitatGeometry::localUp(feet);
    stand.viewer.position  = feet + (1.7 * up);
    stand.viewer.forward =
        glm::normalize(Vec3d(0.0, 0.0, 0.8) + (0.6 * glm::cross(up, Vec3d(0.0, 0.0, 1.0))));
    return stand;
}

/// Where a map holds a point: texels across and down it, and the depth.
Vec3d inMap(const gpu::ShadowLight& light, const gpu::ShadowWindow& window, const Vec3d& p,
            double resolution)
{
    const Vec4d clip = gpu::shadowViewProjection(light, window, Vec3d(0.0)) * Vec4d(p, 1.0);
    return {((clip.x / clip.w * 0.5) + 0.5) * resolution,
            (0.5 - (clip.y / clip.w * 0.5)) * resolution, clip.z / clip.w};
}

class ShadowCascades : public testing::TestWithParam<const char*>
{ };

TEST_P(ShadowCascades, TheLightMovesInStepsTooSmallToSee)
{
    const Stand stand = standIn(GetParam());
    const auto  light = gpu::shadowLight(stand.geometry, kNoon, stand.viewer.position);
    ASSERT_TRUE(light.has_value());
    const Vec3d breath(0.0, 0.0, 0.01);
    EXPECT_EQ(gpu::shadowLight(stand.geometry, kNoon + 1e-5, stand.viewer.position + breath),
              light);
    const Vec3d foot = stand.viewer.position;
    const auto  next = gpu::shadowLight(stand.geometry, kNoon + degreesToRadians(0.011), foot);
    ASSERT_TRUE(next.has_value());
    const auto toward = [&](const gpu::ShadowLight& from) {
        return from.point ? glm::normalize(from.image - foot) : -from.forward;
    };
    EXPECT_LT(std::acos(std::min(glm::dot(toward(*light), toward(*next)), 1.0)),
              degreesToRadians(0.1));
}

TEST_P(ShadowCascades, TheHillsAreShadedAgainBeforeTheLightHasTurnedTooFar)
{
    // What says when: no place on the floor may see the light turn by more, or by much less.
    const Stand stand   = standIn(GetParam());
    const auto  lightAt = [&](double angle) {
        return gpu::makeHabitatUniforms(stand.geometry, angle, {}, Weather{}, {});
    };
    const auto towardIt = [](const gpu::HabitatUniforms& light, const Vec3d& p, std::size_t i) {
        const Vec3d beam(light.beams.at(i));
        if (light.light.x > 1.5F)  // from the hub: how much up, and how much along the axis
        {
            return (HabitatGeometry::localUp(p) * beam.x) + Vec3d(0.0, 0.0, beam.z);
        }
        return light.light.x > 0.5F ? glm::normalize(beam - p) : beam;
    };
    const gpu::HabitatUniforms before = lightAt(kNoon);
    EXPECT_EQ(gpu::beamsTurned(before, before), 0.0);
    gpu::HabitatUniforms after = lightAt(kNoon + degreesToRadians(0.5));
    if (after.light.x == 1.0F)
    {
        // A sun mirrored at the end of the axis keeps its place all day: move it by hand.
        after.beams.front() += Vec4f(3.0F, 0.0F, 12.0F, 0.0F);
    }
    const double most = gpu::beamsTurned(before, after);
    double       seen = 0.0;
    for (int k = 0; k <= 20; ++k)
    {
        const double z =
            std::lerp(stand.geometry.floorZMin(), stand.geometry.floorZMax(), k / 20.0);
        const Vec3d p = stand.geometry.surfacePoint(z, 0.3 * k);
        for (std::size_t i = 0; i < before.beams.size(); ++i)
        {
            if (before.beams.at(i).w > 0.0F)
            {
                seen = std::max(seen, glm::distance(towardIt(before, p, i), towardIt(after, p, i)));
            }
        }
    }
    EXPECT_GT(seen, 0.0);
    EXPECT_GE(most, seen * 0.999);
    EXPECT_LE(most, seen * 4.0);
    EXPECT_TRUE(std::isinf(gpu::beamsTurned(gpu::HabitatUniforms{}, after)));
}

TEST_P(ShadowCascades, WalkingLeavesEveryTexelWhereItWas)
{
    Stand      stand = standIn(GetParam());
    const auto light = gpu::shadowLight(stand.geometry, kNoon, stand.viewer.position);
    ASSERT_TRUE(light.has_value());
    const gpu::ShadowSettings settings;
    const auto                resolution = static_cast<double>(settings.resolution);
    const auto                before     = gpu::fitShadowWindows(*light, stand.viewer, settings);
    const Vec3d               thing      = stand.viewer.position + (9.0 * stand.viewer.forward);
    int                       compared   = 0;
    for (int step = 1; step <= 40; ++step)
    {
        stand.viewer.position += stand.viewer.forward * 0.07;
        const auto after = gpu::fitShadowWindows(*light, stand.viewer, settings);
        for (std::size_t i = 0; i < gpu::kShadowCascades; ++i)
        {
            if (after.at(i).halfExtent != before.at(i).halfExtent)
            {
                continue;  // another rung of the ladder: seldom, and only by a little
            }
            ++compared;
            const Vec3d moved = inMap(*light, after.at(i), thing, resolution) -
                                inMap(*light, before.at(i), thing, resolution);
            EXPECT_NEAR(moved.x, std::round(moved.x), 1e-4) << "cascade " << i;
            EXPECT_NEAR(moved.y, std::round(moved.y), 1e-4) << "cascade " << i;
            EXPECT_NEAR(moved.z, 0.0, 1e-9);
        }
    }
    EXPECT_GT(compared, 120);
}

TEST_P(ShadowCascades, TheShaderFindsThingsWhereTheMapsDrewThem)
{
    const Stand stand = standIn(GetParam());
    const auto  light = gpu::shadowLight(stand.geometry, kNoon, stand.viewer.position);
    ASSERT_TRUE(light.has_value());
    const gpu::ShadowSettings settings;
    const Vec3d               camera  = stand.viewer.position;
    const auto                windows = gpu::fitShadowWindows(*light, stand.viewer, settings);
    const auto                uniforms =
        gpu::makeShadowUniforms(*light, windows, settings, stand.geometry, camera);
    SplitMix64 random(7);
    for (int n = 0; n < 200; ++n)
    {
        const Vec3d p(random.uniform(-15.0, 15.0), random.uniform(-15.0, 15.0),
                      random.uniform(-15.0, 15.0));
        // As shaders/include/shadow.glsl does it.
        const Vec4d c     = Mat4d(uniforms.lightFromCameraRelative) * Vec4d(p, 1.0);
        const Vec2d plane = Vec2d(c) / c.w;
        for (std::size_t i = 0; i < gpu::kShadowCascades; ++i)
        {
            const Vec4d cascade = Vec4d(uniforms.cascades.at(i));
            const Vec2d uv = (Vec2d(plane.x, -plane.y) * cascade.x) + Vec2d(cascade.y, cascade.z);
            const Vec4d clip =
                gpu::shadowViewProjection(*light, windows.at(i), camera) * Vec4d(p, 1.0);
            // To a third of a texel.
            const double close = 0.33 / static_cast<double>(settings.resolution);
            EXPECT_NEAR(uv.x, (clip.x / clip.w * 0.5) + 0.5, close);
            EXPECT_NEAR(uv.y, 0.5 - (clip.y / clip.w * 0.5), close);
            EXPECT_NEAR(c.z / c.w, clip.z / clip.w, 1e-6);
        }
        // Two depths give back the metres between them, along the light plane's normal.
        const Vec3d  q = p + (3.0 * light->forward);
        const Vec4d  d = Mat4d(uniforms.lightFromCameraRelative) * Vec4d(q, 1.0);
        const double a = d.z / d.w;
        const double b = c.z / c.w;
        const Vec4d  params(uniforms.params);
        const double metres =
            params.z * (a - b) / ((1.0 - (params.w * a)) * (1.0 - (params.w * b)));
        EXPECT_NEAR(metres, 3.0, 0.02);
    }
}

TEST_P(ShadowCascades, ReachFromTheFeetToTheFarBank)
{
    const Stand stand = standIn(GetParam());
    const auto  light = gpu::shadowLight(stand.geometry, kNoon, stand.viewer.position);
    ASSERT_TRUE(light.has_value());
    const gpu::ShadowSettings settings;
    const auto                windows = gpu::fitShadowWindows(*light, stand.viewer, settings);
    const Vec3d               up      = HabitatGeometry::localUp(stand.viewer.position);
    const Vec3d               feet    = stand.viewer.position - (1.7 * up);
    const Vec3d               along =
        glm::normalize(stand.viewer.forward - (up * glm::dot(up, stand.viewer.forward)));
    const std::array<double, gpu::kShadowCascades> reach{12.0, 60.0, 250.0, 700.0};
    for (std::size_t i = 0; i < gpu::kShadowCascades; ++i)
    {
        for (const double ahead : {0.0, reach.at(i)})
        {
            // On the floor, which curves up round the axis.
            const Vec3d  flat = feet + (along * ahead);
            const double r    = std::hypot(feet.x, feet.y) / std::hypot(flat.x, flat.y);
            const Vec3d  p(flat.x * r, flat.y * r, flat.z);
            const Vec3d  at = inMap(*light, windows.at(i), p, 1.0);
            EXPECT_GT(std::min(at.x, at.y), 0.0) << "cascade " << i << " at " << ahead << " m";
            EXPECT_LT(std::max(at.x, at.y), 1.0) << "cascade " << i << " at " << ahead << " m";
            EXPECT_GT(at.z, 0.0);
            EXPECT_LT(at.z, 1.0);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(EveryKindOfLight, ShadowCascades,
                         testing::Values("after_rain", "island_three", "stanford_torus"),
                         [](const auto& world) { return std::string(world.param); });

TEST(ShadowCascadesAtNight, NothingCastsWithTheMirrorsShut)
{
    const Stand stand = standIn("after_rain");
    EXPECT_FALSE(gpu::shadowLight(stand.geometry, 0.0, stand.viewer.position).has_value());
}

TEST(ShadowCascadesInTheHub, AnEyeOnTheAxisBreaksNothing)
{
    // The light of someone on the floor, seen from an eye level with it: dividing by the distance
    // between them along the light would be dividing by nothing.
    Stand      stand = standIn("stanford_torus");
    const auto light = gpu::shadowLight(stand.geometry, kNoon, stand.viewer.position);
    ASSERT_TRUE(light.has_value());
    ASSERT_TRUE(light->point);
    stand.viewer.position = Vec3d(0.0);
    const gpu::ShadowSettings settings;
    const auto                windows = gpu::fitShadowWindows(*light, stand.viewer, settings);
    const auto                uniforms =
        gpu::makeShadowUniforms(*light, windows, settings, stand.geometry, Vec3d(0.0));
    for (int column = 0; column < 4; ++column)
    {
        for (int row = 0; row < 4; ++row)
        {
            EXPECT_TRUE(std::isfinite(uniforms.lightFromCameraRelative[column][row]));
        }
    }
    for (const Vec4f& cascade : uniforms.cascades)
    {
        EXPECT_TRUE(std::isfinite(cascade.x) && std::isfinite(cascade.y) &&
                    std::isfinite(cascade.z) && std::isfinite(cascade.w));
    }
}

TEST(ShadowCascadesFarOff, TheWidestMapIsKeptFromFrameToFrame)
{
    Stand      stand = standIn("after_rain");
    const auto light = gpu::shadowLight(stand.geometry, kNoon, stand.viewer.position);
    ASSERT_TRUE(light.has_value());
    const gpu::ShadowSettings        settings;
    int                              drawn = 0;
    std::optional<gpu::ShadowWindow> last;
    for (int step = 0; step < 100; ++step)
    {
        const auto window = gpu::fitShadowWindows(*light, stand.viewer, settings).back();
        drawn += last == window ? 0 : 1;
        last = window;
        stand.viewer.position += stand.viewer.forward * 0.1;
    }
    EXPECT_LE(drawn, 3);
}

}  // namespace
