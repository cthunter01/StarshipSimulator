#include "StarshipSimulator/core/habitat/cloud_deck.h"

#include <algorithm>
#include <array>
#include <cmath>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/app_options.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/day_schedule.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/mirror_optics.h"
#include "StarshipSimulator/core/habitat/weather.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/clouds.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"

// After Rain's sky is arranged: the clouds are placed so that the light and the two lakes are seen
// when they should be. These follow the light and the lines of sight through the deck.
namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

struct Place
{
    double alongM;
    double acrossM;
    double halfAlongM;
    double halfAcrossM;
};

constexpr Place kHourglass{1800.0, 700.0, 560.0, 260.0};
constexpr Place kTown{2130.0, 890.0, 170.0, 130.0};
constexpr Place kShorePath{1500.0, 680.0, 90.0, 50.0};
constexpr Place kFork{-4483.0, -1250.0, 520.0, 330.0};

class AfterRainSky : public ::testing::Test
{
protected:
    AfterRainSky()
      : scenario_(
            loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" / "after_rain.toml")
                .value()),
        geometry_(scenario_.habitat),
        map_(makeHabitatClouds(geometry_, scenario_.climate)),
        weather_(weatherNamed("after_rain").value()),
        beam_(sunBeams(geometry_, degreesToRadians(scheduledMirrorAngleDeg(scenario_.day, kHour)))
                  .front())
    {
    }

    [[nodiscard]] gpu::CloudSettings deckAt(double seconds) const
    {
        gpu::CloudSettings clouds;
        clouds.metresPerUnit = map_.metresPerUnit;
        blowClouds(clouds, geometry_, scenario_.climate, weather_, seconds, 0.0);
        return clouds;
    }

    [[nodiscard]] bool cloudAt(const Vec3d& inDeck, double seconds) const
    {
        return cloudReadiness(map_, geometry_, deckAt(seconds), inDeck) > 1.0 - weather_.cloudCover;
    }

    /// The share of a place for which `clear(point on its ground)`.
    template <typename Clear>
    [[nodiscard]] double share(const Place& place, const Clear& clear) const
    {
        int found = 0;
        int all   = 0;
        for (double a = -1.0; a <= 1.0; a += 0.2)
        {
            for (double c = -1.0; c <= 1.0; c += 0.2)
            {
                if ((a * a) + (c * c) > 1.0)
                {
                    continue;
                }
                ++all;
                found += clear(ground(place.alongM + (a * place.halfAlongM),
                                      place.acrossM + (c * place.halfAcrossM)))
                             ? 1
                             : 0;
            }
        }
        return static_cast<double>(found) / all;
    }

    [[nodiscard]] Vec3d ground(double alongM, double acrossM) const
    {
        const SurfaceSpot spot = geometry_.band(0).toSurface(Vec2d(acrossM, alongM));
        return geometry_.surfacePoint(spot.z, spot.theta);
    }

    /// How much of a place is in the sun this long into a visit.
    [[nodiscard]] double sunOn(const Place& place, double seconds) const
    {
        return share(place, [&](const Vec3d& p) {
            return !cloudAt(sunThroughDeck(geometry_, scenario_.climate, beam_, p), seconds);
        });
    }

    /// Where the line from an eye to a place overhead goes through the middle of the deck: over
    /// the eye, and under the place.
    [[nodiscard]] std::array<Vec3d, 2> throughDeck(const Vec3d& eye, const Vec3d& there) const
    {
        const double middle = geometry_.radius() -
                              (0.5 * (scenario_.climate.cloudBaseM + scenario_.climate.cloudTopM));
        const Vec3d  way    = there - eye;
        const double a      = (way.x * way.x) + (way.y * way.y);
        const double b      = (eye.x * way.x) + (eye.y * way.y);
        const double root =
            std::sqrt((b * b) - (a * ((eye.x * eye.x) + (eye.y * eye.y) - (middle * middle))));
        return {eye + (way * ((-b - root) / a)), eye + (way * ((-b + root) / a))};
    }

    /// How much of a place overhead can be seen from a spot on the ground.
    [[nodiscard]] double seen(const Place& place, double alongM, double acrossM,
                              double seconds) const
    {
        const Vec3d eye = ground(alongM, acrossM);
        return share(place, [&](const Vec3d& p) {
            return std::ranges::none_of(throughDeck(eye, p),
                                        [&](const Vec3d& at) { return cloudAt(at, seconds); });
        });
    }

    static constexpr double kHour = 15.5;  // the bookmarks' and the journey's

    Scenario        scenario_;
    HabitatGeometry geometry_;
    CloudMap        map_;
    Weather         weather_;
    SunBeam         beam_;
};

TEST_F(AfterRainSky, TheSunComesToTheTownAsTheTrainGoesOver)
{
    // The shore path is in the sun from the start; the far bank waits for it.
    for (const double t : {0.0, 5.0, 10.0, 20.0})
    {
        EXPECT_GT(sunOn(kShorePath, t), 0.95) << "at " << t;
    }
    EXPECT_LT(sunOn(kTown, 3.0), 0.1);
    EXPECT_GT(sunOn(kTown, 22.0), 0.8);
    EXPECT_GT(sunOn(kHourglass, 22.0), sunOn(kHourglass, 3.0) + 0.2);
}

TEST_F(AfterRainSky, TheForkIsInSightWhileOneLooksUp)
{
    const Bookmark& shore = scenario_.bookmarks.at(0);
    for (double t = 8.0; t <= 45.0; t += 4.0)
    {
        EXPECT_GT(seen(kFork, shore.alongM, shore.acrossM, t), 0.9) << "at " << t;
    }
}

TEST_F(AfterRainSky, TheHourglassIsInSightAndInTheSunWhenOneLooksBack)
{
    const auto other = std::ranges::find(scenario_.bookmarks, "other_shore", &Bookmark::name);
    ASSERT_NE(other, scenario_.bookmarks.end());
    ASSERT_TRUE(other->visitS.has_value());
    for (const double t : {68.0, 76.0, 84.0, 95.0, *other->visitS})
    {
        EXPECT_GT(seen(kHourglass, other->alongM, other->acrossM, t), 0.9) << "at " << t;
        EXPECT_GT(sunOn(kHourglass, t), 0.9) << "at " << t;
        EXPECT_GT(sunOn(kTown, t), 0.9) << "at " << t;
    }
}

}  // namespace
