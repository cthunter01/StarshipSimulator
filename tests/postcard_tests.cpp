#include "StarshipSimulator/core/scenario/postcard.h"

#include <cstddef>
#include <numbers>
#include <string>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/astro/astro_time.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/props.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/core/scenario/scenario.h"

namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

/// A card full of numbers that have no short way of being written.
Postcard sample()
{
    Postcard card;
    card.habitatFile  = "presets/kalpana_one.toml";
    card.habitatTitle = "Kalpana \"One\"";
    card.seed         = 4711;
    card.position     = Vec3d(-250.0 / 3.0, std::numbers::sqrt2 * 100.0, 1.0 / 7.0);
    card.orientation  = glm::angleAxis(0.7, glm::normalize(Vec3d(0.2, -0.3, 1.0)));
    card.fovDeg       = 31.417F / 1.1F;
    card.time         = astro::fromCalendar({.year = 2045, .month = 6, .day = 15, .hour = 9});
    card.time.microseconds += 123457;
    card.animationSeconds = 286.6 + (1.0 / 60.0);
    card.spinPhaseRad     = 0.1 + 0.2;
    card.gustDriftM       = 1000.0 / 7.0;
    card.flockDriftM      = 1000.0 / 11.0;
    card.cloudDriftM      = 1.0e-7 / 3.0;
    card.mirrorAngleDeg   = 47.3F;
    card.mirrorsFollowDay = false;
    card.weatherHeld      = true;
    card.cloudCover       = 0.35F;
    card.windMS           = 3.0F;
    card.exposure         = 1.0F / 3.0F;
    card.quality          = QualityLevel::HIGH;
    card.width            = 1920;
    card.height           = 1080;
    card.scale            = 2;
    card.exposures        = 16;
    card.moved            = {{.index       = 3,
                              .kind        = PropKind::HAY_BALE,
                              .position    = Vec3d(1.1, 2.2, 3.3),
                              .orientation = glm::angleAxis(0.3, Vec3d(0.0, 0.0, 1.0)),
                              .velocity    = Vec3d(0.0, -0.1, 0.0),
                              .tint        = 0.25}};
    return card;
}

Bookmark myView()
{
    Bookmark view;
    view.name    = "mine";
    view.caption = "A place";
    view.alongM  = -160.0;
    return view;
}

TEST(Postcard, ComesBackToTheLastBit)
{
    Postcard card   = sample();
    card.bookmark   = myView();
    const auto read = parsePostcard(serializePostcard(card));
    ASSERT_TRUE(read.has_value()) << read.error().describe();
    EXPECT_EQ(read->habitatFile, card.habitatFile);
    EXPECT_EQ(read->habitatTitle, card.habitatTitle);
    EXPECT_EQ(read->seed, card.seed);
    // Exactly, not nearly: the picture depends on every bit of them.
    EXPECT_EQ(read->position, card.position);
    EXPECT_EQ(read->orientation, card.orientation);
    EXPECT_EQ(read->fovDeg, card.fovDeg);
    EXPECT_EQ(read->time, card.time);
    EXPECT_EQ(read->animationSeconds, card.animationSeconds);
    EXPECT_EQ(read->spinPhaseRad, card.spinPhaseRad);
    EXPECT_EQ(read->gustDriftM, card.gustDriftM);
    EXPECT_EQ(read->flockDriftM, card.flockDriftM);
    EXPECT_EQ(read->cloudDriftM, card.cloudDriftM);
    EXPECT_EQ(read->mirrorAngleDeg, card.mirrorAngleDeg);
    EXPECT_FALSE(read->mirrorsFollowDay);
    EXPECT_TRUE(read->weatherHeld);
    EXPECT_EQ(read->cloudCover, card.cloudCover);
    EXPECT_EQ(read->exposure, card.exposure);
    EXPECT_EQ(read->quality, QualityLevel::HIGH);
    EXPECT_EQ(read->width, 1920);
    EXPECT_EQ(read->scale, 2);
    EXPECT_EQ(read->exposures, 16);
    ASSERT_EQ(read->moved.size(), 1U);
    EXPECT_EQ(read->moved[0].index, 3U);
    EXPECT_EQ(read->moved[0].kind, PropKind::HAY_BALE);
    EXPECT_EQ(read->moved[0].position, card.moved[0].position);
    EXPECT_EQ(read->moved[0].orientation, card.moved[0].orientation);
    EXPECT_FALSE(read->bookmark.has_value());  // only a comment, for copying
    // Written again it is the same card, but for that comment.
    card.bookmark.reset();
    EXPECT_EQ(serializePostcard(*read), serializePostcard(card));
}

TEST(Postcard, HoldsTheViewAsABookmarkToCopy)
{
    Postcard card          = sample();
    card.bookmark          = myView();
    const std::string text = serializePostcard(card);
    EXPECT_NE(text.find("# [[bookmarks]]\n# name = \"mine\"\n"), std::string::npos);
    EXPECT_NE(text.find("# along_m = -160.0\n"), std::string::npos);
}

TEST(Postcard, AnOlderOneHasTheGustsAndTheBirdsWhereTheyWere)
{
    // Before their ways were added up they were the wind at the time by the seconds gone by.
    std::string text = serializePostcard(sample());
    for (const char* key : {"gust_drift_m", "flock_drift_m"})
    {
        const std::size_t line = text.find(key);
        ASSERT_NE(line, std::string::npos) << key;
        text.erase(line, text.find('\n', line) + 1 - line);
    }
    const auto read = parsePostcard(text);
    ASSERT_TRUE(read.has_value()) << read.error().describe();
    EXPECT_NEAR(read->gustDriftM, 3.0 * sample().animationSeconds, 1e-9);
    EXPECT_NEAR(read->flockDriftM, 0.35 * 3.0 * sample().animationSeconds, 1e-6);
}

TEST(Postcard, SaysWhatIsWrongWithAFile)
{
    EXPECT_NE(parsePostcard("title = 1").error().message.find("unknown key"), std::string::npos);
    EXPECT_NE(parsePostcard("").error().message.find("not a postcard"), std::string::npos);
    EXPECT_NE(parsePostcard("postcard_version = 99").error().message.find("newer"),
              std::string::npos);
    EXPECT_NE(parsePostcard("postcard_version = 1").error().message.find("which habitat"),
              std::string::npos);
    const std::string start = "postcard_version = 1\n[habitat]\nfile = \"a.toml\"\n";
    EXPECT_TRUE(parsePostcard(start).has_value());  // everything else has a default
    EXPECT_FALSE(parsePostcard(start + "[camera]\nposition_m = [1.0, 2.0]").has_value());
    EXPECT_FALSE(parsePostcard(start + "[camera]\norientation = [1.0, 1.0, 0.0, 0.0]").has_value());
    EXPECT_FALSE(parsePostcard(start + "[look]\nquality = \"ultra\"").has_value());
    EXPECT_FALSE(parsePostcard(start + "[[moved]]\nindex = -1").has_value());
    const auto wrong = parsePostcard(start + "[camera]\nfov_deg = \"wide\"");
    ASSERT_FALSE(wrong.has_value());
    EXPECT_EQ(wrong.error().line, 5);
}

}  // namespace
