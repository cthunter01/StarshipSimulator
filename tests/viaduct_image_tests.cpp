#include "StarshipSimulator/core/gpu_abi/viaduct_image.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/transit.h"

// The viaducts as the water's shader has them (shaders/include/viaduct.glsl), to mirror them when
// they are out of view: a reflection that did not lie where the masonry stands would jump as it
// left the picture.
namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

constexpr double kRadius = 250.0;

/// A railway once round the axis at `radiusM`, weaving a little to either side, with one viaduct.
std::vector<TramLine> roundTheAxis(double radiusM = kRadius)
{
    TramLine line;
    line.kind         = LineKind::LOOP;
    line.drawn        = true;
    line.radiusM      = radiusM;
    line.carsPerTrain = 2;
    const int points  = 1600;
    double    along   = 0.0;
    for (int i = 0; i <= points; ++i)
    {
        const double theta = 2.0 * kPi * i / points;
        const double r     = radiusM - 9.0;
        const Vec3d  at(r * std::cos(theta), r * std::sin(theta), 12.0 * std::sin(3.0 * theta));
        along += i == 0 ? 0.0 : glm::distance(at, line.track.back().position);
        line.track.push_back({.position = at, .alongM = along, .railHeightM = 9.0});
    }
    line.lengthM = along;
    line.bridges.push_back(
        {.kind = BridgeKind::VIADUCT, .fromM = 300.0, .toM = 440.0, .spans = 14, .wet = true});
    line.bridges.push_back({.kind = BridgeKind::GIRDER, .fromM = 900.0, .toM = 920.0});
    return {line};
}

Vec3d axisOf(const gpu::ViaductImage& image, std::size_t which)
{
    return Vec3d(Vec3f(image.texels.at(which)));
}

TEST(ViaductImage, HoldsTheTrackOverEveryArch)
{
    const std::vector<TramLine> lines = roundTheAxis();
    const gpu::ViaductImage     image = gpu::imageViaducts(lines);
    ASSERT_EQ(image.rows.size(), 1U) << "the girder bridge has no arches to mirror";
    ASSERT_EQ(image.texels.size(), gpu::kViaductWidth);
    const Vec3d origin = axisOf(image, 0);
    const Vec3d x      = axisOf(image, 1);
    const Vec3d y      = axisOf(image, 2);
    const Vec3d z      = axisOf(image, 3);
    const auto  half   = static_cast<double>(image.texels.at(0).w);
    EXPECT_NEAR(glm::length(x), 1.0, 1e-5);
    EXPECT_NEAR(glm::dot(x, y), 0.0, 1e-5);
    EXPECT_NEAR(glm::distance(glm::cross(x, y), z), 0.0, 1e-5);
    EXPECT_NEAR(image.texels.at(1).w, 10.0, 1e-4) << "from pier to pier";
    EXPECT_NEAR(image.texels.at(2).w, 140.0, 1e-4);

    // As the shader reads it: between two samples, a straight line.
    for (const double alongM : evenSteps(300.0, 440.0, 3.7))
    {
        const Vec3d  rail = railFrameAt(lines.front(), alongM).position - origin;
        const double at   = (glm::dot(rail, x) + half) / (2.0 * half) * (gpu::kViaductSamples - 1);
        ASSERT_GT(at, 0.0);
        ASSERT_LT(at, gpu::kViaductSamples - 1.0);
        const auto  left = static_cast<std::size_t>(at);
        const Vec4d seen(glm::mix(image.texels.at(gpu::kViaductHeader + left),
                                  image.texels.at(gpu::kViaductHeader + left + 1),
                                  static_cast<float>(at - static_cast<double>(left))));
        EXPECT_NEAR(seen.x, glm::dot(rail, z), 0.05);
        EXPECT_NEAR(seen.y, glm::dot(rail, y), 0.05);
        EXPECT_NEAR(seen.z, alongM - 300.0, 0.05);
        // Which way it goes there: the foot of a pier is square under it, not under the chord.
        const RailFrame frame = railFrameAt(lines.front(), alongM);
        const auto      lean  = static_cast<double>(
            image.texels.at(gpu::kViaductHeader + gpu::kViaductSamples + left).x);
        EXPECT_NEAR(lean, glm::dot(frame.ahead, y) / glm::dot(frame.ahead, x), 0.02);
        EXPECT_NEAR(seen.w, glm::dot(frame.ahead, z) / glm::dot(frame.ahead, x), 0.01);
    }
}

