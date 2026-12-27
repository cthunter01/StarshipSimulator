#include "Application.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <print>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include "SdlInput.h"
#include "StarshipSimulator/audio/AudioDevice.h"
#include "StarshipSimulator/core/almanac.h"
#include "StarshipSimulator/core/app_options.h"
#include "StarshipSimulator/core/astro/astro_time.h"
#include "StarshipSimulator/core/astro/ephemeris.h"
#include "StarshipSimulator/core/astro/sky_objects.h"
#include "StarshipSimulator/core/astro/star_catalog.h"
#include "StarshipSimulator/core/audio/Recordings.h"
#include "StarshipSimulator/core/audio/Soundscape.h"
#include "StarshipSimulator/core/benchmark_route.h"
#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/gpu_abi/shadow_cascades.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/gpu_abi/viaduct_image.h"
#include "StarshipSimulator/core/habitat/Enclosure.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/cloud_deck.h"
#include "StarshipSimulator/core/habitat/day_schedule.h"
#include "StarshipSimulator/core/habitat/gusts.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/metrics.h"
#include "StarshipSimulator/core/habitat/mirror_optics.h"
#include "StarshipSimulator/core/habitat/weather.h"
#include "StarshipSimulator/core/journey.h"
#include "StarshipSimulator/core/log.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/Passenger.h"
#include "StarshipSimulator/core/physics/PlayerController.h"
#include "StarshipSimulator/core/physics/RotatingFrame.h"
#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/birds.h"
#include "StarshipSimulator/core/procgen/buildings.h"
#include "StarshipSimulator/core/procgen/clouds.h"
#include "StarshipSimulator/core/procgen/enclosure_mesh.h"
#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/core/procgen/habitat_mesher.h"
#include "StarshipSimulator/core/procgen/hull_mesh.h"
#include "StarshipSimulator/core/procgen/people.h"
#include "StarshipSimulator/core/procgen/props.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/star_field.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/procgen/trees.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/tour.h"
#include "StarshipSimulator/core/utf8_path.h"
#include "StarshipSimulator/physics/PhysicsWorld.h"
#include "StarshipSimulator/render/GpuBirds.h"
#include "StarshipSimulator/render/GpuDevice.h"
#include "StarshipSimulator/render/GpuGroundCover.h"
#include "StarshipSimulator/render/GpuLandscape.h"
#include "StarshipSimulator/render/GpuPeople.h"
#include "StarshipSimulator/render/GpuProps.h"
#include "StarshipSimulator/render/GpuSettlements.h"
#include "StarshipSimulator/render/GpuTransit.h"
#include "StarshipSimulator/render/GpuTrees.h"
#include "StarshipSimulator/render/GpuWorld.h"
#include "StarshipSimulator/render/Renderer.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/passes/EyePass.h"
#include "StarshipSimulator/render/passes/MarkerPass.h"
#include "app_paths.h"
#include "hud.h"
#include "photo_mode.h"
#include "sky_loader.h"

