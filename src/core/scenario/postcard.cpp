#include "StarshipSimulator/core/scenario/postcard.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <toml++/toml.hpp>

#include "StarshipSimulator/core/astro/astro_time.h"
#include "StarshipSimulator/core/habitat/gusts.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/birds.h"
#include "StarshipSimulator/core/procgen/props.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"

namespace StarshipSimulator
{

namespace
{

/// A number that reads back as exactly the same one: the shortest that does.
template <typename Real>
std::string exact(Real value)
{
    std::string text = std::format("{}", value);
    if (text.find_first_of(".eEn") == std::string::npos)
    {
        text += ".0";
    }
    return text;
}

std::string exact(const Vec3d& v)
{
    return std::format("[{}, {}, {}]", exact(v.x), exact(v.y), exact(v.z));
}

std::string exact(const Quatd& q)
{
    return std::format("[{}, {}, {}, {}]", exact(q.w), exact(q.x), exact(q.y), exact(q.z));
}

/// The first problem found in the file, if any.
using Problem = std::optional<ScenarioError>;

void report(Problem& problem, const toml::node& where, std::string message)
{
    if (!problem)
    {
        problem = ScenarioError{.message = std::move(message),
                                .line    = static_cast<int>(where.source().begin.line)};
    }
}

/// Reads one table of a postcard. Every value has its default when the key is missing, so a card
/// from an older version of the program still opens.
class CardReader
{
public:
    CardReader(const toml::table& table, std::string_view name, Problem& problem)
      : table_(&table), name_(name), problem_(&problem)
    {
    }

    void allowOnly(std::initializer_list<std::string_view> keys)
    {
        for (const auto& [key, node] : *table_)
        {
            if (std::ranges::find(keys, key.str()) == keys.end())
            {
                report(*problem_, node, std::format("unknown key '{}' in [{}]", key.str(), name_));
            }
        }
    }

    [[nodiscard]] bool absent(std::string_view key) const { return !table_->contains(key); }

    void read(std::string_view key, double& value) { number(key, value); }
    void read(std::string_view key, float& value) { number(key, value); }

    void read(std::string_view key, bool& value) { exactly(key, value, "true or false"); }
    void read(std::string_view key, std::int64_t& value) { exactly(key, value, "a whole number"); }
    void read(std::string_view key, std::string& value) { exactly(key, value, "text"); }

    /// A whole number no smaller than 0.
    template <typename Whole>
    void count(std::string_view key, Whole& value)
    {
        std::int64_t whole = static_cast<std::int64_t>(value);
        read(key, whole);
        if (whole < 0)
        {
            fail(key, "0 or more");
            return;
        }
        value = static_cast<Whole>(whole);
    }

    void read(std::string_view key, Vec3d& value)
    {
        std::array<double, 3> parts{value.x, value.y, value.z};
        if (list(key, parts))
        {
            value = Vec3d(parts[0], parts[1], parts[2]);
        }
    }

    void read(std::string_view key, Quatd& value)
    {
        std::array<double, 4> parts{value.w, value.x, value.y, value.z};
        if (!list(key, parts))
        {
            return;
        }
        const Quatd turn(parts[0], parts[1], parts[2], parts[3]);
        // As it was written, not normalized again: that could change its last digit.
        if (std::abs(glm::length(turn) - 1.0) > 1e-3)
        {
            fail(key, "a rotation: a unit quaternion, w first");
            return;
        }
        value = turn;
    }

    void fail(std::string_view key, std::string_view wanted)
    {
        if (const toml::node* node = table_->get(key))
        {
            report(*problem_, *node, std::format("'{}' in [{}] must be {}", key, name_, wanted));
        }
    }

private:
    template <typename Real>
    void number(std::string_view key, Real& value)
    {
        if (const toml::node* node = table_->get(key))
        {
            const auto read = node->is_number() ? node->value<double>() : std::nullopt;
            if (!read || !std::isfinite(*read))
            {
                fail(key, "a number");
                return;
            }
            value = static_cast<Real>(*read);
        }
    }

    template <typename Value>
    void exactly(std::string_view key, Value& value, std::string_view wanted)
    {
        if (const toml::node* node = table_->get(key))
        {
            if (const auto read = node->value_exact<Value>())
            {
                value = *read;
                return;
            }
            fail(key, wanted);
        }
    }

