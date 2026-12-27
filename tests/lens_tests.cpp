#include "StarshipSimulator/core/lens.h"

#include <array>
#include <cmath>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/math.h"

namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

TEST(Lens, FiftyMillimetresOnFilm)
{
    // A frame of film is 24 mm high: 50 mm sees 27 degrees up and down it.
    EXPECT_NEAR(verticalFovDeg(50.0, 1.5), 26.99, 0.01);
    EXPECT_NEAR(focalLengthMm(26.99, 1.5), 50.0, 0.02);
    // A wider picture with the same corners is less high.
    EXPECT_LT(verticalFovDeg(50.0, 16.0 / 9.0), verticalFovDeg(50.0, 1.5));
}

TEST(Lens, ThereAndBackAgain)
{
    for (const double mm : {kShortestLensMm, 24.0, 35.0, 85.0, kLongestLensMm})
    {
        for (const double aspect : {0.5, 1.0, 16.0 / 9.0, 2.4})
        {
            EXPECT_NEAR(focalLengthMm(verticalFovDeg(mm, aspect), aspect), mm, 1e-9 * mm);
        }
    }
}

TEST(Lens, ExposuresLookEvenlyThroughThePixel)
{
    EXPECT_EQ(subpixelOffsets(1), std::vector<Vec2d>{Vec2d(0.0)});
    const std::vector<Vec2d> offsets = subpixelOffsets(16);
    ASSERT_EQ(offsets.size(), 16U);
    Vec2d              sum(0.0);
    std::array<int, 4> quarters{};
    for (const Vec2d& at : offsets)
    {
        EXPECT_LE(std::abs(at.x), 0.6);
        EXPECT_LE(std::abs(at.y), 0.6);
        sum += at;
        ++quarters.at((at.x > 0.0 ? 1U : 0U) + (at.y > 0.0 ? 2U : 0U));
    }
    EXPECT_NEAR(glm::length(sum), 0.0, 1e-12);
    for (const int count : quarters)
    {
        EXPECT_GE(count, 3);
        EXPECT_LE(count, 5);
    }
}

TEST(Lens, ShiftingTheLensMovesEverythingAlike)
{
    // The same step in the picture near and far, which turning the camera would not give.
    const Camera plain;
    Camera       shifted;
    shifted.lensShift = Vec2d(0.01, -0.02);
    for (const Vec3d& point : {Vec3d(0.4, 0.2, -1.0), Vec3d(-300.0, 80.0, -500.0)})
    {
        const Vec4d a = cameraRelativeViewProjection(plain, 1.5) * Vec4d(point, 1.0);
        const Vec4d b = cameraRelativeViewProjection(shifted, 1.5) * Vec4d(point, 1.0);
        EXPECT_NEAR((b.x / b.w) - (a.x / a.w), 0.01, 1e-12);
        EXPECT_NEAR((b.y / b.w) - (a.y / a.w), -0.02, 1e-12);
        EXPECT_DOUBLE_EQ(a.z / a.w, b.z / b.w);  // and nothing changes in depth
    }
}

}  // namespace