namespace StarshipSimulator
{

namespace
{

constexpr double        kLookSensitivity      = 0.0022;  // radians per pixel of mouse motion
constexpr double        kWheelStep            = 1.25;    // fly speed factor per scroll step
constexpr double        kMinFlySpeed          = 1.0;     // m/s
constexpr double        kMaxFlySpeed          = 3000.0;  // m/s
constexpr double        kStatsSmoothing       = 0.05;    // exponential moving average weight
constexpr int           kDefaultWidth         = 1600;
constexpr int           kDefaultHeight        = 900;
constexpr std::size_t   kStarCount            = 9000;
constexpr std::uint64_t kStarSeed             = 20260918;
constexpr double        kThrowSpeed           = 12.0;  // m/s
constexpr double        kBallRadius           = 0.12;  // m (PropKind::BALL)
constexpr std::size_t   kMaxThrownBalls       = 12;    // older ones vanish
constexpr double        kKickReach            = 2.5;   // m
constexpr double        kPathStep             = 0.05;  // s between trajectory dots
constexpr double        kMaxFlightTime        = 60.0;  // s
constexpr double        kOpenViewM            = 30.0;  // room enough in front of a view
constexpr double        kBenchmarkViewSeconds = 3.0;
constexpr double        kBenchmarkWarmup      = 0.5;
constexpr double        kBenchmarkPanRate     = degreesToRadians(20.0);  // per second
constexpr std::array<std::string_view, 9> kBenchmarkViews{
    "valley", "river", "town", "lookup", "window", "ramp", "sunward", "axis", "overview"};
constexpr Vec3d  kNorth(0.0, 0.0, 1.0);       // the "north" of the look rig: toward the sunward end
constexpr double kStarMagnitudeLimit = 7.5;   // a little fainter than the naked eye in a dark sky
constexpr double kMilkyWayScale      = 0.02;  // NASA's map (0..1) to scene radiance
constexpr double kAfterglowLevel     = 0.07;  // the blue hour's light, against full day
constexpr double kDuskExposure       = 1.4;   // and how much more at dusk than the light alone asks
constexpr double kNightExposure      = 60.0;  // how far the view brightens in darkness
// Flying nearer the axis than this share of the radius, the view holds still while "up" swings
// round.
constexpr double kFreeViewShare = 0.5;

/// How fast a leftover roll of the view is eased away (radians a second).
double rollBack(double roll)
{
    return std::clamp(1.1 * std::abs(roll), 0.02, 0.7);
}

constexpr double kCaptionSeconds     = 11.0;  // how long a view's caption stays
constexpr double kDayExposure        = 0.84;  // full sunlight on grass lands at middle grey
constexpr double kLabelSeconds       = 8.0;   // how long an identified name stays up
constexpr double kLabelFadeSeconds   = 2.0;
constexpr float  kBinocularsFovDeg   = 8.0F;
constexpr float  kNormalFovDeg       = 70.0F;
constexpr double kCaptureStepSeconds = 1.0 / 60.0;

SDL_Window* createWindow(const AppOptions& options)
{
    const WindowSize size =
        options.windowSize.value_or(WindowSize{.width = kDefaultWidth, .height = kDefaultHeight});
    SDL_Window* window = SDL_CreateWindow("StarshipSimulator", size.width, size.height,
                                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (window == nullptr)
    {
        throw std::runtime_error(std::format("Cannot create the window: {}", SDL_GetError()));
    }
    return window;
}

GpuDeviceOptions deviceOptions(const AppOptions& options)
{
#ifdef NDEBUG
    constexpr bool kDebugBuild = false;
#else
    constexpr bool kDebugBuild = true;
#endif
    return {.debug = options.gpuDebug.value_or(kDebugBuild), .vsync = options.vsync};
}

}  // namespace

std::filesystem::path dataDirectory()
{
    const char* base = SDL_GetBasePath();
    return (base != nullptr ? pathFromUtf8(base) : std::filesystem::current_path()) / "data";
}

std::filesystem::path userDirectory()
{
    std::filesystem::path directory = std::filesystem::current_path();
    if (char* prefPath = SDL_GetPrefPath("", "StarshipSimulator"); prefPath != nullptr)
    {
        directory = pathFromUtf8(prefPath);
        SDL_free(prefPath);
    }
    return directory;
}

namespace
{

std::filesystem::path nextScreenshotPath()
{
    const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    return userDirectory() / "screenshots" /
           std::format("StarshipSimulator-{:%Y%m%d-%H%M%S}.png", now);
}

std::filesystem::path startingFile(const AppOptions& options)
{
    // The benchmark's routes were laid out where the train passes close by the water.
    return options.scenarioPath.value_or(
        dataDirectory() / "presets" /
        (options.route.empty() ? "after_rain.toml" : "kalpana_one.toml"));
}

Scenario loadInitialScenario(const AppOptions& options)
{
    auto scenario = loadScenario(startingFile(options));
    if (scenario)
    {
        return *scenario;
    }
    log::error("{}", scenario.error().describe());
    log::warn("Using the built-in Island Three instead");
    Scenario fallback;
    fallback.title = "Island Three";
    return fallback;
}

/// The yaw (degrees) facing a direction on a settlement's plan. Yaw is measured from the axis
/// toward the spin: in a valley from plan +y toward plan +x, on a band running round from plan -x
/// toward plan +y.
double planYawDeg(const FloorPlane& plane, const Vec2d& direction)
{
    if (plane.axis == BandAxis::AROUND)
    {
        return radiansToDegrees(std::atan2(direction.y, -direction.x));
    }
    return radiansToDegrees(std::atan2(direction.x, direction.y));
}

/// How far along a band running round the axis the river view is from the start.
constexpr double kRiverViewAheadM = 120.0;

/// Places kept free of trees: where the visit starts and the viewpoints near it.
std::vector<Clearing> startClearings(const HabitatGeometry& geometry, const StartSpec& start,
                                     const std::vector<Bookmark>& bookmarks)
{
    const int       bands     = geometry.bandCount();
    const int       startBand = ((start.band % bands) + bands) % bands;
    const LandBand& band      = geometry.band(startBand);
    if (!bookmarks.empty())
    {
        // The views are composed: only a tree on top of you is in the way.
        std::vector<Clearing> clearings;
        for (const Bookmark& mark : bookmarks)
        {
            const SurfaceSpot there = geometry.band(mark.band.value_or(startBand))
                                          .toSurface(Vec2d(mark.acrossM, mark.alongM));
            // Looking up, a tree well off still stands across the view.
            clearings.push_back({.centre  = geometry.surfacePoint(there.z, there.theta),
                                 .radiusM = mark.pitchDeg > 40.0 ? 27.0 : 9.0});
        }
        return clearings;
    }
    if (band.axis == BandAxis::AROUND)
    {
        const SurfaceSpot     here = band.toSurface(Vec2d(start.acrossM, start.alongM));
        std::vector<Clearing> clearings{
            {.centre = geometry.surfacePoint(here.z, here.theta), .radiusM = 25.0}};
        if (geometry.landscape().hasRivers())
        {
            const double      along = start.alongM + kRiverViewAheadM;
            const double      bank  = geometry.landscape().riverAcross(along).x +
                                      (0.5 * geometry.spec().terrain.riverWidthM) + 12.0;
            const SurfaceSpot there = band.toSurface(Vec2d(bank, along));
            clearings.push_back(
                {.centre = geometry.surfacePoint(there.z, there.theta), .radiusM = 20.0});
        }
        return clearings;
    }
    const int             strips = geometry.stripCount();
    const int             valley = ((start.band % strips) + strips) % strips;
    const double          theta  = band.toSurface(Vec2d(start.acrossM, start.alongM)).theta;
    const double          z = std::clamp(start.alongM, geometry.floorZMin(), geometry.floorZMax());
    std::vector<Clearing> clearings{{.centre = geometry.surfacePoint(z, theta), .radiusM = 25.0}};
    if (geometry.landscape().hasRivers())
    {
        const double riverZ = z + 300.0;  // the "river" view
        const double bank =
            geometry.landscape().riverAngle(valley, riverZ) +
            (((0.5 * geometry.spec().terrain.riverWidthM) + 12.0) / geometry.radius());
        clearings.push_back({.centre = geometry.surfacePoint(riverZ, bank), .radiusM = 20.0});
    }
    return clearings;
}

/// Everything small that covers the ground, kept off the railways.
GroundCover groundCoverOf(const GeneratedWorld& world)
{
    return {world.geometry, world.terrain,
            [lines = world.tramLines](double z, double theta, double reachM) {
                return trackbedDistance(lines, z, theta, GroundCover::kTrackBedM, reachM);
            }};
}

/// Builds geometry and meshes; safe to run on a worker thread.
GeneratedWorld generateWorld(const HabitatSpec& spec, const ClimateSpec& climate,
                             const StartSpec& visitStart, const std::vector<Bookmark>& bookmarks)
{
    const auto     start = std::chrono::steady_clock::now();
    GeneratedWorld world;
    try
    {
        world.geometry = std::make_shared<const HabitatGeometry>(spec);
        // About 1000 cells around the circumference: 25 m for Island Three, finer for small ones.
        const double cell = std::clamp(2.0 * kPi * spec.radiusM / 1000.0, 2.0, 25.0);
        world.meshes =
            buildHabitatMeshes(*world.geometry, MeshingSettings{.cellSizeM      = cell,
                                                                .chunkSizeM     = 40.0 * cell,
                                                                .glassCellSizeM = 20.0 * cell,
                                                                .threads        = 0,
                                                                .terrain        = false});
        world.hull = buildHullMesh(*world.geometry);
        // The terrain on a grid of about 4 m for a cylinder as big as Island Three (about 6000
        // cells around), or finer where towns are cut into its hillsides and a railway into the
        // land between them.
        constexpr double kDrawnCellM = 3.07;
        const double     cell6k      = 2.0 * kPi * spec.radiusM / 6144.0;
        const double     terrainCell =
            spec.settlements.towns.empty() ? cell6k : std::min(cell6k, kDrawnCellM);
        world.terrain = std::make_shared<TerrainGrid>(sampleTerrain(*world.geometry, terrainCell));
        // The tramway first: it cuts and fills the land it runs over, and everything after it --
        // the level-of-detail tree, the towns, the woods, the physics -- works from the ground it
        // leaves behind.
        world.tramLines = planTramLines(*world.geometry, *world.terrain);
        gradeForTrack(*world.terrain, world.tramLines);
        world.settlements =
            planSettlements(*world.geometry, *world.terrain,
                            [&lines = world.tramLines](double z, double theta, double clearM) {
                                return nearTrack(lines, z, theta, clearM);
                            });
        gradeForSettlements(*world.terrain, world.settlements);
        // The terraces of a drawn town are cut into the finest level of the terrain, so it reaches
        // farther there: as far as the town is seen from across its lake, and on to the ridges
        // behind it, whose trees would stand in the air over a coarser one.
        const double finest = world.settlements.earthworks.empty() ? 50.0 : 320.0;
        world.lod.emplace(*world.terrain, *world.geometry, finest * world.terrain->layout.cellArcM);
        stampSettlements(*world.terrain, world.settlements);
        addTramStops(world.tramLines, world.settlements);
        const TreeSettings trees{
            .clearings = startClearings(*world.geometry, visitStart, bookmarks),
            .keepOff = [&settlements = world.settlements, &lines = world.tramLines](double z,
                                                                                    double theta) {
                return settlements.keepsTreesOff(z, theta) || nearTrack(lines, z, theta, 6.5);
            }};
        world.trees =
            std::make_shared<TreeLayer>(plantTrees(*world.geometry, *world.terrain, trees));
        addStandingTrees(*world.trees, world.settlements);
        stampTreeFeet(*world.terrain, *world.trees);
        world.settlementMeshes = buildSettlementMeshes(world.settlements);
        world.track            = buildTrackMeshes(world.tramLines);
        world.clouds           = makeHabitatClouds(*world.geometry, climate);
        // The physics: what the towns built, and everything lying about in them.
        world.physics = std::make_unique<PhysicsWorld>(world.geometry, world.terrain);
        world.physics->addColliders(settlementColliders(world.settlements));
        world.physics->addColliders(railwayColliders(world.tramLines));
        // A torus's ceiling, spokes and hub.
        world.physics->addColliders(enclosureColliders(*world.geometry, world.meshes.chunks));
        world.physics->setTrees(world.trees);
        for (const PropPlacement& prop : world.settlements.props)
        {
            world.physics->addProp(prop);
        }
    }
    catch (const std::exception& e)
    {
        world.geometry.reset();
        world.error = e.what();
    }
    world.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return world;
}

/// A file name made from a habitat title.
std::string fileNameFor(std::string_view title)
{
    std::string name;
    for (const char c : title)
    {
        const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (keep)
        {
            name += c;
        }
        else if (c == ' ' && !name.empty() && name.back() != '_')
        {
            name += '_';
        }
    }
    return name.empty() ? std::string("habitat") : name;
}

template <std::size_t N>
void setText(std::array<char, N>& field, std::string_view text)
{
    field.fill('\0');
    std::ranges::copy(text.substr(0, std::min(text.size(), N - 1)), field.begin());
}

/// Puts a scenario into the editor: the whole file, and its title and description as text to edit.
void loadDraft(EditorState& editor, const Scenario& scenario)
{
    editor.draft = scenario;
    setText(editor.saveName, scenario.title);
    setText(editor.description, scenario.description);
}

/// Which tour a --tour value asks for: a 1-based number, or any part of a tour's name.
std::optional<std::size_t> findTour(const std::vector<Tour>& tours, const std::string& wanted)
{
    const auto folded = [](std::string_view text) {
        std::string out;
        for (const char letter : text)
        {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
        }
        return out;
    };
    std::size_t       number = 0;
    const char* const first  = std::to_address(wanted.begin());
    const char* const last   = std::to_address(wanted.end());
    if (std::from_chars(first, last, number).ec == std::errc{} && number >= 1 &&
        number <= tours.size())
    {
        return number - 1;
    }
    const std::string needle = folded(wanted);
    for (std::size_t i = 0; i < tours.size(); ++i)
    {
        if (!needle.empty() && folded(tours[i].name).contains(needle))
        {
            return i;
        }
    }
    return std::nullopt;
}

/// What a habitat file says about itself, for the gallery. A file that will not read still gets an
/// entry, so a broken one is visible rather than quietly missing.
GalleryEntry galleryEntryFor(const std::filesystem::path& path, bool preset)
{
    GalleryEntry entry;
    entry.path        = path;
    entry.preset      = preset;
    entry.title       = utf8String(path.stem());
    const auto loaded = loadScenario(path);
    if (!loaded)
    {
        entry.problem = loaded.error().describe();
        return entry;
    }
    if (!loaded->title.empty())
    {
        entry.title = loaded->title;
    }
    entry.description = loaded->description;
    entry.summary     = describeHabitat(loaded->habitat);
    return entry;
}

Vec3d radial(double theta)
{
    return {std::cos(theta), std::sin(theta), 0.0};
}

/// One line on some of a benchmark's frames, which it empties.
void printBenchmarkPart(std::string_view name, std::vector<double>& frameMs)
{
    std::ranges::sort(frameMs);
    double sum = 0.0;
    for (const double ms : frameMs)
    {
        sum += ms;
    }
    std::println("  {:11} average {:5.2f} ms, p99 {:5.2f} ms", name,
                 sum / static_cast<double>(frameMs.size()),
                 frameMs.at((frameMs.size() - 1) * 99 / 100));
    frameMs.clear();
}

void printBenchmark(std::vector<double> frameMs, const GpuInfo& gpu)
{
    if (frameMs.empty())
    {
        return;
    }
    std::ranges::sort(frameMs);
    const auto percentile = [&](double p) {
        const auto index = static_cast<std::size_t>(p * static_cast<double>(frameMs.size() - 1));
        return frameMs[index];
    };
    double sum = 0.0;
    for (const double ms : frameMs)
    {
        sum += ms;
    }
    std::println(
        "Benchmark on {}: {} frames, average {:.2f} ms ({:.0f} fps), p50 {:.2f} ms, "
        "p95 {:.2f} ms, p99 {:.2f} ms, worst {:.2f} ms",
        gpu.deviceName, frameMs.size(), sum / static_cast<double>(frameMs.size()),
        1000.0 * static_cast<double>(frameMs.size()) / sum, percentile(0.5), percentile(0.95),
        percentile(0.99), frameMs.back());
}

}  // namespace

SdlContext::SdlContext()
{
    SDL_SetAppMetadata("StarshipSimulator", nullptr, "io.github.starshipsimulator");
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        throw std::runtime_error(std::format("Cannot initialise SDL: {}", SDL_GetError()));
    }
}

SdlContext::~SdlContext()
{
    SDL_Quit();
}

void Application::WindowDeleter::operator()(SDL_Window* window) const noexcept
{
    SDL_DestroyWindow(window);
}

Application::Application(AppOptions options)
  : options_(std::move(options)),
    postcard_(openPostcard(options_)),
    window_(createWindow(options_)),
    device_(window_.get(), deviceOptions(options_)),
    imgui_(window_.get(), device_.get(), device_.swapchainFormat()),
    renderer_(device_, defaultShaderDirectory(), generateStarField(kStarSeed, kStarCount)),
    input_(window_.get()),
    scenario_(loadInitialScenario(options_))
{
    habitatFile_                = startingFile(options_);
    hudSettings_.mirrorAngleDeg = static_cast<float>(
        options_.mirrorAngleDeg.value_or(scenario_.habitat.mirrors.openingAngleDeg));
    hudSettings_.followSchedule = scenario_.day.enabled && !options_.mirrorAngleDeg;
    if (!options_.mute && !options_.capturePath && !options_.benchmark)
    {
        startSound();
    }
    if (options_.weather)
    {
        holdWeather(*options_.weather);
    }
    if (options_.timeScale)
    {
        hudSettings_.timePaused = *options_.timeScale <= 0.0;
        hudSettings_.timeScale  = hudSettings_.timePaused ? 1.0 : *options_.timeScale;
    }
    simTime_ = options_.startTime.value_or(scenario_.sky.start);
    hudSettings_.fieldOfViewDeg =
        static_cast<float>(options_.fieldOfViewDeg.value_or(kNormalFovDeg));
    hudSettings_.lightQuality =
        LightQuality::forLevel(options_.quality.value_or(QualityLevel::STANDARD));
    loadDraft(editor_, scenario_);
    refreshScenarioList();
    for (const std::string& panel : options_.panels)
    {
        hudSettings_.showEditor  = hudSettings_.showEditor || panel == "editor";
        hudSettings_.showGallery = hudSettings_.showGallery || panel == "gallery";
        hudSettings_.showAlmanac = hudSettings_.showAlmanac || panel == "almanac";
    }

    GeneratedWorld world =
        generateWorld(scenario_.habitat, scenario_.climate, scenario_.start, scenario_.bookmarks);
    if (!world.geometry)
    {
        throw std::runtime_error(std::format("Cannot build the habitat: {}", world.error));
    }
    adoptWorld(std::move(world), true);

    goWhereAsked();
    input_.play(options_.keys);
    // A place with views worth composing opens on one of them, not on the instruments.
    showHud_ = scenario_.bookmarks.empty() || !options_.panels.empty();
    if (options_.journeyAtS)
    {
        startJourney(*options_.journeyAtS);
    }
    if (postcard_)
    {
        applyPostcard(*postcard_);
    }
}

void Application::startSound()
{
    // Not from the habitat's seed: the same birds would greet you every time.
    audio_ = std::make_unique<AudioDevice>(std::random_device{}());
    if (audio_->isOpen())
    {
        pendingRecordings_ =
            std::async(std::launch::async, audio::loadRecordings, dataDirectory() / "sounds");
    }
}

void Application::goWhereAsked()
{
    if (options_.camera)
    {
        applyCameraPose(*options_.camera);
    }
    else if (options_.view)
    {
        applyView(*options_.view);
    }
    if (const BenchmarkRoute* route = benchmarkRouteNamed(options_.route))
    {
        startRoute(*route);
    }
    else if (options_.benchmark)
    {
        startBenchmark();
    }
    startSkyLoad();
    updateSky();
    if (options_.lookAt)
    {
        lookAtName(*options_.lookAt);
    }
    if (!options_.tour)
    {
        return;
    }
    if (const auto which = findTour(tours_, *options_.tour))
    {
        startTour(*which);
    }
    else
    {
        log::warn("No tour is called '{}'", *options_.tour);
    }
}

// ---- Habitats ----------------------------------------------------------------------------------

void Application::adoptWorld(GeneratedWorld world, bool placeAtStartPoint)
{
    if (!world.lod)
    {
        throw std::runtime_error("the habitat's terrain was not generated");
    }
    // Out of photo mode while the world it goes back to is still here: with it go the body on foot,
    // the height of the eyes, the lens and the look of things as they were.
    leavePhotoMode();
    auto gpuWorld = std::make_unique<GpuWorld>(device_.get(), world.meshes);
    auto gpuLandscape =
        std::make_unique<GpuLandscape>(device_.get(), *world.terrain, std::move(*world.lod));
    gpuLandscape->setViaducts(device_.get(), gpu::imageViaducts(world.tramLines));
    auto gpuCover = std::make_unique<GpuGroundCover>(device_.get(), groundCoverOf(world));
    auto gpuTrees = std::make_unique<GpuTrees>(device_.get(), *world.trees);
    auto gpuSettlements =
        std::make_unique<GpuSettlements>(device_.get(), world.settlementMeshes, world.settlements);
    if (!gpuProps_)
    {
        gpuProps_  = std::make_unique<GpuProps>(device_.get());
        gpuBirds_  = std::make_unique<GpuBirds>(device_.get());
        gpuPeople_ = std::make_unique<GpuPeople>(device_.get());
    }
    renderer_.setHull(world.hull);
    renderer_.setCloudMap(world.clouds);
    cloudSettings_.metresPerUnit = world.clouds.metresPerUnit;
    auto        gpuTransit       = std::make_unique<GpuTransit>(device_.get(), world.track);
    const Vec3d eye              = player_.eyePosition();
    const bool  hadWorld         = geometry_ != nullptr;
    geometry_                    = std::move(world.geometry);
    world_                       = std::move(gpuWorld);
    landscape_                   = std::move(gpuLandscape);
    groundCover_                 = std::move(gpuCover);
    trees_                       = std::move(gpuTrees);
    gpuSettlements_              = std::move(gpuSettlements);
    gpuTransit_                  = std::move(gpuTransit);
    tramLines_                   = std::move(world.tramLines);
    setVisitSeconds(0.0);  // a visit begins: timetables may be set by it
    terrain_     = std::move(world.terrain);
    settlements_ = std::make_shared<const Settlements>(std::move(world.settlements));
    physics_     = std::move(world.physics);
    player_.setMover(&physics_->character());
    player_.setTerrain(terrain_);
    metrics_ = computeMetrics(geometry_->spec());
    tours_   = habitatTours(*geometry_, scenario_.title);
    touring_.reset();
    aboard_.reset();
    journey_.reset();
    viewRoll_ = 0.0;
    ball_.reset();
    thrown_.clear();
    const auto counted = [](std::size_t n, std::string_view one, std::string_view many) {
        return std::format("{} {}", n, n == 1 ? one : many);
    };
    const auto trees = static_cast<double>(trees_->treeCount());
    status_          = std::format(
        "Generated {} in {:.1f} s: {} and {} ({}), {}", scenario_.title, world.seconds,
        counted(settlements_->townCount(), "town", "towns"),
        counted(settlements_->places.size() - settlements_->townCount(), "farm", "farms"),
        counted(settlements_->buildings.size(), "building", "buildings"),
        trees >= 1e6 ? std::format("{:.1f} million trees", trees / 1e6)
                     : counted(trees_->treeCount(), "tree", "trees"));
    log::info("{}", status_);
    log::info("Terrain, trees and towns use about {:.0f} MB of GPU memory",
              static_cast<double>(landscape_->memoryBytes() + trees_->memoryBytes() +
                                  gpuSettlements_->memoryBytes()) /
                  1e6);

    if (placeAtStartPoint || !hadWorld)
    {
        placeAtStart();
        if (!scenario_.bookmarks.empty())
        {
            applyBookmark(scenario_.bookmarks.front());
        }
    }
    else if (player_.locomotion() == Locomotion::WALK)
    {
        // The editor can make the habitat shorter than where you were standing.
        const double z = std::clamp(eye.z, geometry_->floorZMin(), geometry_->floorZMax());
        player_.placeOnGround(*geometry_, z, HabitatGeometry::angleOf(eye));
    }
    else
    {
        player_.teleport(eye);  // the next step keeps it inside the new habitat
    }
    scenarioIsHere_ = true;
}

void Application::startGeneration(const HabitatSpec& spec, bool placeAtStartPoint)
{
    if (pending_.valid())
    {
        return;  // one at a time
    }
    placeWhenReady_ = placeAtStartPoint;
    pending_        = std::async(std::launch::async, generateWorld, spec, scenario_.climate,
                                 scenario_.start, scenario_.bookmarks);
    status_         = "Generating the habitat...";
}

void Application::pollGeneration()
{
    if (!pending_.valid() ||
        pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    {
        return;
    }
    GeneratedWorld world = pending_.get();
    if (!world.geometry)
    {
        status_ = std::format("Could not build the habitat: {}", world.error);
        return;
    }
    try
    {
        adoptWorld(std::move(world), placeWhenReady_);
    }
    catch (const std::exception& e)
    {
        status_ = std::format("Could not upload the habitat: {}", e.what());
        log::error("{}", status_);
    }
}

void Application::loadScenarioFile(const std::filesystem::path& path)
{
    auto loaded = loadScenario(path);
    if (!loaded)
    {
        status_ = loaded.error().describe();
        return;
    }
    scenario_       = std::move(*loaded);
    habitatFile_    = path;
    scenarioIsHere_ = false;
    loadDraft(editor_, scenario_);
    hudSettings_.mirrorAngleDeg = static_cast<float>(scenario_.habitat.mirrors.openingAngleDeg);
    hudSettings_.followSchedule = scenario_.day.enabled;
    simTime_                    = scenario_.sky.start;
    // The last habitat's bookmarks may have set a lens and held the weather.
    if (!options_.fieldOfViewDeg)
    {
        normalFovDeg_               = kNormalFovDeg;
        hudSettings_.fieldOfViewDeg = normalFovDeg_;
    }
    if (!options_.weather)
    {
        hudSettings_.forceWeather = false;
    }
    startGeneration(scenario_.habitat, true);
}

/// Opens a habitat file in the editor without going there, so it can be changed or saved under a
/// new name.
void Application::editScenarioFile(const std::filesystem::path& path)
{
    auto loaded = loadScenario(path);
    if (!loaded)
    {
        status_ = loaded.error().describe();
        return;
    }
    loadDraft(editor_, *loaded);
    setText(editor_.saveName, editor_.draft.title + " copy");  // don't write over the original
    hudSettings_.showEditor = true;
    status_                 = std::format("{} is open in the editor", editor_.draft.title);
}

/// Everything in the editor becomes the habitat you are in, and the world is built again.
void Application::buildDraft()
{
    const astro::SimTime wasStarting = scenario_.sky.start;
    const std::string    title(editor_.saveName.data());
    scenario_       = editor_.draft;
    scenarioIsHere_ = false;
    habitatFile_.reset();
    scenario_.title             = title.empty() ? editor_.draft.title : title;
    scenario_.description       = std::string(editor_.description.data());
    hudSettings_.mirrorAngleDeg = static_cast<float>(scenario_.habitat.mirrors.openingAngleDeg);
    hudSettings_.followSchedule = scenario_.day.enabled;
    if (scenario_.sky.start != wasStarting)
    {
        simTime_ = scenario_.sky.start;  // the editor moved the visit to another moment
    }
    startGeneration(scenario_.habitat, false);
}

void Application::saveDraft()
{
    const std::string title(editor_.saveName.data());
    Scenario          copy = editor_.draft;
    copy.title             = title.empty() ? scenario_.title : title;
    copy.description       = std::string(editor_.description.data());
    const std::filesystem::path path =
        userDirectory() / "habitats" / (fileNameFor(copy.title) + ".toml");
    const auto saved = saveScenario(copy, path);
    status_          = saved ? std::format("Saved {}", utf8String(path)) : saved.error();
    refreshScenarioList();
}

/// Reads every habitat file this machine has, so the gallery can say what each one is.
void Application::refreshScenarioList()
{
    editor_.gallery.clear();
    bool preset = true;
    for (const std::filesystem::path& directory :
         {dataDirectory() / "presets", userDirectory() / "habitats"})
    {
        std::vector<std::filesystem::path> files;
        std::error_code                    error;
        for (const auto& entry : std::filesystem::directory_iterator(directory, error))
        {
            if (entry.path().extension() == ".toml")
            {
                files.push_back(entry.path());
            }
        }
        std::ranges::sort(files);
        for (const std::filesystem::path& file : files)
        {
            editor_.gallery.push_back(galleryEntryFor(file, preset));
        }
        preset = false;
    }
    editor_.selected =
        std::clamp(editor_.selected, 0, std::max(static_cast<int>(editor_.gallery.size()) - 1, 0));
}

void Application::placeAtStart()
{
    const HabitatGeometry& geometry = *geometry_;
    const LandBand&        band     = geometry.band(startValley());
    if (band.axis == BandAxis::AROUND)
    {
        const SurfaceSpot spot = startSpot(0.0, 0.0);
        player_.setLocomotion(Locomotion::WALK);
        player_.placeOnGround(geometry, spot.z, spot.theta);
        look_.setFrame(player_.viewUp(), kNorth);
        look_.setAngles(degreesToRadians(bandYaw(scenario_.start.headingDeg)), 0.0);
        return;
    }
    const int strips = geometry.stripCount();
    const int valley = ((scenario_.start.band % strips) + strips) % strips;
    player_.setLocomotion(Locomotion::WALK);
    player_.placeOnGround(
        geometry, scenario_.start.alongM,
        geometry.landCenter(valley) + (scenario_.start.acrossM / geometry.radius()));
    look_.setFrame(player_.viewUp(), kNorth);
    look_.setAngles(degreesToRadians(scenario_.start.headingDeg), 0.0);
}

Vec3d Application::standingEye(const SurfaceSpot& spot) const
{
    // Stand on the ground as it is drawn and collided with, which is not the bare analytic terrain
    // wherever the tramway has cut or filled it.
    const double base   = geometry_->profile().radiusAt(spot.z).value_or(geometry_->radius());
    const double height = terrain_ ? terrain_->groundHeight(spot.z, spot.theta)
                                   : geometry_->terrainHeight(spot.z, spot.theta);
    const Vec3d  ground((base - height) * std::cos(spot.theta),
                        (base - height) * std::sin(spot.theta), spot.z);
    return ground + (HabitatGeometry::localUp(ground) * player_.settings.eyeHeight);
}

void Application::walkTo(double z, double theta, double yawDeg, double pitchDeg)
{
    player_.setLocomotion(Locomotion::WALK);
    player_.placeOnGround(*geometry_, z, theta);
    if (terrain_)
    {
        Vec3d eye = standingEye({.z = z, .theta = theta});
        if (physics_)
        {
            // Not under the paving of a terrace, a bridge or a platform: on top of it.
            constexpr double kAboveM = 0.9;
            const Vec3d      up      = HabitatGeometry::localUp(eye);
            const auto       hit = physics_->raycast(eye + (up * kAboveM), -up,
                                                     kAboveM + player_.settings.eyeHeight - 0.02);
            if (hit && hit->distance > 0.01)
            {
                eye = hit->point + (up * player_.settings.eyeHeight);
            }
        }
        player_.teleport(eye);
    }
    viewRoll_ = 0.0;
    look_.setFrame(player_.viewUp(), kNorth);
    look_.setAngles(degreesToRadians(yawDeg), degreesToRadians(pitchDeg));
}

void Application::flyTo(const Vec3d& eye, double yawDeg, double pitchDeg)
{
    player_.setLocomotion(Locomotion::FLY);
    player_.teleport(eye);
    viewRoll_ = 0.0;
    look_.setFrame(player_.viewUp(), kNorth);
    look_.setAngles(degreesToRadians(yawDeg), degreesToRadians(pitchDeg));
}

int Application::startValley() const
{
    const int bands = geometry_->bandCount();
    return ((scenario_.start.band % bands) + bands) % bands;
}

SurfaceSpot Application::startSpot(double aheadM, double asideM) const
{
    const LandBand& band = geometry_->band(startValley());
    return band.toSurface(Vec2d(scenario_.start.acrossM + asideM, scenario_.start.alongM + aheadM));
}

double Application::bandYaw(double headingDeg) const
{
    // Yaw is measured from the axis toward the spin; a heading from the plan's +y toward its +x.
    // Along a band running round the axis, plan +y is spinward and plan +x points toward -z.
    return geometry_->band(startValley()).axis == BandAxis::AROUND ? headingDeg + 90.0 : headingDeg;
}

double Application::startViewZ() const
{
    // Keep viewpoints on the floor, away from its ends (the margin shrinks for small habitats).
    const HabitatGeometry& geometry = *geometry_;
    const double margin = std::min(500.0, 0.25 * (geometry.floorZMax() - geometry.floorZMin()));
    return std::clamp(scenario_.start.alongM, geometry.floorZMin() + margin,
                      geometry.floorZMax() - margin);
}

const TramLine* Application::lineToView(bool endcap) const
{
    const bool round  = geometry_->band(startValley()).axis == BandAxis::AROUND;
    auto       wanted = round ? LineKind::LOOP : LineKind::VALLEY;
    if (endcap)
    {
        wanted = LineKind::ENDCAP;
    }
    const auto found = std::ranges::find_if(tramLines_, [&](const TramLine& line) {
        // A railway drawn in a valley takes the place of its straight line.
        const bool kind = line.kind == wanted || (!endcap && line.drawn);
        return kind && (endcap || line.valley == startValley()) && !line.stops.empty();
    });
    return found == tramLines_.end() ? nullptr : &*found;
}

/// The viewpoints on the tramway: a platform beside the valley line, the foot of the funicular up
/// the endcap, or its top station at the axis where the gravity has gone.
void Application::applyTransitView(std::string_view name)
{
    const HabitatGeometry& geometry = *geometry_;
    const bool             endcap   = name != "tram";
    const TramLine* const  found    = lineToView(endcap);
    if (found == nullptr)
    {
        walkTo(startViewZ(), geometry.landCenter(startValley()), 0.0, 0.0);
        return;
    }
    const TramLine& line = *found;
    if (name == "hub")
    {
        const TramStop& top = line.stops.back();
        flyTo(top.position + (HabitatGeometry::localUp(top.position) * 6.0), 0.0, -10.0);
        return;
    }
    if (endcap)
    {
        const TramStop& foot = line.stops.front();
        if (geometry.kind() == HabitatKind::BERNAL_SPHERE)
        {
            // Beside the lower station, in the corridor cleared for the line, looking up the
            // polar slope it climbs.
            const double r = geometry.floorRadiusAt(foot.position.z);
            walkTo(foot.position.z + 4.0, line.theta + (4.4 / r), 180.0, 28.0);
            return;
        }
        walkTo(foot.position.z + 25.0, line.theta + (6.0 / geometry.radius()), 180.0, 6.0);
        return;
    }
    if (line.kind == LineKind::LOOP)
    {
        // The stop nearest the start, standing on the platform's side, looking along the line.
        const SurfaceSpot start   = startSpot(0.0, 0.0);
        const Vec3d       from    = geometry.surfacePoint(start.z, start.theta);
        const TramStop&   nearest = *std::ranges::min_element(
            line.stops, {},
            [&](const TramStop& stop) { return glm::distance(stop.position, from); });
        if (line.drawn)
        {
            const StopStand stand  = standAt(line, nearest);
            const double    theta  = HabitatGeometry::angleOf(stand.position);
            const Vec3d     around = Vec3d(-std::sin(theta), std::cos(theta), 0.0);
            const double    yaw    = std::atan2(glm::dot(stand.along, around), stand.along.z);
            walkTo(stand.position.z, theta, glm::degrees(yaw), 0.0);
            return;
        }
        walkTo(nearest.position.z - 4.4, HabitatGeometry::angleOf(nearest.position), 90.0, 0.0);
        return;
    }
    // The stop nearest the habitat's starting point, standing beside the track.
    const double    startZ  = startViewZ();
    const TramStop& nearest = *std::ranges::min_element(
        line.stops, {}, [&](const TramStop& stop) { return std::abs(stop.position.z - startZ); });
    // On the level ground beside the platform, looking down the line.
    walkTo(nearest.position.z, line.theta + (4.4 / geometry.radius()), 0.0, 0.0);
}

void Application::say(std::string_view caption)
{
    caption_        = caption;
    captionSeconds_ = kCaptionSeconds;
}

/// Takes a window seat in the first train of a drawn railway, looking out ahead.
void Application::boardTrain()
{
    // Of the railways with a seat to offer, the one whose track comes nearest to here.
    std::optional<TrainSeat> best;
    double                   nearest = std::numeric_limits<double>::infinity();
    for (std::size_t line = 0; line < tramLines_.size(); ++line)
    {
        const TrainSeat seat{.line = line, .car = 1};
        if (!seatView(tramLines_, seat, animationSeconds_))
        {
            continue;
        }
        for (const auto& point : tramLines_[line].track)
        {
            const double far = glm::distance(point.position, player_.eyePosition());
            if (far < nearest)
            {
                nearest = far;
                best    = seat;
            }
        }
    }
    const auto view = best ? seatView(tramLines_, *best, animationSeconds_) : std::nullopt;
    if (!view)
    {
        status_ = "There is no train to board here";
        say(status_);
        return;
    }
    aboard_      = Passenger::inSeat(*best);
    seatHeading_ = 0.0;
    look_.setFrame(view->up, kNorth);
    look_.setAngles(degreesToRadians(8.0), degreesToRadians(-4.0));
    rideTrain({}, 0.0);
    status_ =
        "On the train: W A S D to get up and walk about, off at the doors when it stops; "
        "T gets off at once";
    say(status_);
}

namespace
{

/// Which way a car runs, as a turn about "up" from the north the view is measured from.
double headingOf(const SeatView& view)
{
    const Vec3d left = glm::cross(view.up, kNorth);
    return std::atan2(glm::dot(view.forward, left), glm::dot(view.forward, kNorth));
}

/// A wait as one would say it.
std::string spokenWait(double seconds)
{
    const int whole = std::max(5, static_cast<int>(std::ceil(seconds / 5.0)) * 5);
    if (whole < 60)
    {
        return std::format("{} s", whole);
    }
    return whole % 60 == 0 ? std::format("{} min", whole / 60)
                           : std::format("{} min {} s", whole / 60, whole % 60);
}

}  // namespace

void Application::stepAboard(const MoveIntent& intent)
{
    if (aboard_ || photo_ || journey_ || touring_ || route_ || benchmark_ ||
        player_.locomotion() != Locomotion::WALK || !player_.grounded())
    {
        return;
    }
    const Vec3d wish =
        (look_.horizontalForward() * intent.forward) + (look_.right() * intent.right);
    aboard_ = Passenger::steppingIn(trams_, player_.feetPosition(), wish, player_.eyeHeight());
    if (!aboard_)
    {
        return;
    }
    const Tram* car = carOf(trams_, aboard_->place());
    // The view stays where it was pointing, and turns with the car from here on.
    seatHeading_         = headingOf(seatIn(*car, aboard_->place()));
    const TramLine& line = tramLines_.at(car->line);
    const TramStop& here = line.stops.at(car->stop);
    // The one after this: from just beyond it.
    const TramStop* next = nextStop(line, here.alongM + 1.0);
    status_ =
        std::format("Aboard: the next stop is {}. E sits down and gets up, T gets off at once",
                    next != nullptr ? next->name : here.name);
    say(status_);
    platform_.reset();
}

void Application::leaveTrain()
{
    if (!aboard_)
    {
        return;
    }
    if (const Tram* car = carOf(trams_, aboard_->place()))
    {
        const SeatView view = seatIn(*car, aboard_->place());
        const bool     out  = aboard_->outside();
        // Off the train where it is, one lands clear of the car.
        player_.teleport(out ? view.eye + (view.up * 0.02)
                             : view.eye + (glm::cross(view.up, view.forward) * 2.8));
        if (out)
        {
            player_.setLowEye(aboard_->eyeHeight());
            // Whoever has just got off need not be told that they can get in.
            platform_  = OnPlatform{.line = car->line, .stop = car->stop};
            trainIsIn_ = true;
        }
    }
    aboard_.reset();
    player_.setLocomotion(Locomotion::WALK);
}

/// Carries the player along in their car, turning with it, wherever in it they walk or sit.
void Application::rideTrain(const MoveIntent& intent, double realSeconds)
{
    if (!aboard_)
    {
        return;
    }
    trams_          = tramsAt(tramLines_, animationSeconds_);
    const Tram* car = carOf(trams_, aboard_->place());
    if (car == nullptr)
    {
        aboard_.reset();
        return;
    }
    const double heading = headingOf(seatIn(*car, aboard_->place()));
    look_.setFrame(seatIn(*car, aboard_->place()).up, kNorth);
    look_.applyLook(std::remainder(heading - seatHeading_, 2.0 * kPi), 0.0);
    seatHeading_ = heading;
    aboard_->step(intent, look_, *car, player_.settings, realSeconds);
    if (aboard_->outside())
    {
        leaveTrain();
        return;
    }
    player_.setLocomotion(Locomotion::FLY);
    player_.teleport(seatIn(*car, aboard_->place()).eye);
    // Where it has come to, as its doors open.
    const bool open = car->doorsOpen > 0.5;
    if (open && !trainIsIn_)
    {
        const double side = car->last ? -car->doorSide : car->doorSide;
        status_           = std::format("{}: the doors are open on the {}",
                                        tramLines_.at(car->line).stops.at(car->stop).name,
                                        side > 0.0 ? "left" : "right");
        say(status_);
    }
    trainIsIn_ = open;
}

void Application::watchPlatform()
{
    if (aboard_ || worldHeld() || journey_ || touring_ || route_ || benchmark_ ||
        player_.locomotion() != Locomotion::WALK)
    {
        return;
    }
    const auto here = platformUnder(tramLines_, player_.feetPosition());
    if (!here)
    {
        platform_.reset();
        return;
    }
    const TramLine& line   = tramLines_[here->line];
    const TramStop& stop   = line.stops[here->stop];
    const double    wait   = secondsUntilTrain(line, here->stop, animationSeconds_);
    const bool      isIn   = wait <= 0.0;
    const bool      newly  = platform_ != here;
    const bool      opened = isIn && (newly || !trainIsIn_);
    if (opened)
    {
        status_ = std::format("{}: the doors are open, walk in", stop.name);
        say(status_);
    }
    else if (newly && std::isfinite(wait))
    {
        status_ = std::format("{}: the next train is here in {}. When its doors open, walk in",
                              stop.name, spokenWait(wait));
        say(status_);
    }
    platform_  = here;
    trainIsIn_ = isIn;
}

void Application::holdWeather(std::string_view name)
{
    const Weather held        = weatherNamed(name).value_or(Weather{});
    hudSettings_.forceWeather = true;
    // Under a torus's ceiling no cloud forms, whatever the weather is called.
    const bool cloudless =
        scenario_.habitat.kind == HabitatKind::STANFORD_TORUS && scenario_.climate.cloudiness <= 0;
    hudSettings_.cloudCover  = cloudless ? 0.0F : static_cast<float>(held.cloudCover);
    hudSettings_.rain        = static_cast<float>(held.rain);
    hudSettings_.wetness     = static_cast<float>(held.wetness);
    hudSettings_.mist        = static_cast<float>(held.mist);
    hudSettings_.windSpeedMS = static_cast<float>(held.windAlongMS);
}

void Application::applyBookmark(const Bookmark& mark)
{
    aboard_.reset();
    const LandBand&   band = geometry_->band(mark.band.value_or(startValley()));
    const SurfaceSpot spot = band.toSurface(Vec2d(mark.acrossM, mark.alongM));
    walkTo(spot.z, spot.theta, bandYaw(mark.headingDeg), mark.pitchDeg);
    if (mark.aboveM > 0.0)
    {
        const Vec3d stand = player_.eyePosition();
        flyTo(
            stand + (HabitatGeometry::localUp(stand) * (mark.aboveM - player_.settings.eyeHeight)),
            bandYaw(mark.headingDeg), mark.pitchDeg);
        player_.setLowEye(mark.aboveM);
    }
    // What the command line asked for stands.
    if (!options_.fieldOfViewDeg)
    {
        normalFovDeg_               = static_cast<float>(mark.fovDeg);
        hudSettings_.fieldOfViewDeg = normalFovDeg_;
    }
    if (mark.localHour && !options_.startTime && !options_.mirrorAngleDeg)
    {
        const double now = astro::hourOfDay(scenario_.sky.start, scenario_.sky.utcOffsetHours);
        simTime_         = scenario_.sky.start.plusSeconds((*mark.localHour - now) * 3600.0);
    }
    if (!mark.weather.empty() && !options_.weather)
    {
        holdWeather(mark.weather);
    }
    if (mark.visitS)
    {
        setVisitSeconds(*mark.visitS);
    }
    status_ = mark.caption;
    say(mark.caption);
}

void Application::applyView(std::string_view name)
{
    aboard_.reset();
    const auto marked = std::ranges::find(scenario_.bookmarks, name, &Bookmark::name);
    if (marked != scenario_.bookmarks.end())
    {
        applyBookmark(*marked);
        return;
    }
    const HabitatGeometry& geometry = *geometry_;
    if (geometry.band(startValley()).axis == BandAxis::AROUND && applyRoundView(name))
    {
        return;
    }
    const double valley = geometry.landCenter(startValley());
    const double startZ = startViewZ();
    if (name == "river" || name == "lake")
    {
        applyWaterView(name);
    }
    else if (name == "town" || name == "rooftops" || name == "street")
    {
        applyTownView(name);
    }
    else if (name == "valley" || name == "lookup")
    {
        walkTo(startZ, valley, 0.0, name == "valley" ? 6.0 : 75.0);
    }
    else if (name == "window")
    {
        // Off the lattice ribs (every 80 m), looking down and ahead at the mirror.
        walkTo(startZ + 37.0, geometry.windowCenter(0) + (19.0 / geometry.radius()), 0.0, -55.0);
    }
    else if (name == "train")
    {
        boardTrain();
    }
    else if (name == "tram" || name == "lift" || name == "hub")
    {
        // A tram platform, or the funicular up the endcap: its foot or its top at the axis.
        applyTransitView(name);
    }
    else if (name == "endcap")
    {
        walkTo(geometry.floorZMin() + 800.0, valley, 180.0, 10.0);
    }
    else if (name == "ramp")
    {
        walkTo(geometry.floorZMin() - 2500.0, valley, 180.0, 15.0);
    }
    else if (name == "sunward")
    {
        walkTo(geometry.floorZMax() - 1500.0, valley, 0.0, 20.0);
    }
    else if (name == "axis")
    {
        flyTo((radial(valley) * 20.0) + Vec3d(0.0, 0.0, geometry.walkableZMin() + 1500.0), 0.0,
              0.0);
    }
    else if (name == "overview")
    {
        flyTo((radial(valley) * (0.35 * geometry.radius())) +
                  Vec3d(0.0, 0.0, geometry.floorZMin() + 200.0),
              0.0, -8.0);
    }
    else
    {
        status_ = std::format("Unknown view '{}'", name);
        log::warn("{}", status_);
    }
}

double Application::openAround(double z, double theta) const
{
    // Step round until nothing built or grown stands within a few tens of metres.
    const HabitatGeometry& geometry = *geometry_;
    const double           step     = 10.0 / geometry.radius();
    for (int i = 0; i < 200; ++i)
    {
        const double at   = theta + (step * i);
        const bool built  = settlements_ && (settlements_->townAt(z, at) != nullptr ||
                                             settlements_->townAt(z, at + (3.0 * step)) != nullptr);
        const bool wooded = geometry.forestDensity(z, at) > 0.05;
        const bool flooded = geometry.waterDepth(z, at) > 0.0;
        if (!built && !wooded && !flooded)
        {
            return at;
        }
    }
    return theta;
}

bool Application::applySphereView(std::string_view name)
{
    // A Bernal sphere: the land is a band round the equator, the ground climbs away from it to the
    // polar windows, and a funicular climbs to the rim of one (the lift and hub views ride it).
    const HabitatGeometry& geometry = *geometry_;
    const SurfaceSpot      start    = startSpot(0.0, 0.0);
    const double           rimZ     = geometry.profile().zMax();
    const double           rimR     = geometry.floorRadiusAt(rimZ);
    const double           edge     = geometry.floorZMax();
    if (name == "window")
    {
        // Floating just inside the rim of the sunward window, looking up at the glass.
        flyTo((radial(start.theta) * (rimR - 15.0)) + Vec3d(0.0, 0.0, rimZ - 15.0), 0.0, 55.0);
    }
    else if (name == "pole")
    {
        // By the axis just inside the sunward window, looking out through it along the axis.
        flyTo((radial(start.theta) * 20.0) + Vec3d(0.0, 0.0, rimZ - 15.0), 0.0, 0.0);
    }
    else if (name == "sunward")
    {
        // At the top of the land, where the polar slope begins, looking up it.
        const double z = edge - 10.0;
        walkTo(z, openAround(z, start.theta), 0.0, 20.0);
    }
    else if (name == "endcap" || name == "ramp")
    {
        const double z = -edge + 10.0;
        walkTo(z, openAround(z, start.theta), 180.0, name == "endcap" ? 20.0 : 30.0);
    }
    else if (name == "lift" || name == "hub")
    {
        applyTransitView(name);
    }
    else
    {
        return false;
    }
    return true;
}

bool Application::applyTorusView(std::string_view name)
{
    // A Stanford torus: the land runs round the bottom of a tube, under a ceiling whose windows
    // face the hub; a lift climbs each spoke to the hub. Yaw 0 faces +z, across the tube.
    const HabitatGeometry& geometry = *geometry_;
    if (!geometry.enclosure().torus())
    {
        return false;
    }
    const TorusShape  torus = *geometry.enclosure().torus();
    const SurfaceSpot start = startSpot(0.0, 0.0);
    // Between two spokes, clear of them; and spoke 0's foot and its lift.
    const double between =
        torus.spokeAngle(0) + (0.5 * (torus.spokeAngle(1) - torus.spokeAngle(0)));
    if (name == "window")
    {
        // Just under the ceiling's glass, looking up at it and along the ring.
        flyTo(torus.tubePoint(between, kPi, -12.0), bandYaw(0.0), 55.0);
    }
    else if (name == "overview")
    {
        // High in the tube under the glass, looking along the ring as it curves up away.
        flyTo(torus.tubePoint(start.theta, kPi, -25.0), bandYaw(0.0), -18.0);
    }
    else if (name == "spoke")
    {
        // Half way up spoke 0, looking up it to the hub.
        const double middle = 0.5 * (torus.hubRadiusM + torus.ceilingRadiusAt(0.0));
        flyTo(radial(torus.spokeAngle(0)) * middle, bandYaw(0.0), 85.0);
    }
    else if (name == "hub" || name == "axis")
    {
        // Standing on the hub's floor, where you weigh next to nothing, looking round it; or
        // floating by the axis.
        if (name == "axis")
        {
            flyTo(radial(between) * 8.0, bandYaw(0.0), 0.0);
            return true;
        }
        player_.setLocomotion(Locomotion::WALK);
        player_.teleport(radial(between) * (torus.hubRadiusM - player_.settings.eyeHeight - 0.2));
        look_.setFrame(player_.viewUp(), kNorth);
        look_.setAngles(degreesToRadians(bandYaw(0.0)), degreesToRadians(8.0));
    }
    else if (name == "lift")
    {
        // On the station platform at the foot of spoke 0, looking along it at the lift.
        const double foot  = torus.spokeAngle(0);
        const double r     = geometry.floorRadiusAt(0.0);
        const double theta = foot + (11.0 / r);
        walkTo(0.0, theta, bandYaw(180.0), 25.0);
    }
    else if (name == "endcap" || name == "ramp" || name == "sunward")
    {
        // At the land's edge, facing the tube's wall as it climbs to the ceiling.
        const bool   plus = name == "sunward";
        const double z    = plus ? geometry.floorZMax() - 4.0 : geometry.floorZMin() + 4.0;
        walkTo(z, openAround(z, start.theta), plus ? 0.0 : 180.0, name == "ramp" ? 35.0 : 20.0);
    }
    else
    {
        return false;
    }
    return true;
}

bool Application::applyRoundView(std::string_view name)
{
    if (geometry_->kind() == HabitatKind::STANFORD_TORUS && applyTorusView(name))
    {
        return true;
    }
    // Kalpana One: the land runs round the axis between two glass end walls. The views that
    // stand somewhere on the band (the river, the towns, the tram) work as in a valley; these are
    // the ones that differ. A sphere's band shares most of them (applySphereView has the rest).
    const HabitatGeometry& geometry = *geometry_;
    if (geometry.kind() == HabitatKind::BERNAL_SPHERE && applySphereView(name))
    {
        return true;
    }
    const SurfaceSpot start = startSpot(0.0, 0.0);
    const double      zMin  = geometry.floorZMin();
    const double      zMax  = geometry.floorZMax();
    const double      reach = std::min(30.0, 0.1 * (zMax - zMin));
    if (name == "valley" || name == "lookup")
    {
        walkTo(start.z, start.theta, bandYaw(0.0), name == "valley" ? 6.0 : 75.0);
    }
    else if (name == "window" || name == "sunward")
    {
        // Facing the glass at the +z end, far enough back to see the land meet its rim.
        const double z = zMax - ((name == "window" ? 2.0 : 3.0) * reach);
        walkTo(z, openAround(z, start.theta), 0.0, name == "window" ? 22.0 : 12.0);
    }
    else if (name == "endcap" || name == "ramp")
    {
        const double z = zMin + reach;
        walkTo(z, openAround(z, start.theta), 180.0, name == "endcap" ? 10.0 : 25.0);
    }
    else if (name == "axis" || name == "hub")
    {
        // Floating by the axis, half way along, looking round the drum of land.
        flyTo((radial(start.theta) * 20.0) + Vec3d(0.0, 0.0, 0.5 * (zMin + zMax)), 90.0, 0.0);
    }
    else if (name == "overview")
    {
        flyTo((radial(start.theta) * (0.35 * geometry.radius())) + Vec3d(0.0, 0.0, zMin + reach),
              0.0, -8.0);
    }
    else if (name == "lift")
    {
        status_ = "There is no lift in this habitat: its land runs round, not up to an axis";
        walkTo(start.z, start.theta, bandYaw(0.0), 6.0);
    }
    else
    {
        return false;
    }
    return true;
}

void Application::applyWaterView(std::string_view name)
{
    // On the bank (or the lake shore), looking along the water.
    const HabitatGeometry& geometry  = *geometry_;
    const Landscape&       landscape = geometry.landscape();
    const int              valley    = startValley();
    const auto             lake      = std::ranges::find(landscape.lakes(), valley, &Lake::valley);
    const LandBand&        band      = geometry.band(valley);
    if (band.axis == BandAxis::AROUND)
    {
        // Before the lake, on the bank of the river that feeds it, looking along the water; or on
        // the river bank a little way round.
        if (name == "lake" && lake != landscape.lakes().end())
        {
            const double      along = lake->plan.y - lake->halfLengthM - 25.0;
            const double      bank  = landscape.hasRivers()
                                          ? landscape.riverAcross(along).x +
                                                (0.5 * geometry.spec().terrain.riverWidthM) + 10.0
                                          : lake->plan.x;
            const SurfaceSpot spot  = band.toSurface(Vec2d(bank, along));
            walkTo(spot.z, spot.theta, bandYaw(-8.0), -2.0);
            return;
        }
        const auto bankAt = [&](double along) {
            return band.toSurface(Vec2d(
                landscape.riverAcross(along).x + (0.5 * geometry.spec().terrain.riverWidthM) + 12.0,
                along));
        };
        // Past any lake the river runs through just there.
        double      along = scenario_.start.alongM + kRiverViewAheadM;
        SurfaceSpot spot  = bankAt(along);
        for (int step = 0; step < 200 && geometry.terrainHeight(spot.z, spot.theta) <
                                             geometry.waterLevelAt(spot.z) + 0.2;
             ++step)
        {
            along += 20.0;
            spot = bankAt(along);
        }
        walkTo(spot.z, spot.theta, bandYaw(-15.0), -4.0);
        return;
    }
    if (name == "lake" && lake != landscape.lakes().end())
    {
        walkTo(lake->z - lake->halfLengthM - 25.0, lake->theta, 0.0, -2.0);
        return;
    }
    const double z     = startViewZ() + 300.0;
    const double theta = landscape.riverAngle(valley, z) +
                         (((0.5 * geometry.spec().terrain.riverWidthM) + 12.0) / geometry.radius());
    walkTo(z, theta, 15.0, -4.0);
}

namespace
{

/// The middle of a town's square, and its hall, on the town's plan.
struct TownHeart
{
    Vec2d square{0.0};
    Vec2d hall{0.0, 30.0};
};

TownHeart heartOf(const Settlements& plan, const Settlement& place)
{
    const auto town = static_cast<std::size_t>(&place - plan.places.data());
    TownHeart  heart;
    for (const Furniture& item : plan.furniture)
    {
        if (item.settlement == town && item.kind == FurnitureKind::FOUNTAIN)
        {
            heart.square = item.position;
        }
    }
    for (const Building& b : plan.buildings)
    {
        if (b.settlement == town && b.use == BuildingUse::HALL)
        {
            heart.hall = b.centre;
        }
    }
    return heart;
}

/// The widest street, where it comes nearest the square without being on it; null when none does.
const Street* mainStreet(const Settlement& place, const Vec2d& square)
{
    const auto away = [&square](const Street& street) {
        return glm::distance(0.5 * (street.from + street.to), square);
    };
    const Street* main = nullptr;
    for (const Street& street : place.streets)
    {
        const double d = away(street);
        if (street.halfWidth > 5.0 && d > 40.0 && (main == nullptr || d < away(*main)))
        {
            main = &street;
        }
    }
    return main;
}

}  // namespace

void Application::applyTownView(std::string_view name)
{
    if (!settlements_ || settlements_->townCount() == 0)
    {
        status_ = "There are no towns in this habitat";
        return;
    }
    // The start valley's first town (or any): on its square facing the hall, on its main street,
    // or above it.
    const Settlements& plan    = *settlements_;
    const auto         found   = std::ranges::find_if(plan.places, [this](const Settlement& place) {
        return place.kind == SettlementKind::TOWN && place.valley == startValley();
    });
    const Settlement&  place   = found == plan.places.end() ? plan.places.front() : *found;
    const TownHeart    heart   = heartOf(plan, place);
    const Vec2d        square  = heart.square;
    const Vec2d        away    = glm::normalize(square - heart.hall);
    const auto         yawFrom = [&place](const Vec2d& from, const Vec2d& to) {
        return planYawDeg(place.plane, to - from);
    };
    if (name == "rooftops")
    {
        const Vec2d over = square + (away * 160.0);
        flyTo(place.plane.point(over, 70.0), yawFrom(over, square), -18.0);
        return;
    }
    const Street* const main = mainStreet(place, square);
    if (name == "street" && main != nullptr)
    {
        const Vec2d       dir   = glm::normalize(main->to - main->from);
        const Vec2d       stand = main->from + (Vec2d(-dir.y, dir.x) * 2.0);
        const bool        back  = glm::dot(dir, square - stand) > 0.0;  // away from the square
        const SurfaceSpot spot  = place.plane.surface(stand);
        walkTo(spot.z, spot.theta, yawFrom(stand, stand + (back ? -dir : dir)), 3.0);
        return;
    }
    // Across the square from the hall; where that is a drop or somebody's wall, wherever round the
    // square there is the most to see.
    const Vec2d       before = square + (away * 11.0);
    const SurfaceSpot across = place.plane.surface(before);
    if (openAhead(across, yawFrom(before, heart.hall)) > 14.0)
    {
        walkTo(across.z, across.theta, yawFrom(before, heart.hall), 6.0);
        return;
    }
    const Vec2d       stand = openestOnSquare(place, square, away);
    const SurfaceSpot spot  = place.plane.surface(stand);
    walkTo(spot.z, spot.theta, yawFrom(stand, square), 6.0);
}

Vec2d Application::openestOnSquare(const Settlement& place, const Vec2d& square, const Vec2d& away)
{
    double best = -1.0;
    Vec2d  stand(0.0);
    for (const double out : {11.0, 8.0, 5.5})
    {
        for (int turn = 0; turn < 8 && best < kOpenViewM; ++turn)
        {
            const int    eighths = (turn + 1) / 2;  // to one side and the other by turns
            const double angle   = kPi / 4.0 * eighths * (turn % 2 == 0 ? 1.0 : -1.0);
            const Vec2d  side((away.x * std::cos(angle)) - (away.y * std::sin(angle)),
                              (away.x * std::sin(angle)) + (away.y * std::cos(angle)));
            const Vec2d  from = square + (side * out);
            const double open =
                openAhead(place.plane.surface(from), planYawDeg(place.plane, square - from));
            if (open > best + 1.0)
            {
                best  = open;
                stand = from;
            }
        }
    }
    return stand;
}

double Application::openAhead(const SurfaceSpot& spot, double yawDeg)
{
    walkTo(spot.z, spot.theta, yawDeg, 12.0);
    if (!physics_)
    {
        return kOpenViewM;
    }
    double nearest = kOpenViewM;
    for (const double side : {-18.0, 0.0, 18.0})
    {
        look_.setAngles(degreesToRadians(yawDeg + side), degreesToRadians(12.0));
        const auto hit = physics_->raycast(player_.eyePosition(), look_.forward(), kOpenViewM);
        nearest        = std::min(nearest, hit ? hit->distance : kOpenViewM);
    }
    return nearest;
}

void Application::applyCameraPose(const CameraPose& pose)
{
    const Vec3d eye(pose.x, pose.y, pose.z);
    player_.teleport(eye);
    // Above the ground as it was built, which a cutting or a terrace may have moved.
    const SurfaceSpot spot{.z = pose.z, .theta = HabitatGeometry::angleOf(eye)};
    const Vec3d       standing = standingEye(spot);
    const double      height   = std::hypot(standing.x, standing.y) - std::hypot(eye.x, eye.y);
    if (height > 0.5)
    {
        player_.setLocomotion(Locomotion::FLY);
    }
    else
    {
        player_.setLocomotion(Locomotion::WALK);
        player_.placeOnGround(*geometry_, spot.z, spot.theta);
        player_.teleport(standingEye(spot));
    }
    look_.setFrame(player_.viewUp(), kNorth);
    look_.setAngles(degreesToRadians(pose.yawDeg), degreesToRadians(pose.pitchDeg));
}

// ---- The sky and the clock -------------------------------------------------------------------

void Application::startSkyLoad()
{
    const std::filesystem::path directory = findSkyDataDirectory(dataDirectory());
    if (options_.capturePath || options_.benchmark)
    {
        adoptSky(loadSkyData(directory, kStarMagnitudeLimit));  // captures need the real sky
        return;
    }
    pendingSky_ = std::async(std::launch::async, loadSkyData, directory, kStarMagnitudeLimit);
}

void Application::pollSky()
{
    if (pendingSky_.valid() &&
        pendingSky_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        adoptSky(pendingSky_.get());
    }
}

void Application::adoptSky(SkyData data)
{
    try
    {
        renderer_.setSkyImages(data.images);
        if (data.catalog)
        {
            renderer_.setStars(astro::toGpuStars(*data.catalog));
            catalog_ = std::move(data.catalog);
        }
    }
    catch (const std::exception& e)
    {
        data.problems.emplace_back(e.what());
    }
    skyStatus_ = catalog_ ? std::format("{} stars from the HYG catalog", catalog_->stars.size())
                          : std::string("Placeholder stars: the star catalog is missing");
    if (!data.problems.empty())
    {
        skyStatus_ += std::format("; {} sky file(s) missing, see the log", data.problems.size());
        for (const std::string& problem : data.problems)
        {
            log::warn("Sky data: {}", problem);
        }
    }
    log::info("Sky loaded in {:.1f} s: {}", data.seconds, skyStatus_);
    if (pendingLookAt_ && catalog_)
    {
        const std::string name = *pendingLookAt_;
        pendingLookAt_.reset();
        lookAtName(name);
    }
}

void Application::advanceClock(double realSeconds)
{
    if (worldHeld())
    {
        return;
    }
    if (!hudSettings_.timePaused)
    {
        simTime_ = simTime_.plusSeconds(realSeconds * hudSettings_.timeScale);
    }
    identifiedAge_ += realSeconds;
    animationSeconds_ = std::fmod(animationSeconds_ + realSeconds, 3600.0);
}

void Application::updateWeather(double realSeconds)
{
    weather_ = weatherAt(scenario_.climate, scenario_.day, simTime_, scenario_.sky.utcOffsetHours,
                         scenario_.habitat.terrain.seed);
    // While the weather runs itself the sliders follow it, so holding it starts from what is
    // outside the window rather than jumping.
    if (!hudSettings_.forceWeather)
    {
        hudSettings_.cloudCover  = static_cast<float>(weather_.cloudCover);
        hudSettings_.rain        = static_cast<float>(weather_.rain);
        hudSettings_.wetness     = static_cast<float>(weather_.wetness);
        hudSettings_.mist        = static_cast<float>(weather_.mist);
        hudSettings_.windSpeedMS = static_cast<float>(weather_.windAlongMS);
    }
    else
    {
        weather_.cloudCover  = static_cast<double>(hudSettings_.cloudCover);
        weather_.rain        = static_cast<double>(hudSettings_.rain);
        weather_.wetness     = static_cast<double>(hudSettings_.wetness);
        weather_.mist        = static_cast<double>(hudSettings_.mist);
        weather_.windAlongMS = static_cast<double>(hudSettings_.windSpeedMS);
    }
    if (!hudSettings_.forceSeason)
    {
        hudSettings_.season = static_cast<float>(weather_.season);
    }
    else
    {
        weather_.season = static_cast<double>(hudSettings_.season);
    }
    weather_.look = seasonLook(weather_.season);
    // The clouds blow with the wind in real time, like the spin: the sky is not a clock.
    blowClouds(cloudSettings_, *geometry_, scenario_.climate, weather_, animationSeconds_,
               realSeconds);
    gustDriftM_ = blowGusts(gustDriftM_, weather_.windAlongMS, realSeconds);
    flockDriftM_ += kFlockWind * weather_.windAlongMS * realSeconds;
}

void Application::setVisitSeconds(double seconds)
{
    animationSeconds_ = seconds;
    // The wind the slider shows is the one that blows, held or not.
    gustDriftM_  = blowGusts(0.0, static_cast<double>(hudSettings_.windSpeedMS), seconds);
    flockDriftM_ = kFlockWind * static_cast<double>(hudSettings_.windSpeedMS) * seconds;
}

audio::SoundMix Application::soundMix() const
{
    audio::SoundMix mix;
    const Vec3d     eye    = player_.eyePosition();
    const double    theta  = HabitatGeometry::angleOf(eye);
    const double    radius = std::hypot(eye.x, eye.y);
    const auto      ground = geometry_->groundRadius(eye.z, theta);
    const double    height = ground ? *ground - radius : 1000.0;
    const double    speed  = glm::length(player_.velocity());

    // Wind: hardly a sound in the open on a fair day, more up high, and the rush of air when you
    // fly fast.
    const double breeze = weather_.windAlongMS / 12.0;
    mix.wind =
        std::clamp(0.05 + std::pow(breeze, 1.2) + (0.25 * glm::smoothstep(5.0, 250.0, height)) +
                       std::pow(speed / 40.0, 1.3),
                   0.0, 1.0);
    mix.windSpeedMS = weather_.windAlongMS + (0.5 * speed);

    // What is within earshot: woods on rings of points around you, and the nearest water.
    double woods = 0.0;
    for (const double reach : {0.0, 30.0, 70.0})
    {
        const double falloff = 1.0 - (reach / 100.0);
        for (int k = 0; k < (reach > 0.0 ? 6 : 1); ++k)
        {
            const double angle = (2.0 * kPi * k) / 6.0;
            const double z     = eye.z + (reach * std::cos(angle));
            const double around =
                theta + ((reach * std::sin(angle)) / std::max(geometry_->radius(), 1.0));
            woods = std::max(woods, geometry_->forestDensity(z, around) * falloff);
        }
    }
    // A stream chatters and carries; a lake only laps. A river that runs through a lake is still.
    const auto heardFrom = [](double metres, double halfAtM, double silentAtM) {
        const double away = std::max(metres, 0.0);
        return halfAtM / (halfAtM + away) * (1.0 - glm::smoothstep(0.4, 1.0, away / silentAtM));
    };
    const Landscape& land        = geometry_->landscape();
    const double     bank        = land.riverBankDistance(eye.z, theta);
    const double     shore       = land.shoreDistance(eye.z, theta);
    const double     still       = glm::smoothstep(0.0, 8.0, bank - shore);
    const double     onTheGround = 1.0 - glm::smoothstep(4.0, 90.0, height);
    const double     daylight    = daylightFactor(mirrorAngle());
    mix.leaves                   = std::clamp(woods * (0.35 + breeze), 0.0, 1.0) * onTheGround;
    mix.stream                   = heardFrom(bank, 8.0, 80.0) * (1.0 - still) * onTheGround;
    mix.shore                    = heardFrom(shore, 6.0, 40.0) * still * onTheGround;
    mix.rain = std::max(weather_.rain, showerAt(*geometry_, cloudSettings_, weather_, eye));
    const bool inTown = settlements_ != nullptr && settlements_->townAt(eye.z, theta) != nullptr;
    mix.town          = inTown ? 0.8 * onTheGround : 0.0;
    mix.night         = 1.0 - glm::smoothstep(0.05, 0.4, daylight);
    // Birds sing in the woods and hedges and keep quiet in the rain; crickets take over at night.
    mix.birds  = (0.4 + (0.6 * woods)) * (1.0 - weather_.rain) * (0.4 + (0.6 * onTheGround)) *
                 (inTown ? 0.6 : 1.0);
    mix.facing = look_.yaw();
    // A train keeps most of it out, until its doors open.
    if (const Tram* car = aboard_ ? carOf(trams_, aboard_->place()) : nullptr)
    {
        mix.inside = 1.0 - (0.7 * car->doorsOpen);
    }
    mix.windLevel = static_cast<double>(hudSettings_.windVolume);
    mix.birdLevel = static_cast<double>(hudSettings_.birdVolume);
    // A world that is held still is silent.
    mix.master = worldHeld() ? 0.0 : static_cast<double>(hudSettings_.volume);
    return mix;
}

void Application::updateSound(double realSeconds)
{
    if (!audio_ || geometry_ == nullptr)
    {
        return;
    }
    if (pendingRecordings_.valid() &&
        pendingRecordings_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        auto recordings = std::make_shared<const audio::Recordings>(pendingRecordings_.get());
        for (const std::string& problem : recordings->problems)
        {
            log::warn("Sound: {}", problem);
        }
        audio_->setRecordings(std::move(recordings));
    }
    audio_->setMix(soundMix());
    // Footsteps: one every stride while walking on the ground, or on a train's floor.
    if (aboard_ || (player_.locomotion() == Locomotion::WALK && player_.grounded()))
    {
        const Vec3d  up       = HabitatGeometry::localUp(player_.eyePosition());
        const Vec3d  velocity = player_.velocity();
        const double speed =
            aboard_ ? aboard_->speed() : glm::length(velocity - (up * glm::dot(velocity, up)));
        const bool running = speed > 3.2;
        stride_ += speed * realSeconds;
        if (speed < 0.3)
        {
            stride_ = 0.0;
        }
        else if (stride_ >= (running ? 1.25 : 0.75))
        {
            stride_ = 0.0;
            audio_->play(running ? audio::Sound::RUN : audio::Sound::FOOTSTEP,
                         0.7 + (0.3 * weather_.wetness));
        }
    }
}

astro::SpinAxis Application::spinAxis() const
{
    return axisPointsAtSun(geometry_->kind()) ? astro::SpinAxis::TOWARD_SUN
                                              : astro::SpinAxis::ECLIPTIC_NORTH;
}

void Application::updateSky()
{
    sky_            = astro::computeSky(scenario_.sky.location, simTime_);
    habitatFromSky_ = astro::habitatFromEqj(sky_.sunDirection, spinPhase_, spinAxis());
    if (hudSettings_.followSchedule)
    {
        const double hour  = astro::hourOfDay(simTime_, scenario_.sky.utcOffsetHours);
        const auto   today = seasonalDay(scenario_.day, scenario_.climate, weather_.season);
        hudSettings_.mirrorAngleDeg = static_cast<float>(scheduledMirrorAngleDeg(today, hour));
    }
}

void Application::setTime(astro::SimTime time)
{
    simTime_ = time;
    status_  = std::format("Time set to {}", astro::formatIsoTime(time));
    updateSky();
}

void Application::stepTimeScale(int steps)
{
    // The preset nearest the current scale, then that many presets faster or slower.
    std::size_t nearest = 0;
    for (std::size_t i = 0; i < kTimeScales.size(); ++i)
    {
        if (std::abs(std::log(kTimeScales.at(i) / hudSettings_.timeScale)) <
            std::abs(std::log(kTimeScales.at(nearest) / hudSettings_.timeScale)))
        {
            nearest = i;
        }
    }
    const auto index = std::clamp(static_cast<std::ptrdiff_t>(nearest) + steps, std::ptrdiff_t{0},
                                  static_cast<std::ptrdiff_t>(kTimeScales.size()) - 1);
    hudSettings_.timeScale  = kTimeScales.at(static_cast<std::size_t>(index));
    hudSettings_.timePaused = false;
    status_                 = std::format("Time runs at {}", timeScaleName(hudSettings_.timeScale));
}

void Application::identify()
{
    const Vec3d eye     = player_.eyePosition();
    const Vec3d forward = look_.forward();
    // Only what can be seen: the line of sight must leave the habitat through a window.
    if (const auto hit = geometry_->raycast(eye, forward, 4.0 * geometry_->spec().lengthM))
    {
        const Vec3d point = eye + (forward * *hit);
        const auto  kind  = geometry_->regionAt(point.z, HabitatGeometry::angleOf(point)).kind;
        if (kind != RegionKind::WINDOW)
        {
            identified_.reset();
            status_ = "That is the land across the habitat. Look out through a window.";
            return;
        }
    }
    const Vec3d direction = glm::transpose(habitatFromSky_) * forward;
    identified_           = astro::identifyInSky(direction, sky_, catalog_ ? &*catalog_ : nullptr);
    identifiedAge_        = 0.0;
    status_ = identified_ ? std::format("{}: {}", identified_->name, identified_->details)
                          : std::string(
                                "Nothing bright there. Point the crosshair at a "
                                "star, a planet, Earth or the Moon.");
}

void Application::lookAtBody(astro::Body body)
{
    const auto found = std::ranges::find(sky_.bodies, body, &astro::VisibleBody::body);
    if (found == sky_.bodies.end())
    {
        status_ = std::format("{} is not in the sky model", astro::bodyName(body));
        return;
    }
    lookOut(found->direction, astro::bodyName(body));
}

void Application::lookAtName(std::string_view name)
{
    if (name == "partner")
    {
        lookAtPartner();
        return;
    }
    if (const auto body = astro::bodyFromName(name))
    {
        lookAtBody(*body);
        return;
    }
    if (!catalog_)
    {
        pendingLookAt_ = std::string(name);  // once the star catalog has loaded
        return;
    }
    if (const astro::CatalogStar* star = catalog_->find(name))
    {
        lookOut(star->direction, astro::displayName(*star));
        return;
    }
    status_ = std::format("There is no planet or named star called '{}'", name);
    log::warn("{}", status_);
}

void Application::lookAtPartner()
{
    // The partner lies along +X of the habitat at rest (spin phase 0).
    lookOut(glm::transpose(astro::habitatFromEqj(sky_.sunDirection, 0.0, spinAxis())) *
                Vec3d(1.0, 0.0, 0.0),
            "the partner cylinder");
}

void Application::lookOut(Vec3d directionEqj, std::string_view name)
{
    // directionEqj is a copy: it often points into sky_, which updateSky() below replaces.
    const DaylightKind daylight = daylightKindFor(geometry_->kind());
    if (daylight == DaylightKind::END_CAPS || daylight == DaylightKind::POLAR_WINDOWS)
    {
        lookThroughEnd(directionEqj, name);
        return;
    }
    if (geometry_->enclosure().torus())
    {
        lookThroughCeiling(directionEqj, name);
        return;
    }
    // Turn the habitat so the direction lies straight out from window 0 (angle 0) ...
    const Vec3d atRest = astro::habitatFromEqj(sky_.sunDirection, 0.0, spinAxis()) * directionEqj;
    spinPhase_         = std::fmod(std::atan2(atRest.y, atRest.x) + (2.0 * kPi), 2.0 * kPi);
    updateSky();
    const Vec3d d = habitatFromSky_ * directionEqj;  // now in the x-z plane, x >= 0

    // ... and float just off the axis on the other side, looking out through the middle of it.
    const HabitatGeometry& geometry = *geometry_;
    constexpr double       kOffAxis = 60.0;
    const double           reach    = (geometry.radius() + kOffAxis) / std::max(d.x, 1e-3);
    const double           middle   = 0.5 * (geometry.floorZMin() + geometry.floorZMax());
    const double           margin =
        std::min(500.0, 0.25 * (geometry.walkableZMax() - geometry.walkableZMin()));
    const double z = std::clamp(middle - (reach * d.z), geometry.walkableZMin() + margin,
                                geometry.walkableZMax() - margin);
    player_.setLocomotion(Locomotion::FLY);
    player_.teleport(Vec3d(-kOffAxis, 0.0, z));
    look_.setFrame(player_.viewUp(), kNorth);
    const Vec3d  up         = look_.up();
    const Vec3d  horizontal = d - (glm::dot(d, up) * up);
    const double yaw =
        std::atan2(glm::dot(horizontal, glm::cross(up, kNorth)), glm::dot(horizontal, kNorth));
    const double pitch = std::asin(std::clamp(glm::dot(d, up), -1.0, 1.0));
    look_.setAngles(yaw, pitch);

    const Vec3d exit = player_.eyePosition() + (d * reach);
    status_ = exit.z > geometry.floorZMin() && exit.z < geometry.floorZMax()
                  ? std::format(
                        "Looking at {} through a window; the spin carries it past every "
                        "{:.0f} s",
                        name, 2.0 * kPi / geometry.omega())
                  : std::format("{} is nearly along the spin axis: the endcaps hide it", name);
}

void Application::lookThroughCeiling(Vec3d directionEqj, std::string_view name)
{
    // A torus's windows are in its ceiling, facing the hub: float just under the glass between
    // two spokes and look up across the wheel, turned so the line of sight passes well clear of the
    // hub and its ring of mirrors. The rest of the ring stands all round the wheel's plane, so
    // whatever lies within a few degrees of that plane is hidden behind its far side.
    const TorusShape torus = geometry_->enclosure().torus().value_or(TorusShape{});
    const double     theta = 0.5 * (torus.spokeAngle(0) + torus.spokeAngle(1));
    const double     eyeR  = torus.ceilingRadiusAt(0.0) + 8.0;
    const double     pass  = std::min(250.0, 0.4 * eyeR);  // from the axis
    const double     gamma = std::asin(pass / eyeR);
    const Vec3d  atRest = astro::habitatFromEqj(sky_.sunDirection, 0.0, spinAxis()) * directionEqj;
    const double want   = theta + kPi - gamma;  // seen from above: across the wheel, beside the hub
    spinPhase_          = std::fmod(std::atan2(atRest.y, atRest.x) - want + (4.0 * kPi), 2.0 * kPi);
    updateSky();
    const Vec3d d = habitatFromSky_ * directionEqj;
    player_.setLocomotion(Locomotion::FLY);
    player_.teleport(radial(theta) * eyeR);
    look_.setFrame(player_.viewUp(), kNorth);
    const Vec3d  up         = look_.up();
    const Vec3d  horizontal = d - (glm::dot(d, up) * up);
    const double yaw =
        std::atan2(glm::dot(horizontal, glm::cross(up, kNorth)), glm::dot(horizontal, kNorth));
    look_.setAngles(yaw, std::asin(std::clamp(glm::dot(d, up), -1.0, 1.0)));
    // Across the wheel to the far side of the ring: how far off the wheel's plane the line is
    // there.
    const double inner  = torus.ceilingRadiusAt(0.0);
    const double across = std::sqrt((eyeR * eyeR) - (pass * pass)) +
                          std::sqrt(std::max((inner * inner) - (pass * pass), 0.0));
    const double level  = std::hypot(d.x, d.y);
    const double off    = level > 1e-6 ? across * std::abs(d.z) / level : 1e9;
    status_ =
        off > torus.tubeRadiusM + 5.0
            ? std::format(
                  "Looking at {} through the windows in the ceiling; the spin carries it "
                  "past every {:.0f} s",
                  name, 2.0 * kPi / geometry_->omega())
            : std::format("{} lies in the plane of the wheel: the far side of the ring hides it",
                          name);
}

void Application::lookThroughEnd(Vec3d directionEqj, std::string_view name)
{
    // The only windows are the glass end caps, square to the axis: float by the axis, as far back
    // from the nearer one as still lets the direction through it, and look out. The spin turns
    // the sky about the axis, so whatever is seen there circles the middle of the glass. A
    // sphere's polar windows are the same: a line through the rim's circle goes out through the
    // glass beyond it.
    updateSky();
    const HabitatGeometry& geometry = *geometry_;
    const Vec3d            d        = habitatFromSky_ * directionEqj;
    const double           slant    = std::acos(std::min(std::abs(d.z), 1.0));  // from the axis
    const double glass  = d.z >= 0.0 ? geometry.profile().zMax() : geometry.profile().zMin();
    const double length = geometry.profile().zMax() - geometry.profile().zMin();
    const bool   sphere = geometry.kind() == HabitatKind::BERNAL_SPHERE;
    const double rim    = sphere ? geometry.floorRadiusAt(glass) : geometry.radius();
    const double fits   = rim / std::max(std::tan(slant), 1e-6);
    const double back   = std::clamp(0.5 * fits, 10.0, length - 20.0);
    player_.setLocomotion(Locomotion::FLY);
    player_.teleport(Vec3d(-5.0, 0.0, glass - std::copysign(back, d.z)));
    look_.setFrame(player_.viewUp(), kNorth);
    const Vec3d  up         = look_.up();
    const Vec3d  horizontal = d - (glm::dot(d, up) * up);
    const double yaw =
        std::atan2(glm::dot(horizontal, glm::cross(up, kNorth)), glm::dot(horizontal, kNorth));
    look_.setAngles(yaw, std::asin(std::clamp(glm::dot(d, up), -1.0, 1.0)));
    status_ =
        fits > 10.0
            ? std::format(
                  "Looking at {} through the glass {}; the spin carries it round every "
                  "{:.0f} s",
                  name, sphere ? "of the polar window" : "at the end", 2.0 * kPi / geometry.omega())
            : std::format("{} lies beside the habitat: neither end looks toward it", name);
}

double Application::mirrorAngle() const
{
    return degreesToRadians(static_cast<double>(hudSettings_.mirrorAngleDeg));
}

double Application::autoExposure() const
{
    if (!hudSettings_.autoExposure)
    {
        return 1.0;
    }
    // Eyes adapt: about 1x in daylight, up to kNightExposure^0.8 in the dark. A cloudy day is
    // dimmer than a clear one, but it does not look it, so the eye opens for that too.
    const double daylight =
        daylightFactor(mirrorAngle()) * std::lerp(1.0, gpu::cloudShade(weather_.cloudCover), 0.45);
    const double dusk =
        kAfterglowLevel * afterglow(mirrorAngle()) * geometry_->spec().mirrors.skyGlass;
    // By day a meadow in the sun belongs a little above middle grey, not near white.
    // At dusk it opens a little further than the light alone asks: there is much to make out yet.
    const double late =
        std::clamp(dusk / kAfterglowLevel, 0.0, 1.0) * (1.0 - std::min(daylight, 1.0));
    return std::pow(1.0 / (daylight + dusk + (1.0 / kNightExposure)), 0.8) *
           std::lerp(1.0, kDuskExposure, late) *
           std::lerp(1.0, kDayExposure, std::min(daylight, 1.0));
}

/// By day the eye also adapts to what it looks at: down among the trees or up at the clouds. After
/// dark autoExposure() knows best, and a lit window must not dim the stars.
EyeSettings Application::eyeSettings() const
{
    const double day = std::clamp(daylightFactor(mirrorAngle()), 0.0, 1.0);
    return {.exposure  = static_cast<float>(autoExposure()),
            .strength  = hudSettings_.autoExposure ? static_cast<float>(0.62 * day) : 0.0F,
            .stopsDown = 0.5F,
            .stopsUp   = 1.0F,
            // For a picture it has settled, however long it had been looking.
            .frameSeconds = photo_ && photo_->taking ? 1.0e6F : static_cast<float>(frameSeconds_)};
}

std::optional<SkyLabel> Application::skyLabel() const
{
    if (!identified_ || identifiedAge_ > kLabelSeconds + kLabelFadeSeconds)
    {
        return std::nullopt;
    }
    const ImVec2 size   = ImGui::GetIO().DisplaySize;
    const double aspect = static_cast<double>(size.x) / std::max(1.0, static_cast<double>(size.y));
    const Vec4d  clip   = cameraRelativeViewProjection(camera(), aspect) *
                          Vec4d(habitatFromSky_ * identified_->direction, 0.0);
    if (clip.w <= 0.0)
    {
        return std::nullopt;  // behind the viewer
    }
    const double x = ((clip.x / clip.w) * 0.5) + 0.5;
    const double y = 0.5 - ((clip.y / clip.w) * 0.5);
    return SkyLabel{
        .screen  = ImVec2(static_cast<float>(x) * size.x, static_cast<float>(y) * size.y),
        .name    = identified_->name,
        .details = identified_->details,
        .fade    = static_cast<float>(std::clamp(
            (kLabelSeconds + kLabelFadeSeconds - identifiedAge_) / kLabelFadeSeconds, 0.0, 1.0))};
}

std::vector<TourName> Application::tourNames() const
{
    std::vector<TourName> names;
    names.reserve(tours_.size());
    for (const Tour& tour : tours_)
    {
        names.push_back({.name = tour.name, .blurb = tour.blurb, .lengthS = tour.lengthS()});
    }
    return names;
}

void Application::followUp()
{
    const Vec3d eye  = player_.eyePosition();
    const bool  high = !player_.grounded() && player_.locomotion() != Locomotion::WALK &&
                       std::hypot(eye.x, eye.y) < kFreeViewShare * geometry_->radius();
    if (!high)
    {
        look_.setFrame(player_.viewUp(), kNorth);
        return;
    }
    // Up near the axis "up" turns over in a moment. The view stays where it was pointing, and the
    // roll that leaves is eased away rather than snapped.
    const Quatd roll  = look_.setFrameKeepingView(player_.viewUp(), kNorth);
    const Quatd local = glm::conjugate(look_.orientation()) * roll * look_.orientation();
    viewRoll_         = std::remainder(viewRoll_ + (2.0 * std::atan2(local.z, local.w)), 2.0 * kPi);
}

void Application::faceExactly(const Quatd& orientation)
{
    look_.setFrame(player_.viewUp(), kNorth);
    look_.face(orientation);
    const Quatd local = glm::conjugate(look_.orientation()) * orientation;
    viewRoll_         = std::remainder(2.0 * std::atan2(local.z, local.w), 2.0 * kPi);
}

void Application::startJourney(double seconds)
{
    if (!scenario_.journey)
    {
        status_ = "This habitat has no guided crossing (its tours are in the panel)";
        return;
    }
    aboard_.reset();
    const auto marked = [&](const std::string& name) -> const Bookmark& {
        return *std::ranges::find(scenario_.bookmarks, name, &Bookmark::name);
    };
    const Bookmark& from = marked(scenario_.journey->from);
    const Bookmark& to   = marked(scenario_.journey->to);
    const auto      end  = [&](const Bookmark& mark, const Vec2d& landmark) {
        const LandBand&   band  = geometry_->band(mark.band.value_or(startValley()));
        const SurfaceSpot spot  = band.toSurface(Vec2d(mark.acrossM, mark.alongM));
        const SurfaceSpot there = band.toSurface(landmark);
        const Vec3d       eye   = standingEye(spot);
        LookRig           rig(HabitatGeometry::localUp(eye), kNorth);
        rig.setAngles(degreesToRadians(bandYaw(mark.headingDeg)), degreesToRadians(mark.pitchDeg));
        return JourneyEnd{.eye      = eye,
                          .forward  = rig.forward(),
                          .landmark = geometry_->surfacePoint(there.z, there.theta)};
    };
    touring_.reset();
    applyBookmark(from);  // its hour, its weather
    std::optional<JourneyTube> tube;
    if (const auto& torus = geometry_->enclosure().torus())
    {
        tube =
            JourneyTube{.centreRadiusM = torus->centreRadiusM, .tubeRadiusM = torus->tubeRadiusM};
    }
    journey_.emplace(end(from, scenario_.journey->fromLandmark),
                     end(to, scenario_.journey->toLandmark), JourneyPace{}, tube);
    journeySeconds_ = seconds;
    setVisitSeconds(seconds);  // the train is on its way as the journey begins
    stepJourney(0.0);
}

void Application::stepJourney(double realSeconds)
{
    if (!journey_)
    {
        return;
    }
    journeySeconds_ += realSeconds;
    const bool arrived = journeySeconds_ >= journey_->lengthS();
    journeyPose_       = journey_->at(journeySeconds_);
    player_.setLocomotion(Locomotion::FLY);
    player_.teleport(journeyPose_.eye);
    if (!options_.fieldOfViewDeg)
    {
        normalFovDeg_               = static_cast<float>(journeyPose_.fovDeg);
        hudSettings_.fieldOfViewDeg = normalFovDeg_;
    }
    if (arrived)
    {
        stopJourney();
        player_.setLocomotion(Locomotion::WALK);  // arrived: standing there, free to look about
        if (!scenario_.journey)
        {
            return;
        }
        const auto to =
            std::ranges::find(scenario_.bookmarks, scenario_.journey->to, &Bookmark::name);
        if (to != scenario_.bookmarks.end())
        {
            status_ = to->caption;
            say(to->caption);
        }
    }
}

void Application::stopJourney()
{
    faceExactly(journeyPose_.orientation);
    journey_.reset();
    status_ = "You have the controls: W flies where you look, F lands";
    say(status_);
}

void Application::startTour(std::size_t which)
{
    if (which >= tours_.size())
    {
        return;
    }
    aboard_.reset();
    touring_                 = which;
    tourSeconds_             = 0.0;
    hudSettings_.showEditor  = false;
    hudSettings_.showGallery = false;
    hudSettings_.showAlmanac = false;
    player_.setLocomotion(Locomotion::FLY);
    status_ = std::format("Tour: {}", tours_[which].name);
}

void Application::stepTour(double realSeconds)
{
    if (!touring_)
    {
        return;
    }
    const Tour& tour = tours_[*touring_];
    tourSeconds_ += realSeconds;
    const TourFrame frame = tourAt(tour, tourSeconds_);
    tourCaption_          = frame.caption;
    tourFade_             = frame.captionFade;
    if (frame.finished)
    {
        touring_.reset();
        tourCaption_.clear();
        tourFade_ = 0.0;
        status_   = "Tour finished";
        return;
    }
    // The tour flies the camera and sets the habitat to whatever the stop asks for.
    const TourStop& stop = tour.stops[frame.stop];
    if (stop.mirrorAngleDeg)
    {
        hudSettings_.mirrorAngleDeg = static_cast<float>(*stop.mirrorAngleDeg);
        hudSettings_.followSchedule = false;
    }
    if (stop.weather)
    {
        const Weather held        = weatherNamed(*stop.weather).value_or(Weather{});
        hudSettings_.forceWeather = true;
        hudSettings_.cloudCover   = static_cast<float>(held.cloudCover);
        hudSettings_.rain         = static_cast<float>(held.rain);
        hudSettings_.wetness      = static_cast<float>(held.wetness);
        hudSettings_.mist         = static_cast<float>(held.mist);
    }
    if (stop.timeScale)
    {
        hudSettings_.timeScale  = *stop.timeScale;
        hudSettings_.timePaused = false;
    }
    flyTo(frame.eye, frame.yawDeg, frame.pitchDeg);
}

glm::uvec2 Application::windowSize() const
{
    if (photo_ && photo_->taking)
    {
        // However the window is pulled about meanwhile, every exposure has the size of the first.
        return photo_->taking->size;
    }
    // Captures and benchmarks come out at the size asked for, whatever the compositor made of the
    // window. (The HUD is laid out for the window, so a picture with the HUD keeps its size.)
    if ((options_.capturePath || options_.benchmark) && options_.windowSize && !options_.captureUi)
    {
        return {static_cast<std::uint32_t>(options_.windowSize->width),
                static_cast<std::uint32_t>(options_.windowSize->height)};
    }
    int width  = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_.get(), &width, &height);
    return {static_cast<std::uint32_t>(std::max(width, 0)),
            static_cast<std::uint32_t>(std::max(height, 0))};
}

glm::uvec2 Application::photoSize() const
{
    const auto scale =
        hudSettings_.photoMode && hudSettings_.trails
            ? 1U
            : static_cast<std::uint32_t>(std::clamp(hudSettings_.captureScale, 1, 4));
    return windowSize() * scale;
}

AlmanacState Application::almanacState() const
{
    AlmanacState state;
    state.geometry           = geometry_.get();
    state.metrics            = metrics_;
    state.weather            = weather_;
    state.day                = seasonalDay(scenario_.day, scenario_.climate, weather_.season);
    state.mirrorAngleRad     = mirrorAngle();
    state.localHour          = astro::hourOfDay(simTime_, scenario_.sky.utcOffsetHours);
    state.eye                = player_.eyePosition();
    state.velocity           = player_.velocity();
    state.location           = scenario_.sky.location;
    state.sky                = sky_.bodies.empty() ? nullptr : &sky_;
    state.partner            = geometry_->spec().partner.enabled;
    state.partnerSeparationM = geometry_->spec().partner.separationM;
    if (settlements_)
    {
        state.towns     = settlements_->townCount();
        state.farms     = settlements_->places.size() - settlements_->townCount();
        state.buildings = settlements_->buildings.size();
    }
    state.treeMillions = trees_ ? static_cast<double>(trees_->treeCount()) / 1e6 : 0.0;
    state.tramLines    = tramLines_.size();
    for (const TramLine& line : tramLines_)
    {
        state.tramStops += line.stops.size();
        state.trackKm += line.lengthM / 1000.0;
    }
    return state;
}

SkyModel Application::skyModel() const
{
    const astro::CalendarTime utc = astro::toCalendar(simTime_);
    SkyModel                  model;
    model.clock     = std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02} UTC", utc.year, utc.month,
                                  utc.day, utc.hour, utc.minute, static_cast<int>(utc.second));
    model.time      = simTime_;
    model.localHour = astro::hourOfDay(simTime_, scenario_.sky.utcOffsetHours);
    model.location  = astro::locationName(scenario_.sky.location);
    model.partner   = geometry_->spec().partner.enabled;
    model.sky       = &sky_;
    for (const astro::VisibleBody& body : sky_.bodies)
    {
        if (body.body == astro::Body::EARTH)
        {
            model.earth = &body;
        }
        else if (body.body == astro::Body::MOON)
        {
            model.moon = &body;
        }
    }
    model.loading  = pendingSky_.valid();
    model.status   = skyStatus_;
    model.exposure = autoExposure();
    model.label    = skyLabel();
    return model;
}

