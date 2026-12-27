#include "StarshipSimulator/core/habitat/cloud_deck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/app_options.h"
#include "StarshipSimulator/core/even_steps.h"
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

// The skies of After Rain and Island Three are arranged: the clouds are placed so that the light
// and the two lakes are seen when they should be. These follow the light and the lines of sight
// through the deck.
namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

struct Place
{
    double alongM;
    double acrossM;
    double halfAlongM;
    double halfAcrossM;
    int    band = 0;
};

constexpr Place kHourglass{
    .alongM = 1800.0, .acrossM = 700.0, .halfAlongM = 560.0, .halfAcrossM = 260.0};
constexpr Place kTown{
    .alongM = 2130.0, .acrossM = 890.0, .halfAlongM = 170.0, .halfAcrossM = 130.0};
constexpr Place kShorePath{
    .alongM = 1500.0, .acrossM = 680.0, .halfAlongM = 90.0, .halfAcrossM = 50.0};
constexpr Place kFork{
    .alongM = -4483.0, .acrossM = -1250.0, .halfAlongM = 520.0, .halfAcrossM = 330.0};

class ArrangedSky : public ::testing::Test
{
protected:
    /// `hour`: the bookmarks' and the journey's.
    ArrangedSky(const char* preset, double hour)
      : scenario_(
            loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" / preset).value()),
        geometry_(scenario_.habitat),
        map_(makeHabitatClouds(geometry_, scenario_.climate)),
        weather_(weatherNamed("after_rain").value()),
        mirrors_(degreesToRadians(scheduledMirrorAngleDeg(scenario_.day, hour))),
        beams_(sunBeams(geometry_, mirrors_))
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
        for (const double a : evenSteps(-1.0, 1.1, 0.2))
        {
            for (const double c : evenSteps(-1.0, 1.1, 0.2))
            {
                if ((a * a) + (c * c) > 1.0)
                {
                    continue;
                }
                ++all;
                found += clear(ground(place.alongM + (a * place.halfAlongM),
                                      place.acrossM + (c * place.halfAcrossM), place.band))
                             ? 1
                             : 0;
            }
        }
        return static_cast<double>(found) / all;
    }

    [[nodiscard]] Vec3d ground(double alongM, double acrossM, int band = 0) const
    {
        const SurfaceSpot spot = geometry_.band(band).toSurface(Vec2d(acrossM, alongM));
        return geometry_.surfacePoint(spot.z, spot.theta);
    }

    /// How much of a place is in the sun this long into a visit.
    [[nodiscard]] double sunOn(const Place& place, double seconds) const
    {
        return share(place, [&](const Vec3d& p) {
            // Between valleys each window has its own beam; a cylinder lit from its end has one.
            const std::optional<int> window = dominantBeam(geometry_, mirrors_, p);
            const auto beam = geometry_.stripCount() > 0
                                  ? std::ranges::find(beams_, window.value_or(-1), &SunBeam::window)
                                  : beams_.begin();
            return beam != beams_.end() &&
                   !cloudAt(sunThroughDeck(geometry_, scenario_.climate, *beam, p), seconds);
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
    [[nodiscard]] double seen(const Place& place, const Bookmark& from, double seconds) const
    {
        const Vec3d eye =
            ground(from.alongM, from.acrossM, from.band.value_or(scenario_.start.band));
        return share(place, [&](const Vec3d& p) {
            return std::ranges::none_of(throughDeck(eye, p),
                                        [&](const Vec3d& at) { return cloudAt(at, seconds); });
        });
    }

    Scenario             scenario_;
    HabitatGeometry      geometry_;
    CloudMap             map_;
    Weather              weather_;
    double               mirrors_ = 0.0;
    std::vector<SunBeam> beams_;
};

class AfterRainSky : public ArrangedSky
{
protected:
    AfterRainSky() : ArrangedSky("after_rain.toml", 15.5) { }
};

class IslandThreeSky : public ArrangedSky
{
protected:
    IslandThreeSky() : ArrangedSky("island_three.toml", 16.25) { }

    static constexpr Place kLake{
        .alongM = 5276.0, .acrossM = -666.0, .halfAlongM = 460.0, .halfAcrossM = 420.0, .band = 1};
    static constexpr Place kHillTown{
        .alongM = 5122.0, .acrossM = -1114.0, .halfAlongM = 220.0, .halfAcrossM = 170.0, .band = 1};
    static constexpr Place kFarLake{
        .alongM = 5250.0, .acrossM = 350.0, .halfAlongM = 850.0, .halfAcrossM = 470.0, .band = 0};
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
    for (const double t : evenSteps(8.0, 45.0, 4.0))
    {
        EXPECT_GT(seen(kFork, shore, t), 0.9) << "at " << t;
    }
}

TEST_F(AfterRainSky, TheHourglassIsInSightAndInTheSunWhenOneLooksBack)
{
    const auto other = std::ranges::find(scenario_.bookmarks, "other_shore", &Bookmark::name);
    ASSERT_NE(other, scenario_.bookmarks.end());
    ASSERT_TRUE(other->visitS.has_value());
    for (const double t : {68.0, 76.0, 84.0, 95.0, *other->visitS})
    {
        EXPECT_GT(seen(kHourglass, *other, t), 0.9) << "at " << t;
        EXPECT_GT(sunOn(kHourglass, t), 0.9) << "at " << t;
        EXPECT_GT(sunOn(kTown, t), 0.9) << "at " << t;
    }
}

TEST_F(IslandThreeSky, TheNextValleysLakeIsInSightWhileOneLooksUp)
{
    for (const double t : evenSteps(6.0, 40.0, 4.0))
    {
        EXPECT_GT(seen(kFarLake, scenario_.bookmarks.at(0), t), 0.85) << "at " << t;
    }
}

TEST_F(IslandThreeSky, TheFirstLakeAndItsTownAreInSightAndInTheSunWhenOneLooksBack)
{
    const auto other = std::ranges::find(scenario_.bookmarks, "other_shore", &Bookmark::name);
    ASSERT_NE(other, scenario_.bookmarks.end());
    ASSERT_TRUE(other->visitS.has_value());
    for (const double t : {68.0, 80.0, 95.0, *other->visitS})
    {
        EXPECT_GT(seen(kLake, *other, t), 0.85) << "at " << t;
        EXPECT_GT(sunOn(kLake, t), 0.85) << "at " << t;
        EXPECT_GT(sunOn(kHillTown, t), 0.85) << "at " << t;
    }
}

}  // namespace
