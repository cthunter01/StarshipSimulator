// The hardware ray tracing test: a separate program, not part of the simulator, whose renderer uses
// no hardware rays anywhere. It takes the lake, the viaduct and the trains of a habitat out of the
// core library, draws them with a plain Vulkan rasteriser, and reflects them in the water twice:
// from the picture alone, as the simulator does, and with ray queries, which also find what stands
// outside the frame. See FINDINGS.md.
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Gpu.h"
#include "RayWorld.h"
#include "ReflectionTest.h"
#include "RiverScene.h"
#include "StarshipSimulator/core/parse_number.h"

namespace
{

using namespace hardware_rays;
using namespace StarshipSimulator;

struct Options
{
    std::filesystem::path scenario = "data/presets/kalpana_one.toml";
    std::filesystem::path shaders;
    std::filesystem::path out;
    SceneView             view{.alongM     = -4.0,
                               .acrossM    = -44.0,
                               .aboveM     = 1.7,
                               .headingDeg = 62.0,
                               .pitchDeg   = -16.0,
                               .fovDeg     = 22.0,
                               .visitS     = 8.0};
    VkExtent2D            size{1920, 1080};
    double                localHour  = 9.0;
    double                exposure   = 1.0;
    double                wind       = 0.00015;  // the waves' mean square slope
    int                   rays       = 1;        // mirrored, to a pixel
    int                   cars       = 0;        // to a train; 0: as the habitat's file has it
    int                   frames     = 300;      // timed, for each way of doing it
    int                   warmUp     = 120;
    bool                  validation = false;
    bool                  check      = false;
    bool                  measure    = false;
    bool                  stale      = false;
};

constexpr std::string_view kUsage = R"(usage: hardware_rays_test [options]
  --scenario FILE    a habitat with a drawn railway (data/presets/kalpana_one.toml)
  --view A,C,H,D,P,F along, across, eye height, heading, pitch, field of view (as in bookmarks)
  --visit S          seconds into the visit: where the trains are
  --size WxH         1920x1080
  --cars N           cars to a train, for coaches between the driving cars
  --rays N           mirrored rays to a pixel, 1 to 16, for on and off alike (1)
  --wind V           mean square slope of the waves
  --exposure E
  --out DIR          writes off.png, on.png and both.png there
  --check            checks the rays against the rasteriser, and against the processor
  --stale            leaves the trains behind in the acceleration structure: --check must fail
  --measure          times the parts of a frame, trains moving
  --frames N         timed frames for each (300, after 120 to warm up)
  --validation       with the Vulkan validation layer, synchronisation included
)";