std::vector<BodyDraw> Application::bodyDraws(const gpu::LightingSettings& lighting) const
{
    std::vector<const astro::VisibleBody*> disks;
    for (const astro::VisibleBody& body : sky_.bodies)
    {
        if (body.body == astro::Body::EARTH || body.body == astro::Body::MOON)
        {
            disks.push_back(&body);
        }
    }
    std::ranges::sort(disks, std::ranges::greater{}, &astro::VisibleBody::distanceKm);

    // Sunlit Earth is as bright as sunlit fields; at night, with the view brightened for the dark
    // land, it would be a white blur. Like a photographer bracketing, keep the sunlit sides at
    // their daytime exposure (Earth's city lights still get the night brightening).
    const auto            compensation = static_cast<float>(1.0 / autoExposure());
    std::vector<BodyDraw> draws;
    for (const astro::VisibleBody* body : disks)
    {
        BodyDraw draw{.uniforms = gpu::makeBodyUniforms(*body, habitatFromSky_, lighting),
                      .textures = body->body == astro::Body::EARTH ? BodyTextures::EARTH
                                                                   : BodyTextures::MOON};
        draw.uniforms.sunlight =
            Vec4f(Vec3f(draw.uniforms.sunlight) * compensation, draw.uniforms.sunlight.w);
        draws.push_back(draw);
    }
    return draws;
}

