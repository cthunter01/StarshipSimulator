#include "StarshipSimulator/render/GpuTransit.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/train_mesh.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/render/upload.h"

namespace StarshipSimulator
{

namespace
{

constexpr std::uint32_t kMaxTransitInstances = 2048;
constexpr double        kShadowReachM        = 340.0;  // as far as the shadow map goes
constexpr double        kTramRangeM          = 2540.0;
constexpr double        kFarCarM             = 900.0;  // a train car is one box from here on
constexpr double        kBogiesM             = 700.0;

// Bits of a train car's tint; must match shaders/include/railway.glsl.
constexpr std::uint32_t kWhiteLamps = 4;
constexpr std::uint32_t kRedLamps   = 8;
constexpr std::uint32_t kDrivingCar = 16;

Vec4f packed(const Quatd& turn)
{
    return {static_cast<float>(turn.x), static_cast<float>(turn.y), static_cast<float>(turn.z),
            static_cast<float>(turn.w)};
}

/// The rotation that stands a train's car on the rails, up hill and down with them.
Quatd onRails(const Vec3d& position, const Vec3d& forward)
{
    const Vec3d side = glm::normalize(glm::cross(HabitatGeometry::localUp(position), forward));
    return glm::normalize(glm::quat_cast(Mat3d(side, glm::cross(forward, side), forward)));
}

/// The rotation that stands a mesh (y up, facing +z) on the floor facing a direction.
Vec4f facing(const Vec3d& position, const Vec3d& forward)
{
    const Vec3d up    = HabitatGeometry::localUp(position);
    const Vec3d ahead = glm::normalize(forward - (up * glm::dot(forward, up)));
    // Right-handed, or quat_cast would give a reflection and the mesh would turn inside out.
    const Vec3d side = glm::cross(up, ahead);
    const Mat3d frame(side, up, ahead);
    return packed(glm::normalize(glm::quat_cast(frame)));
}

}  // namespace

GpuTransit::GpuTransit(SDL_GPUDevice* device, const std::vector<TrackChunk>& track)
  : instances_(device, SDL_GPU_BUFFERUSAGE_VERTEX, kMaxTransitInstances * sizeof(TransitInstance))
{
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    const auto                 append = [&](const CpuMesh& mesh) {
        const Chunk range{.firstIndex   = static_cast<std::uint32_t>(indices.size()),
                          .indexCount   = static_cast<std::uint32_t>(mesh.indices.size()),
                          .vertexOffset = static_cast<std::int32_t>(vertices.size())};
        vertices.insert(vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
        indices.insert(indices.end(), mesh.indices.begin(), mesh.indices.end());
        return range;
    };
    chunks_.reserve(track.size());
    for (const TrackChunk& piece : track)
    {
        Chunk chunk  = append(piece.mesh);
        chunk.origin = piece.origin;
        chunk.centre = piece.origin + piece.centre;
        chunk.radius = piece.radius;
        chunk.nearM  = piece.nearM;
        chunk.farM   = piece.farM;
        chunk.wires  = piece.wires;
        chunks_.push_back(chunk);
    }
    tram_ = append(buildTramMesh());
    lift_ = append(buildLiftMesh());

    drivingCar_    = append(buildDrivingCar());
    coach_         = append(buildCoach());
    bogie_         = append(buildBogie());
    farCar_        = append(buildFarCar());
    insideDriving_ = append(buildCarInside(true));
    insideCoach_   = append(buildCarInside(false));
    if (!vertices.empty())
    {
        vertices_ = createBufferWithData(device, SDL_GPU_BUFFERUSAGE_VERTEX,
                                         std::as_bytes(std::span(vertices)));
        indices_  = createBufferWithData(device, SDL_GPU_BUFFERUSAGE_INDEX,
                                         std::as_bytes(std::span(indices)));
    }
    staging_.reserve(kMaxTransitInstances);
}

void GpuTransit::draw(std::vector<TransitDraw>& into, const Chunk& mesh, std::uint32_t first,
                      std::uint32_t count)
{
    into.push_back({.firstInstance = first,
                    .instanceCount = count,
                    .firstIndex    = mesh.firstIndex,
                    .indexCount    = mesh.indexCount,
                    .vertexOffset  = mesh.vertexOffset});
}

void GpuTransit::prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, const Frustum& frustum,
                         std::span<const Tram> trams, double range)
{
    staging_.clear();
    draws_.clear();
    shadowDraws_.clear();
    wireDraws_.clear();
    for (const Chunk& chunk : chunks_)
    {
        if (staging_.size() >= kMaxTransitInstances)
        {
            break;
        }
        const Vec3d  relative = chunk.centre - camera;
        const double distance = glm::length(relative);
        // A chunk that is the only one of its stretch is drawn as long as any of it is in range;
        // levels of detail take over from one another at their common middle.
        const bool alone = chunk.nearM <= 0.0;
        if (distance < chunk.nearM ||
            distance > std::min(range, chunk.farM) + (alone && !chunk.wires ? chunk.radius : 0.0))
        {
            continue;
        }
        const bool inView =
            frustum.intersects(relative - Vec3d(chunk.radius), relative + Vec3d(chunk.radius));
        const bool shades = !chunk.wires && distance < kShadowReachM + chunk.radius;
        if (!inView && !shades)
        {
            continue;
        }
        const auto first = static_cast<std::uint32_t>(staging_.size());
        if (inView)
        {
            draw(chunk.wires ? wireDraws_ : draws_, chunk, first);
        }
        if (shades)
        {
            draw(shadowDraws_, chunk, first);
        }
        staging_.push_back({.position = Vec3f(chunk.origin - camera),
                            .tint     = chunk.wires ? static_cast<std::uint32_t>(chunk.farM) : 0U});
    }

    // The trams, then a torus's lifts: one instanced draw of each car's mesh.
    for (const CarKind kind : {CarKind::TRAM, CarKind::LIFT})
    {
        const auto    first = static_cast<std::uint32_t>(staging_.size());
        std::uint32_t drawn = 0;
        for (const Tram& tram : trams)
        {
            if (tram.kind != kind || staging_.size() >= kMaxTransitInstances ||
                glm::distance(tram.position, camera) > std::min(range, kTramRangeM))
            {
                continue;
            }
            staging_.push_back({.position = Vec3f(tram.position - camera),
                                .tint     = static_cast<std::uint32_t>(tram.line % 4),
                                .rotation = facing(tram.position, tram.forward)});
            ++drawn;
        }
        if (drawn > 0)
        {
            draw(draws_, kind == CarKind::LIFT ? lift_ : tram_, first, drawn);
            draw(shadowDraws_, kind == CarKind::LIFT ? lift_ : tram_, first, drawn);
        }
    }
    for (const Tram& tram : trams)
    {
        if ((tram.kind == CarKind::DRIVING || tram.kind == CarKind::COACH) &&
            staging_.size() + 3 <= kMaxTransitInstances &&
            glm::distance(tram.position, camera) < range)
        {
            addTrainCar(tram, camera, frustum);
        }
    }
    if (!staging_.empty())
    {
        instances_.upload(copy, std::as_bytes(std::span(staging_)));
    }
}

void GpuTransit::addTrainCar(const Tram& car, const Vec3d& camera, const Frustum& frustum)
{
    constexpr double kReach   = 10.5;
    const Vec3d      relative = car.position - camera;
    const double     distance = glm::length(relative);
    const bool inView = frustum.intersects(relative - Vec3d(kReach), relative + Vec3d(kReach));
    const bool shades = distance < kShadowReachM + kReach;
    if (!inView && !shades)
    {
        return;
    }
    const Quatd         turn    = onRails(car.position, car.forward);
    const bool          driving = car.kind == CarKind::DRIVING;
    const std::uint32_t tint = (driving ? kDrivingCar | (car.last ? kRedLamps : kWhiteLamps) : 0U) |
                               (((car.train * 16) + car.car + 1) << 8);
    const auto          first = static_cast<std::uint32_t>(staging_.size());
    staging_.push_back({.position = Vec3f(relative), .tint = tint, .rotation = packed(turn)});
    const Chunk& body = distance > kFarCarM ? farCar_ : driving ? drivingCar_ : coach_;
    if (inView)
    {
        draw(draws_, body, first);
    }
    if (shades)
    {
        draw(shadowDraws_, body, first);
    }

    // From inside it one sees its walls and seats; its shell only shows from outside.
    const Vec3d eye = glm::inverse(turn) * -relative;
    if (std::abs(eye.x) < 0.5 * kCarWidthM && std::abs(eye.z) < 0.5 * kCarBodyLengthM &&
        eye.y > 0.8 && eye.y < 3.3)
    {
        draw(draws_, driving ? insideDriving_ : insideCoach_, first);
    }
    if (distance > kBogiesM)
    {
        return;
    }
    const auto bogies = static_cast<std::uint32_t>(staging_.size());
    for (std::size_t b = 0; b < 2; ++b)
    {
        staging_.push_back(
            {.position = Vec3f(car.bogies.at(b) - camera),
             .tint     = tint,
             .rotation = packed(onRails(car.bogies.at(b), car.bogiesForward.at(b)))});
    }
    if (inView)
    {
        draw(draws_, bogie_, bogies, 2);
    }
    if (shades)
    {
        draw(shadowDraws_, bogie_, bogies, 2);
    }
}

}  // namespace StarshipSimulator