    template <std::size_t N>
    bool list(std::string_view key, std::array<double, N>& values)
    {
        const toml::node* node = table_->get(key);
        if (node == nullptr)
        {
            return false;
        }
        const toml::array* array = node->as_array();
        bool               good  = array != nullptr && array->size() == N;
        for (std::size_t i = 0; good && i < N; ++i)
        {
            const auto read = array->get(i)->value<double>();
            good            = read.has_value() && std::isfinite(*read);
            values.at(i)    = read.value_or(0.0);
        }
        if (!good)
        {
            fail(key, std::format("a list of {} numbers", N));
        }
        return good;
    }

    const toml::table* table_;
    std::string_view   name_;
    Problem*           problem_;
};

std::optional<PropKind> propKindNamed(std::string_view name)
{
    for (std::size_t i = 0; i < kPropKindCount; ++i)
    {
        if (name == propKindName(static_cast<PropKind>(i)))
        {
            return static_cast<PropKind>(i);
        }
    }
    return std::nullopt;
}

void readMoved(const toml::table& root, Postcard& card, Problem& problem)
{
    const toml::node* node = root.get("moved");
    if (node == nullptr)
    {
        return;
    }
    const toml::array* tables = node->as_array();
    if (tables == nullptr)
    {
        report(problem, *node, "'moved' must be a list of tables: [[moved]]");
        return;
    }
    for (const toml::node& entry : *tables)
    {
        const toml::table* table = entry.as_table();
        if (table == nullptr)
        {
            report(problem, entry, "'moved' must be a list of tables: [[moved]]");
            return;
        }
        MovedProp&  prop = card.moved.emplace_back();
        std::string kind = propKindName(prop.kind);
        CardReader  reader(*table, "moved", problem);
        reader.allowOnly({"index", "kind", "position_m", "orientation", "velocity_ms", "tint"});
        reader.count("index", prop.index);
        reader.read("kind", kind);
        reader.read("position_m", prop.position);
        reader.read("orientation", prop.orientation);
        reader.read("velocity_ms", prop.velocity);
        reader.read("tint", prop.tint);
        const auto named = propKindNamed(kind);
        if (!named)
        {
            reader.fail("kind", "a kind of prop");
        }
        prop.kind = named.value_or(prop.kind);
    }
}

void readMoment(CardReader& reader, Postcard& card)
{
    reader.allowOnly({"time", "time_us", "animation_s", "spin_rad", "gust_drift_m", "flock_drift_m",
                      "cloud_drift_m", "cloud_turn_rad", "mirror_angle_deg", "mirrors_follow_day"});
    std::string clock;
    reader.read("time", clock);
    if (!clock.empty())
    {
        if (const auto time = astro::parseIsoTime(clock))
        {
            card.time = *time;
        }
        else
        {
            reader.fail("time", "a moment such as \"2045-06-15T09:00:00Z\"");
        }
    }
    // The exact one, where it is there; the other is for people.
    reader.read("time_us", card.time.microseconds);
    reader.read("animation_s", card.animationSeconds);
    reader.read("spin_rad", card.spinPhaseRad);
    reader.read("gust_drift_m", card.gustDriftM);
    reader.read("flock_drift_m", card.flockDriftM);
    reader.read("cloud_drift_m", card.cloudDriftM);
    reader.read("cloud_turn_rad", card.cloudTurnRad);
    reader.read("mirror_angle_deg", card.mirrorAngleDeg);
    reader.read("mirrors_follow_day", card.mirrorsFollowDay);
}

void readLook(CardReader& reader, Postcard& card)
{
    reader.allowOnly({"exposure", "auto_exposure", "haze", "stars", "milky_way", "painted_colours",
                      "quality", "corner_shade"});
    reader.read("exposure", card.exposure);
    reader.read("auto_exposure", card.autoExposure);
    reader.read("haze", card.haze);
    reader.read("stars", card.starBrightness);
    reader.read("milky_way", card.milkyWay);
    reader.read("painted_colours", card.grade);
    std::string quality(qualityLevelKey(card.quality));
    reader.read("quality", quality);
    if (const auto level = qualityLevelNamed(quality))
    {
        card.quality = *level;
    }
    else
    {
        reader.fail("quality", "lighter, standard or high");
    }
    reader.read("corner_shade", card.cornerShade);
}

}  // namespace

std::expected<Postcard, ScenarioError> parsePostcard(std::string_view toml)
{
    toml::table root;
    try
    {
        root = toml::parse(toml);
    }
    catch (const toml::parse_error& e)
    {
        return std::unexpected(ScenarioError{.message = std::string(e.description()),
                                             .line    = static_cast<int>(e.source().begin.line)});
    }
    Postcard   card;
    Problem    problem;
    CardReader top(root, "top level", problem);
    top.allowOnly(
        {"postcard_version", "habitat", "camera", "moment", "weather", "look", "picture", "moved"});
    int version = 0;
    top.count("postcard_version", version);
    if (!problem && (version < 1 || version > Postcard::kFormatVersion))
    {
        return std::unexpected(ScenarioError{
            .message = version < 1 ? std::string("this is not a postcard (no postcard_version)")
                                   : std::string("this postcard is from a newer program"),
            .line    = 0});
    }
    const auto section = [&](std::string_view name) {
        static const toml::table kEmpty;
        const toml::node*        node = root.get(name);
        if (node != nullptr && node->as_table() == nullptr)
        {
            report(problem, *node, std::format("'{}' must be a table: [{}]", name, name));
        }
        const toml::table* table = node != nullptr ? node->as_table() : nullptr;
        return CardReader(table != nullptr ? *table : kEmpty, name, problem);
    };

    CardReader habitat = section("habitat");
    habitat.allowOnly({"file", "title", "seed", "generator_version"});
    habitat.read("file", card.habitatFile);
    habitat.read("title", card.habitatTitle);
    habitat.count("seed", card.seed);
    habitat.count("generator_version", card.generatorVersion);

    CardReader camera = section("camera");
    camera.allowOnly({"position_m", "orientation", "fov_deg"});
    camera.read("position_m", card.position);
    camera.read("orientation", card.orientation);
    camera.read("fov_deg", card.fovDeg);

    CardReader moment = section("moment");
    readMoment(moment, card);

    CardReader weather = section("weather");
    weather.allowOnly(
        {"held", "cloud_cover", "rain", "wetness", "mist", "wind_ms", "season_held", "season"});
    weather.read("held", card.weatherHeld);
    weather.read("cloud_cover", card.cloudCover);
    weather.read("rain", card.rain);
    weather.read("wetness", card.wetness);
    weather.read("mist", card.mist);
    weather.read("wind_ms", card.windMS);
    weather.read("season_held", card.seasonHeld);
    weather.read("season", card.season);
    if (moment.absent("gust_drift_m"))
    {
        // An older card, from when the gusts went by the wind at the time and nothing else.
        card.gustDriftM = blowGusts(0.0, static_cast<double>(card.windMS), card.animationSeconds);
    }
    if (moment.absent("flock_drift_m"))
    {
        card.flockDriftM = kFlockWind * static_cast<double>(card.windMS) * card.animationSeconds;
    }

    CardReader look = section("look");
    readLook(look, card);

    CardReader picture = section("picture");
    picture.allowOnly({"width", "height", "scale", "exposures", "long_exposure"});
    picture.count("width", card.width);
    picture.count("height", card.height);
    picture.count("scale", card.scale);
    picture.count("exposures", card.exposures);
    picture.read("long_exposure", card.longExposure);

    readMoved(root, card, problem);
    if (problem)
    {
        return std::unexpected(*problem);
    }
    if (card.habitatFile.empty())
    {
        return std::unexpected(ScenarioError{.message = "the postcard does not say which habitat "
                                                        "it is from (file in [habitat])",
                                             .line    = 0});
    }
    return card;
}

std::string serializePostcard(const Postcard& card)
{
    std::string out = std::format(
        "# A postcard from {}. To stand there again:\n"
        "#   StarshipSimulator --postcard THIS_FILE.toml\npostcard_version = {}\n",
        card.habitatTitle.empty() ? std::string("a habitat") : card.habitatTitle,
        Postcard::kFormatVersion);
    out += std::format("\n[habitat]\nfile = {}\ntitle = {}\nseed = {}\ngenerator_version = {}\n",
                       tomlString(card.habitatFile), tomlString(card.habitatTitle), card.seed,
                       card.generatorVersion);
    out += std::format(
        "\n# In the habitat's own frame: metres, and a unit quaternion with w first.\n"
        "[camera]\nposition_m = {}\norientation = {}\nfov_deg = {}\n",
        exact(card.position), exact(card.orientation), exact(card.fovDeg));
    out += std::format(
        "\n# time_us is the same moment as time, to the microsecond (since J2000); animation_s is\n"
        "# what the wind, the water, the train, the birds and the people go by.\n"
        "[moment]\ntime = {}\ntime_us = {}\nanimation_s = {}\nspin_rad = {}\ngust_drift_m = {}\n"
        "flock_drift_m = {}\ncloud_drift_m = {}\ncloud_turn_rad = {}\nmirror_angle_deg = "
        "{}\nmirrors_follow_day = {}\n",
        tomlString(astro::formatIsoTime(card.time)), card.time.microseconds,
        exact(card.animationSeconds), exact(card.spinPhaseRad), exact(card.gustDriftM),
        exact(card.flockDriftM), exact(card.cloudDriftM), exact(card.cloudTurnRad),
        exact(card.mirrorAngleDeg), card.mirrorsFollowDay);
    out += std::format(
        "\n[weather]\nheld = {}\ncloud_cover = {}\nrain = {}\nwetness = {}\nmist = {}\n"
        "wind_ms = {}\nseason_held = {}\nseason = {}\n",
        card.weatherHeld, exact(card.cloudCover), exact(card.rain), exact(card.wetness),
        exact(card.mist), exact(card.windMS), card.seasonHeld, exact(card.season));
    out += std::format(
        "\n[look]\nexposure = {}\nauto_exposure = {}\nhaze = {}\nstars = {}\nmilky_way = {}\n"
        "painted_colours = {}\nquality = {}\ncorner_shade = {}\n",
        exact(card.exposure), card.autoExposure, exact(card.haze), exact(card.starBrightness),
        exact(card.milkyWay), exact(card.grade), tomlString(qualityLevelKey(card.quality)),
        exact(card.cornerShade));
    out += std::format(
        "\n[picture]\nwidth = {}\nheight = {}\nscale = {}\nexposures = {}\nlong_exposure = {}\n",
        card.width, card.height, card.scale, card.exposures, card.longExposure);
    for (const MovedProp& prop : card.moved)
    {
        out += std::format(
            "\n[[moved]]\nindex = {}\nkind = {}\nposition_m = {}\norientation = {}\n"
            "velocity_ms = {}\ntint = {}\n",
            prop.index, tomlString(propKindName(prop.kind)), exact(prop.position),
            exact(prop.orientation), exact(prop.velocity), exact(prop.tint));
    }
    if (card.bookmark)
    {
        out += "\n# The same view as one of the habitat's own bookmarks, to copy into its file:\n";
        std::string rest = serializeBookmark(*card.bookmark);
        while (!rest.empty())
        {
            const std::size_t end = std::min(rest.find('\n'), rest.size());
            if (end > 0)
            {
                out += std::format("# {}\n", rest.substr(0, end));
            }
            rest.erase(0, end + 1);
        }
    }
    return out;
}

std::expected<Postcard, ScenarioError> loadPostcard(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return std::unexpected(
            ScenarioError{.message = std::format("cannot open {}", utf8String(path)), .line = 0});
    }
    const std::string text((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    auto              card = parsePostcard(text);
    if (!card)
    {
        card.error().message =
            std::format("{}: {}", utf8String(path.filename()), card.error().message);
    }
    return card;
}

std::expected<void, std::string> savePostcard(const Postcard&              card,
                                              const std::filesystem::path& path)
{
    std::error_code ignored;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ignored);
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << serializePostcard(card);
    file.flush();
    if (!file)
    {
        return std::unexpected(std::format("cannot write {}", utf8String(path)));
    }
    return {};
}

}  // namespace StarshipSimulator