// ---- Frames ------------------------------------------------------------------------------------

Camera Application::camera() const
{
    Camera camera;
    camera.position = player_.eyePosition();
    camera.orientation =
        journey_ ? journeyPose_.orientation
                 : look_.orientation() * glm::angleAxis(viewRoll_, Vec3d(0.0, 0.0, 1.0));
    camera.verticalFovRadians = degreesToRadians(static_cast<double>(hudSettings_.fieldOfViewDeg));
    if (photo_)
    {
        camera.orientation = photo_->orientation;
        if (photo_->taking)
        {
            // Each exposure looks through another part of every pixel.
            const PictureTaking& taking = *photo_->taking;
            const Vec2d          size   = Vec2d(taking.size * static_cast<unsigned>(taking.scale));
            camera.lensShift = taking.offsets.at(taking.next) * 2.0 / glm::max(size, Vec2d(1.0));
        }
    }
    return camera;
}

void Application::updateStats(double realSeconds)
{
    if (realSeconds > 0.0)
    {
        frameMs_ += ((realSeconds * 1000.0) - frameMs_) * kStatsSmoothing;
        fps_ = frameMs_ > 0.0 ? 1000.0 / frameMs_ : 0.0;
    }
}

HudActions Application::drawUi()
{
    if (journey_)
    {
        return {};
    }
    if (!showHud_ && !photo_)
    {
        constexpr std::string_view kKeys =
            "J  cross to the other shore      1-5  views      F  fly      F2  photo mode      "
            "F1  instruments";
        drawCaption(caption_, kKeys, std::min(1.0, captionSeconds_ / 1.5));
        return {};
    }
    const HudModel model{
        .gpu            = &device_.info(),
        .samples        = renderer_.sceneFormats().samples,
        .fps            = fps_,
        .frameMs        = frameMs_,
        .chunksDrawn    = chunksDrawn_,
        .trianglesDrawn = trianglesDrawn_,
        .title          = scenario_.title,
        .geometry       = geometry_.get(),
        .metrics        = &metrics_,
        .trees          = trees_ ? trees_->treeCount() : 0,
        .towns          = settlements_ ? settlements_->townCount() : 0,
        .farms       = settlements_ ? settlements_->places.size() - settlements_->townCount() : 0,
        .buildings   = settlements_ ? settlements_->buildings.size() : 0,
        .movingProps = physics_ ? physics_->awakeProps() : 0,
        .birds       = birdPoses_.size(),
        .people      = peoplePoses_.size(),
        .tramLines   = tramLines_.size(),
        .tramStops =
            std::accumulate(tramLines_.begin(), tramLines_.end(), std::size_t{0},
                            [](std::size_t n, const TramLine& l) { return n + l.stops.size(); }),
        .trams = trams_.size(),
        .trackKm =
            std::accumulate(tramLines_.begin(), tramLines_.end(), 0.0,
                            [](double km, const TramLine& l) { return km + (l.lengthM / 1000.0); }),
        .place         = placeName(),
        .player        = &player_,
        .mouseCaptured = input_.mouseCaptured(),
        .generating    = pending_.valid(),
        .status        = status_,
        .throwReport   = ball_ ? std::optional<ThrowReport>(ball_->report) : std::nullopt,
        .sky           = skyModel(),
        .sound         = audio_ != nullptr && audio_->isOpen(),
        .weather       = weather_,
        .almanac       = almanacPages(almanacState()),
        .tours         = tourNames(),
        .tourCaption   = tourCaption_,
        .tourFade      = tourFade_,
        .touring       = touring_.has_value(),
        .photoWidth    = photoSize().x,
        .photoHeight   = photoSize().y,
        .photoTaken    = photo_ && photo_->taking ? static_cast<int>(photo_->taking->next) : 0,
        .photoOf = photo_ && photo_->taking ? static_cast<int>(photo_->taking->offsets.size()) : 0,
        .cloudBaseM = scenario_.climate.cloudBaseM,
        .cloudTopM  = scenario_.climate.cloudTopM,
    };
    return drawHud(model, hudSettings_, editor_, player_.settings);
}