/// How far past the first abutment and the last a row's samples run (m).
Vec2d runOnOf(const gpu::ViaductImage& image)
{
    return {
        -image.texels.at(gpu::kViaductHeader).z,
        image.texels.at(gpu::kViaductHeader + gpu::kViaductSamples - 1).z - image.texels.at(2).w};
}

TEST(ViaductImage, FollowsTheTrackOverTheBanks)
{
    // A train is mirrored on its way to the bridge, not only on it: from a hundred metres off.
    const std::vector<TramLine> lines = roundTheAxis();
    const gpu::ViaductImage     image = gpu::imageViaducts(lines);
    const Vec2d                 wide  = runOnOf(image);
    EXPECT_GT(std::min(wide.x, wide.y), 100.0);
    EXPECT_LE(std::max(wide.x, wide.y), gpu::kViaductLongestRunOnM + 1.0);

    // Round a small cylinder the line has soon turned up and away from the bridge's chord. There
    // the samples end sooner, while a place along the chord still tells where the track is.
    const std::vector<TramLine> small = roundTheAxis(110.0);
    const gpu::ViaductImage     steep = gpu::imageViaducts(small);
    const Vec2d                 near  = runOnOf(steep);
    EXPECT_LT(std::max(near.x, near.y), gpu::kViaductRunOnM + 1.0);
    for (const gpu::ViaductImage* each : {&image, &steep})
    {
        for (std::size_t i = 1; i < gpu::kViaductSamples; ++i)
        {
            ASSERT_GT(each->texels.at(gpu::kViaductHeader + i).z,
                      each->texels.at(gpu::kViaductHeader + i - 1).z)
                << "ahead along the chord is ahead along the line";
        }
    }
}

TEST(ViaductImage, KnowsWhereTheTrainIsRoundTheLoop)
{
    const std::vector<TramLine> lines = roundTheAxis();
    const gpu::ViaductImage     image = gpu::imageViaducts(lines);
    const Vec3d                 near  = image.rows.front().middle + Vec3d(0.0, 0.0, 30.0);

    Tram front;
    front.kind   = CarKind::DRIVING;
    front.alongM = 350.0 + (0.5 * kCarPitchM);
    Tram back;
    back.kind   = CarKind::DRIVING;
    back.car    = 1;
    back.alongM = 350.0 - (0.5 * kCarPitchM);
    Tram far;
    far.train                   = 1;
    far.alongM                  = 1100.0;
    const gpu::ViaductView view = gpu::viaductFor(image, near, std::vector<Tram>{far, front, back});
    EXPECT_EQ(view.row, 0.0F);
    EXPECT_NEAR(view.trainM, 50.0F, 0.01F) << "its middle, from the first abutment";

    // Just short of a whole lap behind the start is a little before the bridge, not far beyond it.
    front.alongM = lines.front().lengthM - 10.0;
    EXPECT_NEAR(gpu::viaductFor(image, near, std::vector<Tram>{front}).trainM,
                -310.0 - (0.5 * kCarPitchM), 0.01);
}

TEST(ViaductImage, LeavesTheWaterAloneWhereThereIsNone)
{
    const gpu::ViaductImage none = gpu::imageViaducts({});
    EXPECT_TRUE(none.texels.empty());
    EXPECT_LT(gpu::viaductFor(none, Vec3d(0.0), {}).row, 0.0F);
    const gpu::ViaductImage image = gpu::imageViaducts(roundTheAxis());
    EXPECT_LT(gpu::viaductFor(image, Vec3d(0.0, 0.0, 9000.0), {}).row, 0.0F) << "too far off";
}

}  // namespace