std::vector<double> numbers(std::string_view text, char between)
{
    std::vector<double> found;
    while (!text.empty())
    {
        const std::size_t end = std::min(text.find(between), text.size());
        if (const auto value = parseDouble(text.substr(0, end)))
        {
            found.push_back(*value);
        }
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return found;
}

std::optional<Options> parse(std::span<char*> arguments)
{
    Options options;
    options.shaders = std::filesystem::path(arguments[0]).parent_path() / "shaders";
    for (std::size_t i = 1; i < arguments.size(); ++i)
    {
        const std::string_view name = arguments[i];
        if (bool* const flag = name == "--validation" ? &options.validation
                               : name == "--check"    ? &options.check
                               : name == "--measure"  ? &options.measure
                               : name == "--stale"    ? &options.stale
                                                      : nullptr)
        {
            *flag = true;
            continue;
        }
        if (++i >= arguments.size())
        {
            return std::nullopt;
        }
        const std::string_view    value = arguments[i];
        const std::vector<double> list  = numbers(value, name == "--size" ? 'x' : ',');
        if (name == "--scenario")
        {
            options.scenario = value;
        }
        else if (name == "--out")
        {
            options.out = value;
        }
        else if (name == "--view" && list.size() == 6)
        {
            options.view = {.alongM     = list[0],
                            .acrossM    = list[1],
                            .aboveM     = list[2],
                            .headingDeg = list[3],
                            .pitchDeg   = list[4],
                            .fovDeg     = list[5],
                            .visitS     = options.view.visitS};
        }
        else if (name == "--size" && list.size() == 2)
        {
            options.size = {static_cast<std::uint32_t>(list[0]),
                            static_cast<std::uint32_t>(list[1])};
        }
        else if (list.size() != 1)
        {
            return std::nullopt;
        }
        else if (name == "--visit")
        {
            options.view.visitS = list[0];
        }
        else if (name == "--cars")
        {
            options.cars = static_cast<int>(list[0]);
        }
        else if (name == "--rays")
        {
            options.rays = std::clamp(static_cast<int>(list[0]), 1, 16);
        }
        else if (name == "--wind")
        {
            options.wind = list[0];
        }
        else if (name == "--exposure")
        {
            options.exposure = list[0];
        }
        else if (name == "--frames")
        {
            options.frames = static_cast<int>(list[0]);
        }
        else
        {
            return std::nullopt;
        }
    }
    return options;
}

// ---- The processor's own answer
// ------------------------------------------------------------------

struct Triangle
{
    Vec3d         a{0.0};
    Vec3d         ab{0.0};
    Vec3d         ac{0.0};
    std::uint32_t instance = 0;
    std::uint32_t number   = 0;
};

/// Every triangle of the scene where it stands, made from the same floats the GPU was given.
std::vector<Triangle> allTriangles(const RiverScene& scene, double seconds)
{
    std::vector<Triangle>            all;
    const std::vector<SceneInstance> instances = scene.instancesAt(seconds);
    for (std::uint32_t i = 0; i < instances.size(); ++i)
    {
        const CpuMesh& mesh = scene.meshes()[instances[i].mesh].mesh;
        const Mat3d    turn{Mat3f(instances[i].turn)};
        const Vec3d    at{Vec3f(instances[i].position)};
        const auto     corner = [&](std::size_t index) {
            return (turn * Vec3d(mesh.vertices[mesh.indices[index]].position)) + at;
        };
        for (std::size_t t = 0; t < mesh.indices.size() / 3; ++t)
        {
            const Vec3d a = corner(3 * t);
            all.push_back({.a        = a,
                           .ab       = corner((3 * t) + 1) - a,
                           .ac       = corner((3 * t) + 2) - a,
                           .instance = i,
                           .number   = static_cast<std::uint32_t>(t)});
        }
    }
    return all;
}

struct Nearest
{
    double          distance = std::numeric_limits<double>::infinity();
    const Triangle* triangle = nullptr;
};

/// The first triangle along a ray (Moller and Trumbore), trying every one of them.
Nearest nearestAlong(const std::vector<Triangle>& triangles, const Vec3d& from, const Vec3d& way)
{
    Nearest nearest;
    for (const Triangle& triangle : triangles)
    {
        const Vec3d  p   = glm::cross(way, triangle.ac);
        const double det = glm::dot(triangle.ab, p);
        if (det == 0.0)
        {
            continue;
        }
        const Vec3d  s = from - triangle.a;
        const double u = glm::dot(s, p) / det;
        const Vec3d  q = glm::cross(s, triangle.ab);
        const double v = glm::dot(way, q) / det;
        const double t = glm::dot(triangle.ac, q) / det;
        if (u >= 0.0 && v >= 0.0 && u + v <= 1.0 && t >= 0.0 && t < nearest.distance)
        {
            nearest = {.distance = t, .triangle = &triangle};
        }
    }
    return nearest;
}

/// Checks the rays both ways; whether they passed.
bool checkRays(ReflectionTest& test, const RiverScene& scene, const FrameSettings& settings)
{
    const CheckResult result  = test.checkRays(settings);
    const auto        percent = [](std::size_t part, std::size_t whole) {
        return 100.0 * static_cast<double>(part) /
               static_cast<double>(std::max<std::size_t>(whole, 1));
    };
    std::println(
        "\nCheck 1, the same view twice: a ray query through each pixel against the "
        "rasteriser's distance");
    std::println("  {} pixels, {} agree within 1 cm or 0.1 % ({:.3f} %)", result.compared,
                 result.agree, percent(result.agree, result.compared));
    const std::uint32_t apart = result.compared - result.agree;
    std::println(
        "  {} differ, {} of them along an outline, where a neighbouring pixel has the "
        "ray's distance; {} hit in one and miss in the other",
        apart, result.edges, result.onlyOne);

    // Up to 3000 of the lake's rays, tried against every triangle there is.
    const std::vector<Triangle> triangles = allTriangles(scene, settings.seconds);
    const std::size_t           wanted    = std::min<std::size_t>(result.rays.size(), 3000);
    std::atomic<std::size_t>    next      = 0;
    std::atomic<int>         hits = 0, moving = 0, sameDistance = 0, sameTriangle = 0, missed = 0;
    std::vector<double>      errors(wanted, 0.0);
    std::vector<std::string> wrong(wanted);
    const std::vector<SceneInstance> instances = scene.instancesAt(settings.seconds);
    {
        std::vector<std::jthread> workers;
        for (unsigned w = 0; w < std::clamp(std::thread::hardware_concurrency() / 2, 1U, 8U); ++w)
        {
            workers.emplace_back([&] {
                for (std::size_t n = next++; n < wanted; n = next++)
                {
                    const RaySample& ray = result.rays[n * result.rays.size() / wanted];
                    const Nearest    own = nearestAlong(triangles, Vec3d(ray.from), Vec3d(ray.way));
                    const bool       found = ray.distance >= 0.0F;
                    if (!found || own.triangle == nullptr)
                    {
                        missed += found == (own.triangle != nullptr) ? 1 : 0;
                        continue;
                    }
                    ++hits;
                    const std::string& name = scene.meshes()[instances[ray.instance].mesh].name;
                    moving += name == "driving car" || name == "coach" || name == "bogie" ? 1 : 0;
                    errors[n]        = std::abs(static_cast<double>(ray.distance) - own.distance);
                    const bool close = errors[n] <= std::max(0.002, 2.0e-4 * own.distance);
                    sameDistance += close ? 1 : 0;
                    sameTriangle += own.triangle->instance == ray.instance &&
                                            own.triangle->number == ray.triangle
                                        ? 1
                                        : 0;
                    if (!close)
                    {
                        wrong[n] = std::format("  ray {}: GPU {:.4f} m, processor {:.4f} m", n,
                                               ray.distance, own.distance);
                    }
                }
            });
        }
    }
    std::ranges::sort(errors);
    std::println(
        "\nCheck 2, {} of the lake's mirrored rays against every one of {} triangles on "
        "the processor",
        wanted, triangles.size());
    std::println("  {} hit something in both ({} of them a train), {} miss in both", hits.load(),
                 moving.load(), missed.load());
    std::println(
        "  same distance: {} of {}; same triangle: {} (two that meet at an edge, or lie one on the "
        "other, are as good as each other)",
        sameDistance.load(), hits.load(), sameTriangle.load());
    std::println("  difference in distance: median {:.6f} m, largest {:.6f} m",
                 errors.empty() ? 0.0 : errors[errors.size() / 2],
                 errors.empty() ? 0.0 : errors.back());
    int shown = 0;
    for (const std::string& line : wrong)
    {
        if (!line.empty() && shown++ < 5)
        {
            std::println("{}", line);
        }
    }
    const auto answered = static_cast<std::size_t>(hits.load() + missed.load());
    return wanted > 0 && percent(answered, wanted) >= 99.8 &&
           percent(static_cast<std::size_t>(sameDistance.load()),
                   static_cast<std::size_t>(hits.load())) >= 99.8 &&
           percent(result.agree + result.edges, result.compared) >= 99.9;
}

// ---- Timing
// --------------------------------------------------------------------------------------

struct Spread
{
    double median = 0.0;
    double late   = 0.0;  // the 95th percentile
};

Spread spread(std::vector<double> values)
{
    std::ranges::sort(values);
    if (values.empty())
    {
        return {};
    }
    return {.median = values[values.size() / 2], .late = values[values.size() * 95 / 100]};
}

void print(std::string_view what, std::vector<double> values)
{
    const std::size_t count = values.size();
    const Spread      s     = spread(std::move(values));
    std::println("  {:<44} {:8.3f} {:8.3f}   ({} times)", what, s.median, s.late, count);
}

void measure(Gpu& gpu, const RayWorld& world, ReflectionTest& test, const Options& options)
{
    std::println("\nTimes on the GPU, ms                              median      95th");
    // The meshes' structures are built once in earnest; here again and again, to time it.
    std::vector<double>         builds;
    VkQueryPool                 pool = VK_NULL_HANDLE;
    const VkQueryPoolCreateInfo info{.sType      = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                     .queryType  = VK_QUERY_TYPE_TIMESTAMP,
                                     .queryCount = 2};
    check(vkCreateQueryPool(gpu.device(), &info, nullptr, &pool), "vkCreateQueryPool");
    for (int n = 0; n < 230; ++n)
    {
        vkResetQueryPool(gpu.device(), pool, 0, 2);
        gpu.run([&](VkCommandBuffer commands) {
            vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, 0);
            world.buildMeshes(commands);
            vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, 1);
        });
        std::array<std::uint64_t, 2> ticks{};
        check(vkGetQueryPoolResults(gpu.device(), pool, 0, 2, sizeof(ticks), ticks.data(),
                                    sizeof(ticks[0]),
                                    VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
              "vkGetQueryPoolResults");
        if (n >= 30)
        {
            builds.push_back(static_cast<double>(ticks[1] - ticks[0]) * gpu.nanosecondsPerTick() *
                             1.0e-6);
        }
    }
    vkDestroyQueryPool(gpu.device(), pool, nullptr);
    print(std::format("build all meshes ({} triangles), once", world.triangles()), builds);

    // The ways take turns, a frame each. One after the other they could not be compared: a laptop's
    // GPU changes its clock from one second to the next, by more than they differ. Each round is
    // of one moment, and the trains move from one to the next as at sixty frames a second.
    struct Way
    {
        Reflection reflection = Reflection::PICTURE;
        bool       afresh     = false;
    };
    constexpr std::array<Way, 4> kWays{{{Reflection::RAYS, false},
                                        {Reflection::RAYS, true},
                                        {Reflection::PICTURE, false},
                                        {Reflection::BOTH, false}}};
    const int                    turns = static_cast<int>(kWays.size());
    for (int n = 0; n < (options.warmUp + options.frames) * turns; ++n)
    {
        if (n == options.warmUp * turns)
        {
            static_cast<void>(test.takeTimes());
        }
        const Way& way = kWays.at(static_cast<std::size_t>(n % turns));
        test.submitFrame({.view       = options.view,
                          .seconds    = options.view.visitS + ((n / turns) / 60.0),
                          .reflection = way.reflection,
                          .afresh     = way.afresh});
    }
    std::array<std::vector<FrameTimes>, kWays.size()> times;
    for (std::size_t n = 0; const FrameTimes& frame : test.takeTimes())
    {
        times.at(n++ % kWays.size()).push_back(frame);
    }
    const auto column = [](const std::vector<FrameTimes>& all, double FrameTimes::* part) {
        std::vector<double> values;
        for (const FrameTimes& time : all)
        {
            values.push_back(time.*part);
        }
        return values;
    };
    const auto& [adjusted, rebuilt, marched, both] = times;
    print("top level for this frame, adjusted", column(adjusted, &FrameTimes::instances));
    print("top level for this frame, built afresh", column(rebuilt, &FrameTimes::instances));
    print("the lake, off: marching the picture", column(marched, &FrameTimes::reflection));
    print(std::format("the lake, on: rays, {} to a pixel", options.rays),
          column(adjusted, &FrameTimes::reflection));
    print("the lake, the picture first, then rays", column(both, &FrameTimes::reflection));
    print("shadow map and scene, rasterised", column(marched, &FrameTimes::drawing));
    print("whole frame, off", column(marched, &FrameTimes::whole));
    print("whole frame, on", column(adjusted, &FrameTimes::whole));
}