/// Walking, flying, wings and the comfort toggle: how the player gets about.
void Application::applyMoveInput(const InputFrame& input, const HudActions& actions)
{
    if (aboard_ && (input.ride || input.toggleLocomotion || actions.toggleLocomotion))
    {
        leaveTrain();
        return;
    }
    if (input.ride)
    {
        boardTrain();
        return;
    }
    if (input.toggleLocomotion || actions.toggleLocomotion)
    {
        player_.setLocomotion(player_.locomotion() == Locomotion::WALK ? Locomotion::FLY
                                                                       : Locomotion::WALK);
    }
    if (input.toggleWings || actions.toggleWings)
    {
        const bool on = player_.locomotion() != Locomotion::WINGS;
        player_.setLocomotion(on ? Locomotion::WINGS : Locomotion::WALK);
        status_ = on ? "Wings on: run and jump to take off (space flaps). They only carry you "
                       "where the gravity has fallen away, up near the axis"
                     : "Wings off";
    }
    if (input.toggleComfort)
    {
        player_.settings.comfortMode = !player_.settings.comfortMode;
        status_ = player_.settings.comfortMode ? "Comfort mode: no Coriolis force on you"
                                               : "Comfort mode off: jumps drift with the spin";
    }
    if (input.wheel != 0.0 && player_.locomotion() == Locomotion::FLY)
    {
        double& speed = player_.settings.flySpeed;
        speed = std::clamp(speed * std::pow(kWheelStep, input.wheel), kMinFlySpeed, kMaxFlySpeed);
    }
}

