#include "RiverScene.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "StarshipSimulator/core/app_options.h"
#include "StarshipSimulator/core/habitat/day_schedule.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/procgen/buildings.h"
#include "StarshipSimulator/core/procgen/hill_town.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/train_mesh.h"

namespace hardware_rays
{

using namespace StarshipSimulator;

namespace
{

constexpr Vec3d         kNorth(0.0, 0.0, 1.0);
constexpr double        kFineReachM = 130.0;  // the ground is meshed cell by cell this far round
constexpr std::uint32_t kCoarse     = 8;      // and beyond in squares this many cells across

// Bits of a car's tint: must match shaders/include/railway.glsl.
constexpr std::uint32_t kWhiteLamps = 4;
constexpr std::uint32_t kRedLamps   = 8;
constexpr std::uint32_t kDrivingCar = 16;

/// How a car stands on the rails, up hill and down with them (as GpuTransit has it).
Mat3d onRails(const Vec3d& position, const Vec3d& forward)
{
    const Vec3d side = glm::normalize(glm::cross(HabitatGeometry::localUp(position), forward));
    return {side, glm::cross(forward, side), forward};
}

}  // namespace

RiverScene::RiverScene(const Scenario& scenario, const SceneView& centre)
  : scenario_(scenario), geometry_(std::make_shared<const HabitatGeometry>(scenario.habitat))
{
    // The steps of Application's generateWorld, as far as they shape the ground and the railway.
    constexpr double kDrawnCellM = 3.07;
    const double     cell6k      = 2.0 * kPi * geometry_->radius() / 6144.0;
    grid_  = sampleTerrain(*geometry_, scenario.habitat.settlements.towns.empty()
                                           ? cell6k
                                           : std::min(cell6k, kDrawnCellM));
    lines_ = planTramLines(*geometry_, grid_);
    gradeForTrack(grid_, lines_);
    const Settlements settlements =
        planSettlements(*geometry_, grid_, [this](double z, double theta, double clearM) {
            return nearTrack(lines_, z, theta, clearM);
        });
    gradeForSettlements(grid_, settlements);
    addTramStops(lines_, settlements);

    const SurfaceSpot spot = geometry_->band(0).toSurface(Vec2d(centre.acrossM, centre.alongM));
    centre_                = geometry_->surfacePoint(spot.z, spot.theta);
    centreColumn_          = grid_.cellAt(spot.z, spot.theta).x;

    meshes_.push_back({.name = "ground nearby", .origin = centre_, .mesh = groundMesh(true)});
    meshes_.push_back({.name = "ground beyond", .origin = centre_, .mesh = groundMesh(false)});
    addRailway();
    addTowns(settlements);
    standing_ = static_cast<std::uint32_t>(meshes_.size());

    drivingCar_ = standing_;
    coach_      = standing_ + 1;
    bogie_      = standing_ + 2;
    meshes_.push_back({.name = "driving car", .mesh = buildDrivingCar()});
    meshes_.push_back({.name = "coach", .mesh = buildCoach()});
    meshes_.push_back({.name = "bogie", .mesh = buildBogie()});
}

CpuMesh RiverScene::groundMesh(bool fine) const
{
    const TerrainGridLayout& layout  = grid_.layout;
    const auto               columns = static_cast<std::int64_t>(layout.columns);
    const auto               rows    = static_cast<std::int64_t>(layout.cells);
    // The fine part is a band of columns right across the land, from whole coarse square to whole
    // coarse square, so that the two parts meet along straight lines.
    const auto reach =
        static_cast<std::int64_t>(std::ceil(kFineReachM / layout.cellArcM / kCoarse)) *
        std::int64_t{kCoarse};
    const auto middle =
        static_cast<std::int64_t>(std::floor(centreColumn_ / kCoarse)) * std::int64_t{kCoarse};
    const std::int64_t first = fine ? middle - reach : middle + reach;
    const std::int64_t last  = fine ? middle + reach : middle - reach + columns;
    const std::int64_t step  = fine ? 1 : std::int64_t{kCoarse};

    const auto wrapped = [&](std::int64_t c) {
        return static_cast<std::uint32_t>(((c % columns) + columns) % columns);
    };
    const auto heightAt = [&](std::int64_t c, std::int64_t r) {
        return grid_.height(wrapped(c),
                            static_cast<std::uint32_t>(std::clamp<std::int64_t>(r, 0, rows)));
    };
    const auto pointAt = [&](std::int64_t c, std::int64_t r, double height) {
        const Vec4f profile =
            grid_.profile[static_cast<std::size_t>(std::clamp<std::int64_t>(r, 0, rows))];
        const double theta  = layout.theta(static_cast<double>(c));
        const double radius = static_cast<double>(profile.y) - height;
        return Vec3d(radius * std::cos(theta), radius * std::sin(theta),
                     static_cast<double>(profile.x));
    };

    CpuMesh            mesh;
    const std::int64_t across = (rows / step) + 1;
    for (std::int64_t c = first; c <= last; c += step)
    {
        for (std::int64_t k = 0; k < across; ++k)
        {
            const std::int64_t r      = k * step;
            double             height = heightAt(c, r);
            if (fine && (c == first || c == last) && r % kCoarse != 0)
            {
                // Along the seam the coarse squares' edges are straight: follow them.
                const std::int64_t below = r - (r % kCoarse);
                height = std::lerp(heightAt(c, below), heightAt(c, below + kCoarse),
                                   static_cast<double>(r % kCoarse) / static_cast<double>(kCoarse));
            }
            const Vec3d  here   = pointAt(c, r, height);
            const Vec3d  round  = pointAt(c + step, r, heightAt(c + step, r)) -
                                  pointAt(c - step, r, heightAt(c - step, r));
            const Vec3d  along  = pointAt(c, r + step, heightAt(c, r + step)) -
                                  pointAt(c, r - step, heightAt(c, r - step));
            const Vec3d  square = glm::cross(round, along);
            const double area   = glm::length(square);
            Vec3d        normal = area > 1.0e-9 ? square / area : HabitatGeometry::localUp(here);
            normal *= glm::dot(normal, HabitatGeometry::localUp(here)) < 0.0 ? -1.0 : 1.0;
            mesh.vertices.push_back(
                {.position = Vec3f(here - centre_),
                 .normal   = Vec3f(normal),
                 .uv       = Vec2f(static_cast<float>(static_cast<double>(c) * layout.cellArcM),
                                   static_cast<float>(layout.arc(static_cast<double>(r)))),
                 .material = kGroundMaterial});
        }
    }
    const auto line = static_cast<std::uint32_t>(across);
    for (std::uint32_t c = 0; c + 1 < static_cast<std::uint32_t>(((last - first) / step) + 1); ++c)
    {
        for (std::uint32_t k = 0; k + 1 < line; ++k)
        {
            const std::uint32_t a = (c * line) + k;
            const std::uint32_t b = a + line;
            mesh.indices.insert(mesh.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    }
    return mesh;
}

void RiverScene::addRailway()
{
    CpuMesh all;
    for (const TrackChunk& chunk : buildTrackMeshes(lines_))
    {
        // Of each stretch, the level of detail seen from the middle; the wires, a few millimetres
        // thick, are the wire pass's business.
        const double distance = glm::distance(chunk.origin + chunk.centre, centre_);
        if (chunk.wires || distance < chunk.nearM || distance >= chunk.farM)
        {
            continue;
        }
        appendMesh(all, chunk.mesh, glm::translate(Mat4d(1.0), chunk.origin - centre_));
    }
    meshes_.push_back({.name = "railway and viaduct", .origin = centre_, .mesh = std::move(all)});
}

void RiverScene::addTowns(const Settlements& settlements)
{
    CpuMesh all;
    for (SettlementMesh& piece : buildSettlementMeshes(settlements))
    {
        const double distance = glm::distance(piece.origin + Vec3d(piece.lodCentre), centre_);
        if (distance < piece.nearM || distance >= piece.farM)
        {
            continue;
        }
        for (Vertex& vertex : piece.mesh.vertices)
        {
            vertex.material = kHouseMaterial;
        }
        appendMesh(all, piece.mesh, glm::translate(Mat4d(1.0), piece.origin - centre_));
    }
    if (!all.indices.empty())
    {
        meshes_.push_back({.name = "towns", .origin = centre_, .mesh = std::move(all)});
    }
}

std::vector<SceneInstance> RiverScene::instancesAt(double seconds) const
{
    std::vector<SceneInstance> instances;
    for (std::uint32_t mesh = 0; mesh < standing_; ++mesh)
    {
        instances.push_back({.mesh = mesh, .position = meshes_[mesh].origin});
    }
    for (const Tram& car : tramsAt(lines_, seconds))
    {
        const bool driving = car.kind == CarKind::DRIVING;
        if (!driving && car.kind != CarKind::COACH)
        {
            continue;  // a tramway's cars and a torus's lifts are not part of this
        }
        const std::uint32_t tint =
            (driving ? kDrivingCar | (car.last ? kRedLamps : kWhiteLamps) : 0U) |
            (((car.train * 16) + car.car + 1) << 8);
        instances.push_back({.mesh     = driving ? drivingCar_ : coach_,
                             .turn     = onRails(car.position, car.forward),
                             .position = car.position,
                             .tint     = tint});
        for (std::size_t b = 0; b < car.bogies.size(); ++b)
        {
            instances.push_back({.mesh     = bogie_,
                                 .turn     = onRails(car.bogies.at(b), car.bogiesForward.at(b)),
                                 .position = car.bogies.at(b),
                                 .tint     = tint});
        }
    }
    return instances;
}

Camera RiverScene::cameraAt(const SceneView& view) const
{
    const LandBand&   band = geometry_->band(0);
    const SurfaceSpot spot = band.toSurface(Vec2d(view.acrossM, view.alongM));
    // Over water, above its surface rather than its bed.
    const double ground = std::max(grid_.groundHeight(spot.z, spot.theta), kWaterLevelM);
    const double radius = geometry_->floorRadiusAt(spot.z) - ground - view.aboveM;

    Camera camera;
    camera.position = Vec3d(radius * std::cos(spot.theta), radius * std::sin(spot.theta), spot.z);
    LookRig    look(HabitatGeometry::localUp(camera.position), kNorth);
    const bool round = band.axis == BandAxis::AROUND;
    look.setAngles(degreesToRadians(view.headingDeg + (round ? 90.0 : 0.0)),
                   degreesToRadians(view.pitchDeg));
    camera.orientation        = look.orientation();
    camera.verticalFovRadians = degreesToRadians(view.fovDeg);
    return camera;
}

gpu::HabitatUniforms RiverScene::habitatUniforms(double localHour) const
{
    const Weather            weather = weatherNamed("fair").value_or(Weather{});
    const gpu::CloudSettings clouds{.baseM = scenario_.climate.cloudBaseM,
                                    .topM  = scenario_.climate.cloudTopM};
    return gpu::makeHabitatUniforms(
        *geometry_, degreesToRadians(scheduledMirrorAngleDeg(scenario_.day, localHour)),
        gpu::LightingSettings{}, weather, clouds);
}

double RiverScene::waterRadiusM() const
{
    return geometry_->radius() - kWaterLevelM;
}

}  // namespace hardware_rays
