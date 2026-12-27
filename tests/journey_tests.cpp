#include "StarshipSimulator/core/journey.h"

#include <algorithm>
#include <cmath>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"

namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

constexpr double kRadius = 2000.0;

/// Two shores facing each other across a cylinder, not quite opposite and apart along the axis.
Journey crossing()
{
    const auto at = [](double theta, double r, double z) {
        return Vec3d(r * std::cos(theta), r * std::sin(theta), z);
    };
    const JourneyEnd from{.eye      = at(0.72, kRadius - 2.0, -660.0),
                          .forward  = Vec3d(-std::sin(0.72), std::cos(0.72), -0.3),
                          .landmark = at(0.90, kRadius, -700.0)};
    const JourneyEnd to{.eye      = at(0.90 + kPi + 0.29, kRadius - 2.0, 1120.0),
                        .forward  = Vec3d(0.0),
                        .landmark = at(0.90 + kPi, kRadius, 1250.0)};
    return {from, to};
}

double angleBetween(const Quatd& a, const Quatd& b)
{
    return 2.0 * std::acos(std::clamp(std::abs(glm::dot(a, b)), 0.0, 1.0));
}

TEST(Journey, TakesAboutAMinuteAndAHalf)
{
    EXPECT_GT(crossing().lengthS(), 60.0);
    EXPECT_LE(crossing().lengthS(), 90.0);
}

TEST(Journey, NeverJumpsSpinsOrLurches)
{
    const Journey journey = crossing();
    const double  dt      = 1.0 / 60.0;
    JourneyPose   last    = journey.at(0.0);
    Vec3d         lastVelocity(0.0);
    for (const double t : evenSteps(dt, journey.lengthS(), dt))
    {
        const JourneyPose here     = journey.at(t);
        const Vec3d       velocity = (here.eye - last.eye) / dt;
        EXPECT_LT(radiansToDegrees(angleBetween(here.orientation, last.orientation)) / dt, 32.0)
            << "turning too fast at " << t << " s";
        EXPECT_LT(glm::length(velocity), 320.0) << t;
        if (t > 2.0 * dt)
        {
            EXPECT_LT(glm::length(velocity - lastVelocity) / dt, 60.0) << "a lurch at " << t;
        }
        lastVelocity = velocity;
        last         = here;
    }
}

TEST(Journey, StaysInsideAndPassesBesideTheAxis)
{
    const Journey journey = crossing();
    double        nearest = kRadius;
    for (const double t : evenSteps(0.0, journey.lengthS(), 0.1))
    {
        const Vec3d  eye    = journey.at(t).eye;
        const double radius = std::hypot(eye.x, eye.y);
        EXPECT_LE(radius, kRadius - 1.99) << t;
        nearest = std::min(nearest, radius);
    }
    EXPECT_GT(nearest, 60.0);
    EXPECT_LT(nearest, 900.0);
}

TEST(Journey, EndsStandingUprightAndLookingBackAtTheStart)
{
    const Journey     journey = crossing();
    const JourneyPose start   = journey.at(0.0);
    const JourneyPose end     = journey.at(journey.lengthS());
    const auto        upright = [](const JourneyPose& pose) {
        // Nothing leans sideways: the right of the picture is level.
        return std::abs(
            glm::dot(pose.orientation * Vec3d(1.0, 0.0, 0.0), HabitatGeometry::localUp(pose.eye)));
    };
    EXPECT_LT(upright(start), 1e-3);
    EXPECT_LT(upright(end), 1e-3);
    EXPECT_GT(
        glm::dot(start.orientation * Vec3d(0.0, 1.0, 0.0), HabitatGeometry::localUp(start.eye)),
        0.9);
    const Vec3d back = glm::normalize(start.eye - end.eye);
    EXPECT_GT(glm::dot(end.orientation * Vec3d(0.0, 0.0, -1.0), back),
              std::cos(degreesToRadians(8.0)));
    EXPECT_GT(glm::distance(start.eye, end.eye), 1.9 * kRadius);
}

TEST(LookRig, KeepsTheViewWhenUpTurnsOver)
{
    // Flying past the axis: up becomes down between one step and the next.
    LookRig rig(Vec3d(-1.0, 0.0, 0.0), Vec3d(0.0, 0.0, 1.0));
    for (const double pitch : {-1.2, 0.0, 0.7, 1.5})
    {
        rig.setFrame(Vec3d(-1.0, 0.0, 0.0), Vec3d(0.0, 0.0, 1.0));
        rig.setAngles(0.8, pitch);
        const Quatd before = rig.orientation();
        const Vec3d ahead  = rig.forward();
        const Quatd roll   = rig.setFrameKeepingView(Vec3d(1.0, 0.02, 0.0), Vec3d(0.0, 0.0, 1.0));
        EXPECT_GT(glm::dot(rig.forward(), ahead), 0.9998) << pitch;
        // The roll that is left is what the caller eases away: with it, nothing has moved at all.
        EXPECT_LT(angleBetween(roll * rig.orientation(), before), 1e-6) << pitch;
    }
}

}  // namespace