/// What is on the screen besides the view.
void Application::applyPanelInput(const InputFrame& input, const HudActions& actions)
{
    if (input.toggleEditor)
    {
        hudSettings_.showEditor = !hudSettings_.showEditor;
    }
    if (input.toggleAlmanac || actions.toggleAlmanac)
    {
        hudSettings_.showAlmanac = !hudSettings_.showAlmanac;
    }
    if (input.toggleHud)
    {
        showHud_ = !showHud_;
    }
}

/// The tours and the bookmarks.
void Application::applyTourInput(const InputFrame& input, const HudActions& actions)
{
    if (actions.startTour)
    {
        startTour(*actions.startTour);
    }
    if (actions.stopTour || (touring_ && input.move.forward != 0.0))
    {
        touring_.reset();  // taking the controls ends the tour
        tourCaption_.clear();
        status_ = "Tour stopped";
    }
    if (input.bookmark && static_cast<std::size_t>(*input.bookmark) < scenario_.bookmarks.size())
    {
        touring_.reset();
        applyBookmark(scenario_.bookmarks[static_cast<std::size_t>(*input.bookmark)]);
    }
}

/// The editor's and the gallery's buttons.
void Application::applyHabitatActions(const HudActions& actions)
{
    if (actions.regenerate)
    {
        buildDraft();
    }
    if (actions.save)
    {
        saveDraft();
    }
    if (actions.refreshGallery)
    {
        refreshScenarioList();
    }
    if (actions.load)
    {
        loadScenarioFile(*actions.load);
    }
    if (actions.editCopy)
    {
        editScenarioFile(*actions.editCopy);
    }
}

