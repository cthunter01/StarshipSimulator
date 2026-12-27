#include "StarshipSimulator/core/app_options.h"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/astro/astro_time.h"
#include "StarshipSimulator/core/astro/ephemeris.h"
#include "StarshipSimulator/core/benchmark_route.h"
#include "StarshipSimulator/core/habitat/weather.h"
#include "StarshipSimulator/core/parse_number.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/core/utf8_path.h"

namespace StarshipSimulator
{

namespace
{

std::vector<std::string_view> split(std::string_view text, char separator)
{
    std::vector<std::string_view> parts;
    std::size_t                   start = 0;
    while (true)
    {
        const std::size_t end = text.find(separator, start);
        parts.push_back(text.substr(start, end == std::string_view::npos ? end : end - start));
        if (end == std::string_view::npos)
        {
            return parts;
        }
        start = end + 1;
    }
}

std::expected<WindowSize, std::string> parseWindowSize(std::string_view text)
{
    const auto parts = split(text, 'x');
    if (parts.size() == 2)
    {
        const auto width  = parseInt(parts[0]);
        const auto height = parseInt(parts[1]);
        if (width && height && *width > 0 && *height > 0)
        {
            return WindowSize{.width = *width, .height = *height};
        }
    }
    return std::unexpected(
        std::format("--size expects WIDTHxHEIGHT, e.g. 1920x1080, got '{}'", text));
}

/// T@2 (a tap two seconds in), W@5-9 (held), in a list with commas.
std::expected<std::vector<KeyPress>, std::string> parseKeys(std::string_view text)
{
    std::vector<KeyPress> keys;
    for (const std::string_view part : split(text, ','))
    {
        const std::size_t at = part.rfind('@');
        if (at != std::string_view::npos && at > 0)
        {
            const auto when = split(part.substr(at + 1), '-');
            const auto from = parseDouble(when.front());
            const auto till = parseDouble(when.back());
            if (when.size() <= 2 && from && till && *from >= 0.0 && *till >= *from)
            {
                keys.push_back(
                    {.key = std::string(part.substr(0, at)), .atS = *from, .untilS = *till});
                continue;
            }
        }
        return std::unexpected(
            std::format("--keys expects a list such as T@2,W@5-9,QUIT@12, got '{}'", part));
    }
    return keys;
}

std::expected<CameraPose, std::string> parseCameraPose(std::string_view text)
{
    const auto          parts = split(text, ',');
    std::vector<double> values;
    for (const std::string_view part : parts)
    {
        const auto value = parseDouble(part);
        if (!value)
        {
            break;
        }
        values.push_back(*value);
    }
    if (values.size() != 5 || parts.size() != 5)
    {
        return std::unexpected(
            std::format("--camera expects x,y,z,yaw,pitch (metres, degrees), got '{}'", text));
    }
    return CameraPose{
        .x = values[0], .y = values[1], .z = values[2], .yawDeg = values[3], .pitchDeg = values[4]};
}

bool isSkyOption(std::string_view name)
{
    return name == "--time" || name == "--time-scale" || name == "--look-at" || name == "--fov";
}

/// Options about the sky and the view of it.
std::expected<void, std::string> applySkyOption(AppOptions& options, std::string_view name,
                                                std::string_view value)
{
    if (name == "--time")
    {
        auto time = astro::parseIsoTime(value);
        if (!time)
        {
            return std::unexpected(std::format("--time: {}", time.error()));
        }
        options.startTime = *time;
    }
    else if (name == "--time-scale")
    {
        const auto scale = parseDouble(value);
        if (!scale || *scale < 0.0 || *scale > 1.0e7)
        {
            return std::unexpected(
                std::format("--time-scale expects a factor of 0..10000000, got '{}'", value));
        }
        options.timeScale = scale;
    }
    else if (name == "--look-at")
    {
        if (value.empty() || astro::bodyFromName(value) == astro::Body::SUN)
        {
            return std::unexpected(std::format(
                "--look-at expects a planet, the Moon, a star or 'partner', got '{}' (the Sun "
                "is always behind the mirrors)",
                value));
        }
        options.lookAt = std::string(value);
    }
    else if (name == "--fov")
    {
        const auto fov = parseDouble(value);
        if (!fov || *fov < 1.0 || *fov > 120.0)
        {
            return std::unexpected(std::format(
                "--fov expects a vertical field of view of 1..120 degrees, got '{}'", value));
        }
        options.fieldOfViewDeg = fov;
    }
    return {};
}

/// How many pictures --capture takes, when, and how large.
std::expected<void, std::string> applyCaptureOption(AppOptions& options, std::string_view name,
                                                    std::string_view value)
{
    const auto number = parseInt(value);
    if (name == "--capture-frames")
    {
        if (!number || *number < 1)
        {
            return std::unexpected(
                std::format("--capture-frames expects a positive number, got '{}'", value));
        }
        options.captureFrames = *number;
        return {};
    }
    const int most = name == "--capture-scale" ? 4 : 10000;
    if (!number || *number < 1 || *number > most)
    {
        return std::unexpected(
            std::format("{} expects a number of 1..{}, got '{}'", name, most, value));
    }
    if (name == "--capture-scale")
    {
        options.captureScale = number;
    }
    else
    {
        (name == "--capture-count" ? options.captureCount : options.captureEvery) = *number;
    }
    return {};
}

/// The benchmark's routes, by name.
std::string knownRoutes()
{
    std::string known;
    for (const BenchmarkRoute& route : benchmarkRoutes())
    {
        known += std::format("{}{}", known.empty() ? "" : ", ", route.name);
    }
    return known;
}

/// What to show when the program starts.
std::expected<void, std::string> applyShowOption(AppOptions& options, std::string_view name,
                                                 std::string_view value)
{
    if (name == "--journey")
    {
        const auto seconds = parseDouble(value);
        if (!seconds || *seconds < 0.0 || *seconds > 600.0)
        {
            return std::unexpected(
                std::format("--journey expects seconds from its start (0..600), got '{}'", value));
        }
        options.journeyAtS = seconds;
    }
    else if (name == "--keys")
    {
        auto keys = parseKeys(value);
        if (!keys)
        {
            return std::unexpected(keys.error());
        }
        options.keys = std::move(*keys);
    }
    else if (name == "--quality")
    {
        const auto level = qualityLevelNamed(value);
        if (!level)
        {
            return std::unexpected(
                std::format("--quality expects lighter, standard or high, got '{}'", value));
        }
        options.quality = level;
    }
    else if (name == "--route")
    {
        if (benchmarkRouteNamed(value) == nullptr)
        {
            return std::unexpected(
                std::format("--route expects one of the benchmark's routes ({}), got '{}'",
                            knownRoutes(), value));
        }
        options.route = std::string(value);
    }
    else if (name == "--tour")
    {
        options.tour = std::string(value);
    }
    else if (name == "--panel")
    {
        if (value != "editor" && value != "gallery" && value != "almanac")
        {
            return std::unexpected(
                std::format("--panel expects editor, gallery or almanac, got '{}'", value));
        }
        options.panels.emplace_back(value);
    }
    return {};
}

std::expected<void, std::string> applyValueOption(AppOptions& options, std::string_view name,
                                                  std::string_view value)
{
    if (name == "--size")
    {
        auto size = parseWindowSize(value);
        if (!size)
        {
            return std::unexpected(size.error());
        }
        options.windowSize = *size;
    }
    else if (name == "--camera")
    {
        auto pose = parseCameraPose(value);
        if (!pose)
        {
            return std::unexpected(pose.error());
        }
        options.camera = *pose;
    }
    else if (name == "--capture")
    {
        options.capturePath = pathFromUtf8(value);
    }
    else if (name == "--scenario")
    {
        options.scenarioPath = pathFromUtf8(value);
    }
    else if (name == "--postcard")
    {
        options.postcardPath = pathFromUtf8(value);
    }
    else if (name == "--view")
    {
        options.view = std::string(value);
    }
    else if (name == "--mirror")
    {
        const auto angle = parseDouble(value);
        if (!angle || *angle < 0.0 || *angle > 180.0)
        {
            return std::unexpected(
                std::format("--mirror expects an angle in degrees (0..180), got '{}'", value));
        }
        options.mirrorAngleDeg = angle;
    }
    else if (name == "--weather")
    {
        if (!weatherNamed(value))
        {
            return std::unexpected(
                std::format("--weather expects clear, fair, cloudy, overcast, mist, rain, "
                            "after_rain or storm, got '{}'",
                            value));
        }
        options.weather = std::string(value);
    }
    else if (name.starts_with("--capture-"))
    {
        return applyCaptureOption(options, name, value);
    }
    else if (isSkyOption(name))
    {
        return applySkyOption(options, name, value);
    }
    else
    {
        return applyShowOption(options, name, value);
    }
    return {};
}

/// Applies a flag without a value; returns false if it is not one.
bool applyFlag(AppOptions& options, std::string_view name)
{
    if (name == "-h" || name == "--help")
    {
        options.showHelp = true;
    }
    else if (name == "--gpu-debug" || name == "--no-gpu-debug")
    {
        options.gpuDebug = name == "--gpu-debug";
    }
    else if (name == "--no-vsync" || name == "--vsync")
    {
        options.vsync = name == "--vsync";
    }
    else if (name == "--capture-ui")
    {
        options.captureUi = true;
    }
    else if (name == "--benchmark")
    {
        options.benchmark = true;
    }
    else if (name == "--mute")
    {
        options.mute = true;
    }
    else if (name == "--lighter")
    {
        options.quality = QualityLevel::LIGHTER;
    }
    else
    {
        return false;
    }
    return true;
}

bool takesValue(std::string_view name)
{
    return name == "--size" || name == "--camera" || name == "--capture" ||
           name == "--capture-frames" || name == "--capture-scale" || name == "--capture-count" ||
           name == "--capture-every" || name == "--scenario" || name == "--postcard" ||
           name == "--view" || name == "--mirror" || name == "--weather" || name == "--panel" ||
           name == "--tour" || name == "--journey" || name == "--keys" || name == "--quality" ||
           name == "--route" || isSkyOption(name);
}

}  // namespace

std::optional<Weather> weatherNamed(std::string_view name)
{
    Weather weather;
    if (name == "clear")
    {
        weather.cloudCover = 0.02;
    }
    else if (name == "fair")
    {
        weather.cloudCover = 0.35;
    }
    else if (name == "cloudy")
    {
        weather.cloudCover = 0.7;
    }
    else if (name == "overcast")
    {
        weather.cloudCover = 1.0;
    }
    else if (name == "mist")
    {
        weather.cloudCover = 0.2;
        weather.mist       = 0.9;
    }
    else if (name == "rain")
    {
        weather.cloudCover = 0.9;
        weather.rain       = 0.5;
        weather.wetness    = 0.8;
        weather.mist       = 0.25;
    }
    else if (name == "after_rain")
    {
        // The shower has just gone over: broken cloud, everything still wet, mist in the hollows.
        weather.cloudCover  = 0.42;
        weather.wetness     = 0.85;
        weather.mist        = 0.08;
        weather.windAlongMS = 3.0;
    }
    else if (name == "storm")
    {
        weather.cloudCover  = 1.0;
        weather.rain        = 1.0;
        weather.wetness     = 1.0;
        weather.mist        = 0.15;
        weather.windAlongMS = 14.0;
    }
    else
    {
        return std::nullopt;
    }
    return weather;
}

std::expected<AppOptions, std::string> parseAppOptions(std::span<const std::string_view> args)
{
    AppOptions options;
    if (std::ranges::find(args, "--route") != args.end())
    {
        // Timed along a route: as fast as it goes and at one size, unless something else is asked
        // for, so that one short command gives numbers to compare.
        options.benchmark  = true;
        options.vsync      = false;
        options.windowSize = WindowSize{.width = 1920, .height = 1080};
    }
    for (std::size_t i = 0; i < args.size(); ++i)
    {
        const std::string_view arg = args[i];
        if (applyFlag(options, arg))
        {
            continue;
        }
        if (!takesValue(arg))
        {
            return std::unexpected(std::format("unknown option '{}' (see --help)", arg));
        }
        if (i + 1 >= args.size())
        {
            return std::unexpected(std::format("{} needs a value", arg));
        }
        ++i;
        if (auto applied = applyValueOption(options, arg, args[i]); !applied)
        {
            return std::unexpected(applied.error());
        }
    }
    return options;
}

std::filesystem::path sequencePath(const std::filesystem::path& path, int index, int count)
{
    if (count <= 1)
    {
        return path;
    }
    std::filesystem::path numbered = path;
    numbered.replace_filename(pathFromUtf8(
        std::format("{}_{:03}{}", utf8String(path.stem()), index, utf8String(path.extension()))));
    return numbered;
}

std::string_view appUsage()
{
    return R"(Usage: StarshipSimulator [options]

Options:
  -h, --help               Show this help
  --scenario FILE.toml     Habitat to load (default: data/presets/after_rain.toml; beside it are
                           island_three, kalpana_one, island_one, stanford_torus and
                           coriolis_playground)
  --view NAME              Start at one of the habitat's bookmarks (shore, reveal, other_shore,
                           crossing, blue_hour; Kalpana One: river_cut, far_bank; Island
                           Three: promenade), on its train (train), or at a viewpoint: valley,
                           lookup, window, river, lake, town, street, rooftops, tram, lift, hub,
                           endcap, ramp, sunward, axis, overview, pole (a sphere's polar
                           window), spoke (half way up a torus's spoke)
  --postcard FILE.toml     Go back to where a photograph was taken, and when: the file photo mode
                           (F2) writes beside each picture. With --capture it takes it again.
                           --time, --fov, --weather, --mirror, --quality and --size change just
                           that about it
  --camera x,y,z,yaw,pitch Start at this eye position (m, habitat frame) and view (degrees)
  --mirror DEG             Hold the mirrors at this angle instead of following the day schedule:
                           45 = noon, 90 = sunset, over 90 = night
  --time DATE              Start at this moment (UTC), e.g. 2045-06-15T21:30
  --time-scale N           Run the clock N times faster (0 pauses it; the spin stays real)
  --look-at NAME            Look out of a window at earth, moon, a planet, a star (e.g. Vega)
                           or the partner cylinder ("partner")
  --fov DEG                Vertical field of view (default 70; B toggles binoculars)
  --weather NAME           Hold the weather: clear, fair, cloudy, overcast, mist, rain,
                           after_rain, storm
  --size WxH               Window size, e.g. 1920x1080
  --no-vsync               Present as fast as possible (mailbox or immediate); --vsync holds
                           frames to the display, as it does by itself
  --mute                   No sound (captures and benchmarks are always silent)
  --quality LEVEL          lighter (for slower machines: under half the pixels, enlarged to the
                           window, coarser shadows, no shade in corners, thinner grass far out,
                           simpler reflections, loose stones and rail clips only close by),
                           standard, or high (for a fast desktop: finer shadows and shade in
                           corners, half as far again to the grass, flowers and pebbles, twice as
                           far to the track's stones, clips and bogies, finer reflections)
  --lighter                The same as --quality lighter
  --gpu-debug              SDL_GPU debug mode and Vulkan validation (default in Debug builds)
  --no-gpu-debug           Disable it
  --capture FILE.png       Render, save a screenshot to FILE.png, then exit
  --capture-frames N       Frames to render before the capture (default 90)
  --capture-scale N        Supersampling of the picture, 1..4 (1: exactly what the window shows)
  --capture-count N        Save N pictures in a row, numbered FILE_000.png, FILE_001.png, ...
  --capture-every N        Frames (of 1/60 s) from one to the next (default 6)
  --capture-ui             Include the HUD in the capture
  --panel NAME             Open a panel at startup (editor, gallery or almanac); repeatable
  --tour N|NAME            Set off on a guided tour at startup (1, 2, 3, or part of its name)
  --journey SECONDS        Set off on the habitat's guided crossing, this far into it (0: the
                           beginning)
  --keys LIST              Press keys by themselves, to check what they do: T@2 taps T two
                           seconds in, W@5-9 holds W, "Left Ctrl@1-9" crouches, WHEEL_UP@3
                           scrolls a step, QUIT@12 closes the window
  --benchmark              Fly a fixed tour of viewpoints (or with --journey the crossing),
                           print frame times, then exit
  --route NAME             The benchmark along a short route instead, drawing the same frames on
                           every machine; prints the median, 95th and 99th percentiles and what
                           they were measured on. up_close: a passing train, the shore from low
                           down, then up to the land overhead. By itself it is run in Kalpana One
                           at 1920x1080, not held to the display; --scenario, --size, --quality
                           and --vsync change that

Controls:
  Click the view to capture the mouse, Esc to release it
  WASD move, Shift run, Space jump (walk) or rise (fly), Ctrl held crouch (walk) or descend (fly)
  1..9 the habitat's bookmarked views, J its guided crossing (any movement key takes over)
  T a seat on the train, and off again
  F walk/fly, G throw a ball, C comfort mode (no Coriolis on you), mouse wheel fly speed
  I identify the star, planet or moon under the crosshair, B binoculars
  P pause the clock, comma/period slower/faster time
  K almanac, F2 photo mode, Tab habitat editor, F1 HUD, F5 reload shaders, F12 screenshot
  In photo mode the world stands still: P lets it run, comma/period move the moment, mouse wheel
  the lens, Q/E tilt, R level, L a long exposure, F12 takes the picture and writes its
  postcard, F2 goes back
)";
}

}  // namespace StarshipSimulator
