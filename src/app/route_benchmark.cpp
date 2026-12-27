#include "route_benchmark.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <optional>
#include <print>
#include <string>

#include <SDL3/SDL_video.h>

#include "Application.h"
#include "StarshipSimulator/core/benchmark_route.h"
#include "StarshipSimulator/core/frame_times.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/render/LightQuality.h"
#include "gpu_memory.h"

// The benchmark's routes: the same frames on every run, and an honest account of what they took.
namespace StarshipSimulator
{

namespace
{

constexpr double kClockSeconds = 3600.0;  // when animationSeconds starts again
constexpr double kPacedShare   = 0.5;     // of frames on the display's beat: something holds them

void printTimes(const std::string& name, const FrameTimes& times, const std::string& where)
{
    std::println("  {:13} median {:6.2f} ms, p95 {:6.2f}, p99 {:6.2f}, worst {:6.2f}{}", name,
                 times.medianMs, times.p95Ms, times.p99Ms, times.worstMs, where);
}

int samplesOf(SDL_GPUSampleCount count)
{
    switch (count)
    {
        case SDL_GPU_SAMPLECOUNT_1:
            return 1;
        case SDL_GPU_SAMPLECOUNT_2:
            return 2;
        case SDL_GPU_SAMPLECOUNT_4:
            return 4;
        case SDL_GPU_SAMPLECOUNT_8:
            return 8;
    }
    return 1;
}

double refreshOf(SDL_Window* window)
{
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    return mode != nullptr ? static_cast<double>(mode->refresh_rate) : 0.0;
}

}  // namespace

void Application::startRoute(const BenchmarkRoute& route)
{
    route_.emplace();
    route_->route = &route;
    std::println("Benchmark route {} in {}: {}", route.name, scenario_.title, route.about);
}

/// Goes to where a leg begins.
void Application::arriveAtLeg(const RouteLeg& leg)
{
    RouteRun&       run    = *route_;
    RouteRun::Leg&  record = run.legs.emplace_back();
    const Bookmark* mark   = nullptr;
    for (const std::string& name : leg.bookmarks)
    {
        const auto found = std::ranges::find(scenario_.bookmarks, name, &Bookmark::name);
        if (found != scenario_.bookmarks.end())
        {
            mark = &*found;
            break;
        }
    }
    record.name = leg.name;
    if (mark != nullptr)
    {
        applyBookmark(*mark);
        record.where = std::format("  at \"{}\"", mark->name);
        if (mark->name != leg.bookmarks.front())
        {
            record.where += std::format(" (there is no \"{}\" here)", leg.bookmarks.front());
        }
    }
    else
    {
        placeAtStart();
        record.where = "  where the visit starts (it has no such bookmark)";
    }
    if (leg.atWater && terrain_)
    {
        const LandBand& band =
            geometry_->band(mark != nullptr ? mark->band.value_or(startValley()) : startValley());
        const Vec3d eye  = player_.eyePosition();
        const auto  edge = watersEdgeNear(
            *geometry_, *terrain_, band, band.toPlan(eye.z, HabitatGeometry::angleOf(eye)),
            [&](const SurfaceSpot& spot) {
                constexpr double kPierM = 12.0;  // room for a viaduct's footing, and round it
                return nearTrack(tramLines_, spot.z, spot.theta, kPierM) ||
                       (settlements_ && settlements_->keepsTreesOff(spot.z, spot.theta));
            });
        if (edge)
        {
            walkTo(edge->spot.z, edge->spot.theta, 0.0, 0.0);
            look_.face(glm::quatLookAt(edge->outward, player_.viewUp()));
            record.where += std::format(", {:.0f} m on at the water's edge", edge->awayM);
        }
        else
        {
            record.where += ", with no water near it";
        }
    }
    // Held in place, at the height asked for.
    const Vec3d stand = player_.eyePosition();
    run.yaw           = look_.yaw();
    run.pitch         = look_.pitch();
    const double rise = leg.aboveM ? *leg.aboveM - player_.settings.eyeHeight : 0.0;
    flyTo(stand + (HabitatGeometry::localUp(stand) * rise), radiansToDegrees(run.yaw),
          radiansToDegrees(run.pitch));
    run.pass.reset();
    if (leg.followTrain)
    {
        run.pass = nextTrainPast(tramLines_, player_.eyePosition(), leg.trainAtS);
        if (run.pass)
        {
            setVisitSeconds(std::fmod(run.pass->atS - leg.trainAtS, kClockSeconds));
            record.where +=
                std::format(", the train {:.0f} m away as it passes", run.pass->nearestM);
        }
        else
        {
            record.where += ", without a train";
        }
    }
}

/// Points the camera where the route looks at this moment.
void Application::aimAlongRoute(const RouteLeg& leg, const RouteMoment& moment)
{
    const RouteRun& run = *route_;
    const Vec3d     eye = player_.eyePosition();
    const Vec3d     up  = HabitatGeometry::localUp(eye);
    const auto      train =
        run.pass ? middleOfTrain(tramLines_, run.pass->line, run.pass->train, animationSeconds_)
                 : std::nullopt;
    if (train)
    {
        constexpr double kWindowsM = 1.9;  // over the rails
        const Vec3d      toward    = *train + (HabitatGeometry::localUp(*train) * kWindowsM) - eye;
        look_.face(glm::quatLookAt(glm::normalize(toward), up));
        return;
    }
    const double from = leg.pitchFromDeg ? degreesToRadians(*leg.pitchFromDeg) : run.pitch;
    const double to   = leg.pitchToDeg ? degreesToRadians(*leg.pitchToDeg) : from;
    look_.setAngles(run.yaw + degreesToRadians(moment.turnDeg), std::lerp(from, to, moment.tilt));
}

/// `wallSeconds` is how long the last frame took, by the clock on the wall.
std::optional<int> Application::stepRoute(double wallSeconds)
{
    RouteRun& run = *route_;
    if (run.now && run.now->measured)
    {
        run.frameMs.push_back(wallSeconds * 1000.0);
        run.legMs.push_back(wallSeconds * 1000.0);
    }
    if (run.now && run.now->legIsOver)
    {
        run.legs.back().times = summarizeFrameTimes(run.legMs);
        run.legMs.clear();
    }
    run.now = routeAt(*run.route, run.frame++);
    if (!run.now)
    {
        reportRoute();
        return EXIT_SUCCESS;
    }
    const RouteLeg& leg = run.route->legs.at(run.now->leg);
    if (run.now->first)
    {
        arriveAtLeg(leg);
    }
    aimAlongRoute(leg, *run.now);
    return std::nullopt;
}

void Application::reportRoute()
{
    const RouteRun&         run   = *route_;
    const GraphicsCardState card  = graphicsCardState(device_.info().deviceName);  // still warm
    const FrameTimes        whole = summarizeFrameTimes(run.frameMs);
    for (const RouteRun::Leg& leg : run.legs)
    {
        printTimes(leg.name, leg.times, leg.where);
    }
    printTimes("whole route", whole, std::format("  ({:.1f} a second)", 1000.0 / whole.averageMs));

    const GpuInfo&      gpu     = device_.info();
    const LightQuality& quality = hudSettings_.lightQuality;
    const glm::uvec2    size    = windowSize();
    const double        refresh = refreshOf(window_.get());
    std::println(
        "  frames        {} measured, the same ones on every run, {:.1f} ms of the world "
        "apart; {} more to warm up",
        whole.frames, run.route->tickSeconds * 1000.0,
        run.route->frames() - run.route->measuredFrames());
    std::println("  GPU           {} ({}, driver {}){}", gpu.deviceName, gpu.backend,
                 gpu.driverVersion, card.running.empty() ? "" : "; at the end " + card.running);
    std::println("  resolution    {} x {}, drawn at {:.0f} %, {} samples a pixel", size.x, size.y,
                 100.0 * static_cast<double>(quality.pictureShare),
                 samplesOf(renderer_.sceneFormats().samples));
    std::println("  quality       {} (shadow maps {} texels across, shade in corners {:.2f})",
                 qualityLevelKey(quality.level), quality.shadows.resolution,
                 quality.ambientOcclusion);

    const double paced = shareOnRefresh(run.frameMs, refresh);
    std::string  shown = gpu.presentMode == "vsync"
                             ? std::format("vsync: capped at the display's {:.0f} Hz", refresh)
                             : std::format("{}: not capped by the program", gpu.presentMode);
    if (gpu.presentMode != "vsync" && paced > kPacedShare)
    {
        shown += std::format(
            ", but {:.0f} % of the frames took whole refreshes of the {:.0f} Hz display, so the "
            "desktop is probably holding them back",
            100.0 * paced, refresh);
    }
    std::println("  presentation  {}", shown);

    std::string memory = "not measured: SDL_GPU cannot say, and nvidia-smi is not here";
    if (card.ownMb && card.usedMb && card.totalMb)
    {
        memory = std::format(
            "{:.0f} MB held by this program (nvidia-smi pmon); {:.0f} of {:.0f} "
            "MB in use on the card by everything",
            *card.ownMb, *card.usedMb, *card.totalMb);
    }
    else if (card.ownMb)
    {
        memory = std::format("{:.0f} MB held by this program (nvidia-smi pmon)", *card.ownMb);
    }
    else if (card.usedMb && card.totalMb)
    {
        memory = std::format(
            "{:.0f} of {:.0f} MB in use on the card by everything (nvidia-smi); "
            "this program's share is not known",
            *card.usedMb, *card.totalMb);
    }
    std::println("  memory        {}", memory);
}

}  // namespace StarshipSimulator