void Application::sitOrStand(Passenger& passenger)
{
    const Tram* car = carOf(trams_, passenger.place());
    if (car != nullptr && !passenger.sitOrStand(*car, look_, player_.settings))
    {
        status_ = "No seat within reach: walk up to one and press E";
    }
}

void Application::applyInput(const InputFrame& input, const HudActions& actions)
{
    if (photo_)
    {
        applyPhotoInput(input, actions, frameSeconds_);
        return;
    }
    if (input.togglePhoto)
    {
        enterPhotoMode();  // from anywhere, even in the middle of a crossing
        return;
    }
    const bool moving =
        input.move.forward != 0.0 || input.move.right != 0.0 || input.move.up != 0.0;
    if (journey_ && (moving || input.journey || input.bookmark || input.toggleLocomotion))
    {
        stopJourney();  // taking the controls ends it, right where it is
    }
    else if (input.journey)
    {
        startJourney(0.0);
    }
    if (journey_)
    {
        return;
    }
    followUp();
    look_.applyLook(-input.lookDelta.x * kLookSensitivity, -input.lookDelta.y * kLookSensitivity);

    applyMoveInput(input, actions);
    applyPanelInput(input, actions);
    applyTourInput(input, actions);
    if (input.reloadShaders)
    {
        const auto reloaded = renderer_.reloadShaders();
        status_             = reloaded ? std::string("Shaders reloaded")
                                       : "Shader reload failed:\n" + reloaded.error();
    }
    if (input.throwBall || actions.throwBall)
    {
        throwBall();
    }
    if (input.kick && aboard_)
    {
        sitOrStand(*aboard_);
    }
    else if (input.kick)
    {
        kick();
    }
    applyHabitatActions(actions);
    applySkyInput(input, actions);
}

void Application::applySkyInput(const InputFrame& input, const HudActions& actions)
{
    if (input.identify || actions.identify)
    {
        identify();
    }
    if (input.toggleZoom)
    {
        const bool zoomed           = hudSettings_.fieldOfViewDeg <= kBinocularsFovDeg + 0.5F;
        hudSettings_.fieldOfViewDeg = zoomed ? normalFovDeg_ : kBinocularsFovDeg;
    }
    if (input.togglePause)
    {
        hudSettings_.timePaused = !hudSettings_.timePaused;
        status_ =
            hudSettings_.timePaused ? "Time paused (the habitat keeps spinning)" : "Time running";
    }
    if (input.timeSteps != 0)
    {
        stepTimeScale(input.timeSteps);
    }
    if (actions.setTime)
    {
        setTime(*actions.setTime);
    }
    if (actions.lookAt)
    {
        lookAtBody(*actions.lookAt);
    }
    if (actions.lookAtPartner)
    {
        lookAtPartner();
    }
}

void Application::simulate(const MoveIntent& intent, double realSeconds)
{
    if (worldHeld())
    {
        return;
    }
    const int    steps = clock_.advance(realSeconds);
    const double dt    = clock_.stepSeconds();
    physics_->setPeople(peoplePoses_, player_.eyePosition());
    stepAboard(intent);
    // A passenger is inside a car, which is solid.
    physics_->setTrams(aboard_ ? std::span<const Tram>{} : trams_, player_.eyePosition());
    for (int step = 0; step < steps; ++step)
    {
        // In photo mode the camera has moved already (movePhotoCamera), and on a benchmark's route
        // it is held where the leg put it, lower than a body could stand.
        if (!photo_ && !route_ && !aboard_)
        {
            followUp();
            player_.step(intent, look_, *geometry_, dt);
        }
        spinPhase_ = std::fmod(spinPhase_ + (geometry_->omega() * dt), 2.0 * kPi);
        physics_->step(dt, player_.feetPosition());
    }
}

void Application::throwBall()
{
    const HabitatGeometry& geometry = *geometry_;
    const RotatingFrame    frame(geometry.omega());
    const Vec3d            eye = player_.eyePosition();
    const Vec3d            up  = HabitatGeometry::localUp(eye);
    const BodyState start{.position = eye + (look_.forward() * 0.4) - (up * 0.3),  // from the hand
                          .velocity = (look_.forward() * kThrowSpeed) + player_.velocity()};
    const auto      impact = predictImpact(frame, geometry, start, kMaxFlightTime);

    ThrownBall ball;
    if (impact)
    {
        const auto steps = static_cast<int>(impact->time / kPathStep);
        for (int i = 1; i <= steps; ++i)
        {
            ball.path.push_back(propagateFreeFlight(frame, start, i * kPathStep).position);
        }
        ball.path.push_back(impact->state.position);

        // The same throw on a planet with this gravity: a parabola over a flat plane.
        const double gravity = geometry.gravityAt(std::hypot(start.position.x, start.position.y));
        const double height  = geometry.ground(start.position).heightAboveGround;
        const double upSpeed = glm::dot(start.velocity, up);
        const double tGhost =
            (upSpeed + std::sqrt((upSpeed * upSpeed) + (2.0 * gravity * height))) / gravity;
        const auto ghostSteps = static_cast<int>(tGhost / kPathStep);
        for (int i = 1; i <= ghostSteps; ++i)
        {
            ball.ghostPath.push_back(
                propagateUniformGravity(start, up, gravity, i * kPathStep).position);
        }
        const Vec3d ghostImpact = propagateUniformGravity(start, up, gravity, tGhost).position;
        ball.ghostPath.push_back(ghostImpact);

        Vec3d horizontal = start.velocity - (glm::dot(start.velocity, up) * up);
        horizontal =
            glm::length(horizontal) > 1e-6 ? glm::normalize(horizontal) : look_.horizontalForward();
        const Vec3d left       = glm::cross(up, horizontal);
        const Vec3d difference = impact->state.position - ghostImpact;
        ball.report            = {.flightTime = impact->time,
                                  .range      = glm::distance(start.position, impact->state.position),
                                  .lateral    = glm::dot(difference, left),
                                  .along      = glm::dot(difference, horizontal)};
    }
    ball_ = std::move(ball);

    // The ball itself: a prop, flying (and bouncing, and rolling) in the physics world.
    const Quatd upright = floorOrientation(start.position);
    thrown_.push_back(
        physics_->addProp({.kind        = PropKind::BALL,
                           .position    = start.position - (upright * Vec3d(0.0, kBallRadius, 0.0)),
                           .orientation = upright,
                           .tint        = (static_cast<float>(thrown_.size() % 4) / 4.0F) + 0.1F},
                          start.velocity));
    while (thrown_.size() > kMaxThrownBalls)
    {
        physics_->removeProp(thrown_.front());
        thrown_.erase(thrown_.begin());
    }
    if (audio_)
    {
        audio_->play(audio::Sound::THROW);
    }
}

void Application::kick()
{
    const Vec3d eye     = player_.eyePosition();
    const Vec3d forward = look_.forward();
    const auto  hit     = physics_->raycast(eye, forward, kKickReach);
    if (!hit || !hit->prop)
    {
        status_ = "Nothing to kick: walk up to a ball, a crate or a chair and press E";
        return;
    }
    const PropKind kind = physics_->props()[*hit->prop].kind;
    // A kick is a quick push, a little upward: light things fly, heavy ones barely budge.
    const Vec3d  up        = HabitatGeometry::localUp(eye);
    const Vec3d  direction = glm::normalize(forward - (up * glm::dot(forward, up)) + (up * 0.35));
    const double impulse   = std::min(static_cast<double>(propInfo(kind).massKg) * 9.0, 45.0);
    physics_->push(*hit->prop, direction * impulse, hit->point);
    status_ = std::format("You kick the {}", propKindName(kind));
}