double secondsSince(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

int run(const Options& options)
{
    auto       start  = std::chrono::steady_clock::now();
    const auto loaded = loadScenario(options.scenario);
    if (!loaded)
    {
        std::println(stderr, "{}", loaded.error().describe());
        return 2;
    }
    Scenario scenario = *loaded;
    for (RailwaySpec& railway : scenario.habitat.railways)
    {
        railway.carsPerTrain = options.cars > 0 ? options.cars : railway.carsPerTrain;
    }
    const RiverScene scene(scenario, SceneView{.alongM = 26.0, .acrossM = 2.0});
    std::println("{}: made in {:.1f} s", scenario.title, secondsSince(start));
    for (const SceneMesh& mesh : scene.meshes())
    {
        std::println("  {:<20} {:>8} triangles", mesh.name, mesh.mesh.indices.size() / 3);
    }

    Gpu gpu(options.validation);
    std::println("{}{}", gpu.name(), options.validation ? ", with validation" : "");
    RayWorld world(gpu, scene);
    gpu.run([&](VkCommandBuffer commands) { world.buildMeshes(commands); });
    ReflectionTest test(gpu, scene, world, options.size, options.shaders, options.localHour,
                        static_cast<float>(options.exposure), static_cast<float>(options.wind),
                        static_cast<std::uint32_t>(options.rays));
    std::println(
        "Acceleration structures: {:.1f} MB for the meshes, {:.1f} kB for the {} "
        "instances; {:.0f} MB allocated in all",
        static_cast<double>(world.meshBytes()) / 1.0e6,
        static_cast<double>(world.topBytes()) / 1.0e3,
        scene.instancesAt(options.view.visitS).size(),
        static_cast<double>(gpu.allocatedBytes()) / 1.0e6);

    bool passed = true;
    if (!options.out.empty())
    {
        std::filesystem::create_directories(options.out);
        constexpr std::array<const char*, 3> kNames{"off.png", "on.png", "both.png"};
        for (const Reflection reflection : kReflections)
        {
            const auto path = options.out / kNames.at(static_cast<std::size_t>(reflection));
            test.savePicture(
                {.view = options.view, .seconds = options.view.visitS, .reflection = reflection},
                path);
            std::println("{}: {}", reflectionName(reflection), path.string());
        }
    }
    if (options.check)
    {
        // Not the first moment the structure was built for: a few seconds on, so that it is the
        // adjusted one, its trains moved, that is checked.
        FrameSettings settings{.view = options.view, .seconds = options.view.visitS - 3.0};
        for (int n = 0; n < 20; ++n)
        {
            test.submitFrame(settings);
            settings.seconds += 0.15;
        }
        settings.seconds = options.view.visitS;
        settings.stale   = options.stale;
        passed           = checkRays(test, scene, settings);
        std::println("  {}", passed ? "PASSED" : "FAILED");
    }
    if (options.measure)
    {
        static_cast<void>(test.takeTimes());
        measure(gpu, world, test, options);
    }
    if (options.validation)
    {
        std::println("The validation layer had {} complaints", gpu.complaints());
        passed = passed && gpu.complaints() == 0;
    }
    return passed ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv)
{
    try
    {
        const auto options = parse(std::span(argv, static_cast<std::size_t>(argc)));
        if (!options)
        {
            std::print("{}", kUsage);
            return 2;
        }
        return run(*options);
    }
    catch (const Unsupported& unsupported)
    {
        std::println(stderr, "This test cannot run here: {}", unsupported.why);
        return 3;
    }
    catch (const std::exception& problem)
    {
        std::println(stderr, "{}", problem.what());
        return 1;
    }
}