std::string Application::placeName() const
{
    if (!settlements_)
    {
        return {};
    }
    const Vec3d  eye   = player_.eyePosition();
    const double theta = HabitatGeometry::angleOf(eye);
    std::string  near;
    double       nearest = std::numeric_limits<double>::max();
    for (const Settlement& place : settlements_->places)
    {
        const Vec2d  at       = place.plane.toPlan(eye.z, theta);
        const double distance = glm::length(at);
        if (place.kind == SettlementKind::FARM)
        {
            if (distance < 60.0)
            {
                return "at a farmstead";
            }
            continue;
        }
        if (place.ground.sample(at).z > 0.3)
        {
            return std::format("in {}, {} buildings", place.name, place.buildingCount);
        }
        if (distance < place.radiusM + 800.0 && distance < nearest)
        {
            nearest = distance;
            near    = std::format("near {}, {:.1f} km away", place.name, distance / 1000.0);
        }
    }
    return near;
}

std::vector<Marker> Application::markers() const
{
    std::vector<Marker> result;
    if (!ball_)
    {
        return result;
    }
    for (const Vec3d& point : ball_->ghostPath)
    {
        result.push_back({.position    = point,
                          .halfExtents = Vec3f(0.03F),
                          .color       = Vec3f(0.6F),
                          .emission    = Vec3f(0.35F),
                          .shape       = MarkerShape::SPHERE});
    }
    for (const Vec3d& point : ball_->path)
    {
        result.push_back({.position    = point,
                          .halfExtents = Vec3f(0.035F),
                          .color       = Vec3f(0.2F, 0.5F, 1.0F),
                          .emission    = Vec3f(0.1F, 0.35F, 0.9F),
                          .shape       = MarkerShape::SPHERE});
    }
    return result;
}

PictureTaking* Application::pictureUnderWay()
{
    return photo_ && photo_->taking ? &*photo_->taking : nullptr;
}

/// Photo mode holds a long exposure and takes the picture larger than the window. Never both at
/// once: exposures laid over each other must each be the scene, not the brightest it has been.
void Application::planExposure(FrameOptions& options)
{
    options.trails = hudSettings_.photoMode && hudSettings_.trails && pictureUnderWay() == nullptr;
    options.trailsReset = hudSettings_.trailsReset;
    if (options.trails && photo_)
    {
        const ExposureView view{.position    = player_.eyePosition(),
                                .orientation = photo_->orientation,
                                .fovDeg      = hudSettings_.fieldOfViewDeg};
        options.trailsReset |= view != photo_->exposedFrom;
        photo_->exposedFrom = view;
    }
    // An exposure is held at the size it was started at, so an enlarged picture would throw it
    // away: while one is running, the picture comes out at the size of the window.
    options.captureScale =
        options.trails ? 1U : static_cast<std::uint32_t>(hudSettings_.captureScale);
    hudSettings_.trailsReset = false;
}

Application::FramePlan Application::planFrame(int frame, bool screenshotRequested, ImDrawData* ui)
{
    FramePlan     plan;
    FrameOptions& options    = plan.options;
    options.ui               = journey_ ? nullptr : ui;
    const int  sinceFirst    = frame + 1 - options_.captureFrames;
    const bool shutterIsOpen = pictureUnderWay() != nullptr;
    const bool captureNow = options_.capturePath && capturesTaken_ < options_.captureCount &&
                            sinceFirst >= capturesTaken_ * options_.captureEvery && !shutterIsOpen;
    if (captureNow)
    {
        options.screenshot =
            sequencePath(*options_.capturePath, capturesTaken_, options_.captureCount);
        options.screenshotIncludesUi = options_.captureUi;
    }
    else if (screenshotRequested && !shutterIsOpen)
    {
        options.screenshot = nextScreenshotPath();
    }
    // In photo mode a picture is several exposures of the scene, a frame each.
    if (options.screenshot && photo_ && !hudSettings_.trails && !options_.captureUi)
    {
        takePicture(*options.screenshot, captureNow);
        options.screenshot.reset();
    }
    planExposure(options);
    if (captureNow && options_.captureScale)
    {
        options.captureScale = static_cast<std::uint32_t>(*options_.captureScale);
    }
    plan.byCapture              = captureNow;
    PictureTaking* const taking = pictureUnderWay();
    if (taking != nullptr)
    {
        plan.byCapture       = captureNow || taking->byCapture;
        plan.exposures       = static_cast<int>(taking->offsets.size());
        options.stack        = &taking->stack;
        options.captureScale = static_cast<std::uint32_t>(taking->scale);
        if (taking->next + 1 == taking->offsets.size())
        {
            options.screenshot = taking->path;
        }
    }
    plan.pictureSize = windowSize();
    if (taking != nullptr || ((options_.capturePath || options_.benchmark) && options_.windowSize &&
                              !options_.captureUi))
    {
        options.sceneWidth  = plan.pictureSize.x;
        options.sceneHeight = plan.pictureSize.y;
    }
    return plan;
}

/// Works out where everything that moves is by now: props, birds, trains and people.
void Application::placeWhatMoves()
{
    propPoses_.clear();
    for (const PropState& prop : physics_->props())
    {
        if (!prop.removed)
        {
            propPoses_.push_back({.kind        = prop.kind,
                                  .position    = prop.position,
                                  .orientation = prop.orientation,
                                  .tint        = prop.tint});
        }
    }
    // The birds are worked out fresh each frame: flocks that wheel over fixed places in still air.
    BirdSettings flocks;
    flocks.driftM = flockDriftM_;
    birdPoses_    = birdsNear(*geometry_, player_.eyePosition(), animationSeconds_,
                              scenario_.habitat.terrain.seed, flocks);
    // The people, likewise: fewer of them out after dark and in the rain.
    trams_ = tramsAt(tramLines_, animationSeconds_);
    peoplePoses_.clear();
    if (settlements_ && terrain_)
    {
        CrowdSettings crowd;
        crowd.busy   = std::clamp(0.25 + (0.75 * daylightFactor(mirrorAngle())), 0.0, 1.0) *
                       (1.0 - (0.6 * weather_.rain));
        peoplePoses_ = peopleNear(*settlements_, *terrain_, player_.eyePosition(),
                                  animationSeconds_, scenario_.habitat.terrain.seed, crowd);
    }
}

std::optional<int> Application::render(int frame, bool screenshotRequested, ImDrawData* ui)
{
    const FramePlan plan = planFrame(frame, screenshotRequested, ui);

    gpu::LightingSettings lighting;
    lighting.haze                      = static_cast<double>(hudSettings_.haze);
    const std::vector<Marker>   shapes = markers();
    const std::vector<BodyDraw> bodies = bodyDraws(lighting);
    const HabitatSpec&          spec   = geometry_->spec();
    placeWhatMoves();

    gpu::HabitatUniforms habitat =
        gpu::makeHabitatUniforms(*geometry_, mirrorAngle(), lighting, weather_, cloudSettings_);
    if (!axisPointsAtSun(geometry_->kind()))
    {
        // The Sun lies off the axis, and circles the hull as the habitat turns.
        habitat.sun = Vec4f(Vec4d(glm::normalize(habitatFromSky_ * sky_.sunDirection),
                                  static_cast<double>(habitat.sun.w)));
    }
    const SceneView scene{
        .camera      = camera(),
        .world       = world_.get(),
        .landscape   = landscape_.get(),
        .cover       = groundCover_.get(),
        .trees       = trees_.get(),
        .settlements = gpuSettlements_.get(),
        .props       = gpuProps_.get(),
        .propPoses   = propPoses_,
        .birds       = gpuBirds_.get(),
        .birdPoses   = birdPoses_,
        .people      = gpuPeople_.get(),
        .peoplePoses = peoplePoses_,
        .transit     = gpuTransit_.get(),
        .trams       = trams_,
        .coverTuning = {.windMS = gustWindMS(weather_.windAlongMS)},
        .habitat     = habitat,
        .clouds      = gpu::makeCloudUniforms(
            weather_, cloudSettings_,
            showerAt(*geometry_, cloudSettings_, weather_, player_.eyePosition())),
        .sky =
            gpu::makeSkyUniforms(habitatFromSky_, static_cast<double>(hudSettings_.starBrightness),
                                 kMilkyWayScale * static_cast<double>(hudSettings_.milkyWay)),
        .planets  = gpu::makePlanetUniforms(sky_),
        .bodies   = bodies,
        .partner  = spec.partner.enabled ? std::optional<Mat4d>(partnerTransform(
                                               spec.partner.separationM, spinPhase_))
                                         : std::nullopt,
        .markers  = shapes,
        .exposure = static_cast<float>(static_cast<double>(hudSettings_.exposure) * autoExposure()),
        .eye      = eyeSettings(),
        .grade    = hudSettings_.grade,
        .animationSeconds = animationSeconds_,
        .gustDriftM       = gustDriftM_,
        .localHour        = astro::hourOfDay(simTime_, scenario_.sky.utcOffsetHours),
        .geometry         = geometry_.get(),
        .shadowLight      = gpu::shadowLight(*geometry_, mirrorAngle(), player_.eyePosition()),
        .eyeAboveGroundM  = geometry_->ground(player_.eyePosition()).heightAboveGround,
        .quality          = hudSettings_.lightQuality,
    };
    const FrameResult result = renderer_.renderFrame(scene, plan.options);
    if (result.presented)
    {
        chunksDrawn_    = result.chunksDrawn;
        trianglesDrawn_ = result.trianglesDrawn;
        pictureTaken();
    }
    else
    {
        SDL_Delay(16);  // minimized: don't spin
    }
    return result.screenshot ? pictureSaved(plan, *result.screenshot) : std::nullopt;
}

std::optional<int> Application::pictureSaved(
    const FramePlan& plan, const std::expected<std::filesystem::path, std::string>& picture)
{
    const bool saved = picture.has_value();
    status_          = saved ? std::format("Saved {}", utf8String(*picture)) : picture.error();
    if (saved)
    {
        log::info("{}", status_);
        // Every photograph can be gone back to; a plain --capture is only a picture.
        if (photo_ || !plan.byCapture)
        {
            writePostcard(*picture, plan.pictureSize, static_cast<int>(plan.options.captureScale),
                          plan.exposures);
        }
    }
    else
    {
        log::error("{}", status_);
        if (photo_)
        {
            photo_->taking.reset();
        }
    }
    if (plan.byCapture && (!saved || ++capturesTaken_ >= options_.captureCount))
    {
        return saved ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    return std::nullopt;
}

/// The guided crossing, ten seconds at a time: what it is like to be in motion, with everything
/// near and far changing.
std::optional<int> Application::stepCrossingBenchmark(Benchmark& benchmark, double realSeconds)
{
    constexpr double kPartSeconds = 10.0;

    const bool over = !journey_;
    const auto part = static_cast<std::size_t>(journeySeconds_ / kPartSeconds);
    if ((over || part != benchmark.view) && !benchmark.viewMs.empty())
    {
        printBenchmarkPart(
            std::format("from {:.0f} s", static_cast<double>(benchmark.view) * kPartSeconds),
            benchmark.viewMs);
    }
    benchmark.view = part;
    if (over)
    {
        std::println("  worst frame {:.2f} ms, {:.1f} s into it", benchmark.worstMs,
                     benchmark.worstAtS);
        printBenchmark(benchmark.frameMs, device_.info());
        return EXIT_SUCCESS;
    }
    benchmark.viewSeconds += realSeconds;
    if (benchmark.viewSeconds > kBenchmarkWarmup)
    {
        const double ms = realSeconds * 1000.0;
        benchmark.frameMs.push_back(ms);
        benchmark.viewMs.push_back(ms);
        if (ms > benchmark.worstMs)
        {
            benchmark.worstMs  = ms;
            benchmark.worstAtS = journeySeconds_;
        }
    }
    return std::nullopt;
}

void Application::startBenchmark()
{
    Benchmark& benchmark = benchmark_.emplace();
    for (const Bookmark& mark : scenario_.bookmarks)
    {
        benchmark.views.push_back(mark.name);
    }
    if (benchmark.views.empty())
    {
        benchmark.views.assign(kBenchmarkViews.begin(), kBenchmarkViews.end());
    }
    applyView(benchmark.views.front());
}

std::optional<int> Application::stepBenchmark(double realSeconds)
{
    if (!benchmark_)
    {
        return std::nullopt;
    }
    Benchmark& benchmark = *benchmark_;
    if (options_.journeyAtS)
    {
        return stepCrossingBenchmark(benchmark, realSeconds);
    }
    benchmark.viewSeconds += realSeconds;
    if (benchmark.viewSeconds > kBenchmarkWarmup)
    {
        benchmark.frameMs.push_back(realSeconds * 1000.0);
        benchmark.viewMs.push_back(realSeconds * 1000.0);
    }
    look_.applyLook(kBenchmarkPanRate * realSeconds, 0.0);
    if (benchmark.viewSeconds >= kBenchmarkViewSeconds)
    {
        benchmark.viewSeconds = 0.0;
        if (!benchmark.viewMs.empty())
        {
            printBenchmarkPart(benchmark.views.at(benchmark.view), benchmark.viewMs);
        }
        if (++benchmark.view >= benchmark.views.size())
        {
            printBenchmark(benchmark.frameMs, device_.info());
            return EXIT_SUCCESS;
        }
        applyView(benchmark.views.at(benchmark.view));
    }
    return std::nullopt;
}

/// What the pressed keys of --keys have come to.
void Application::reportWhereabouts() const
{
    const Vec3d& eye   = player_.eyePosition();
    const char*  train = "";
    if (aboard_)
    {
        train = aboard_->seated() ? ", in a seat" : ", aboard";
    }
    log::info("--keys: at ({:.1f}, {:.1f}, {:.1f}), {}{}{}; {}", eye.x, eye.y, eye.z,
              player_.locomotion() == Locomotion::WALK ? "on foot" : "flying", train,
              journey_ ? ", crossing" : "", status_);
}

int Application::run()
{
    std::uint64_t previous = SDL_GetTicksNS();
    for (int frame = 0;; ++frame)
    {
        const InputFrame input = input_.poll(imgui_, frameSeconds_);
        if (input.quit)
        {
            return EXIT_SUCCESS;
        }
        const std::uint64_t now         = SDL_GetTicksNS();
        const double        wallSeconds = static_cast<double>(now - previous) * 1e-9;
        previous                        = now;
        if (const auto exitCode = runFrame(frame, input, wallSeconds))
        {
            return *exitCode;
        }
    }
}

std::optional<int> Application::runFrame(int frame, const InputFrame& input, double wallSeconds)
{
    // Captures step a fixed 1/60 s per frame, so they show the same moment every time.
    double realSeconds = options_.capturePath ? kCaptureStepSeconds : wallSeconds;
    updateStats(realSeconds);
    frameSeconds_   = realSeconds;
    captionSeconds_ = std::max(captionSeconds_ - realSeconds, 0.0);
    viewRoll_       = std::copysign(
        std::max(std::abs(viewRoll_) - (rollBack(viewRoll_) * realSeconds), 0.0), viewRoll_);
    pollGeneration();
    pollSky();
    if (const auto exitCode = route_ ? stepRoute(*route_, wallSeconds) : stepBenchmark(realSeconds))
    {
        return exitCode;
    }
    if (route_)
    {
        // Not the time that has passed but the next step of the route, whatever this machine
        // makes of it. The world waits while a place warms up; the eye settles all the same.
        frameSeconds_ = route_->route->tickSeconds;
        realSeconds   = route_->now && route_->now->measured ? frameSeconds_ : 0.0;
    }

    // The HUD is built before the simulation step so its button clicks apply this frame.
    imgui_.beginFrame();
    const HudActions actions = drawUi();
    ImDrawData*      ui      = imgui_.endFrame();
    // The press that stops a picture half way must not begin the next one.
    const bool shutterWasOpen = pictureUnderWay() != nullptr;
    applyInput(input, actions);
    const MoveIntent move = benchmark_ || route_ ? MoveIntent{} : input.move;
    simulate(move, realSeconds);
    advanceClock(realSeconds);
    rideTrain(move, worldHeld() ? 0.0 : realSeconds);
    watchPlatform();
    if (input.played)
    {
        reportWhereabouts();
    }
    updateWeather(worldHeld() ? 0.0 : realSeconds);
    updateSky();
    updateSound(realSeconds);
    stepTour(realSeconds);
    stepJourney(realSeconds);

    const bool wanted = (input.screenshot || actions.screenshot) && !shutterWasOpen;
    return render(frame, wanted, ui);
}

}  // namespace StarshipSimulator
