#include "StarshipSimulator/render/GpuTransit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/track_details.h"
#include "StarshipSimulator/core/procgen/train_mesh.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/texture.h"
#include "StarshipSimulator/render/upload.h"

namespace StarshipSimulator
{

namespace
{

constexpr std::uint32_t kMaxTransitInstances = 6144;
constexpr std::uint32_t kMaxShades           = 9;     // the first of them only counts the others
constexpr double        kShadeReachM         = 90.0;  // from the camera
constexpr double kSleeperShadeM = 60.0;   // farther off their shadows are thinner than a pixel
constexpr double kShadowReachM  = 340.0;  // as far as the shadow map goes
constexpr double kTramRangeM    = 2540.0;
constexpr double kFarCarM       = 900.0;  // a train car is one box from here on
constexpr double kBogiesM       = 700.0;
constexpr double kInsideM       = 160.0;  // as far as one can see anything in at an open door

// Bits of a train car's tint; must match shaders/include/railway.glsl.
constexpr std::uint32_t kWhiteLamps = 4;
constexpr std::uint32_t kRedLamps   = 8;
constexpr std::uint32_t kDrivingCar = 16;
constexpr std::uint32_t kDoorAway   = 32;  // a leaf of a door, out of its doorway

/// The leaves of a car's doors that move together: the side they are on, and the way they slide.
constexpr std::array<std::pair<double, double>, 4> kDoorLeaves{
    {{1.0, -1.0}, {1.0, 1.0}, {-1.0, -1.0}, {-1.0, 1.0}}};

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

/// The stones repeat, and are mostly seen aslant.
GpuSampler createStoneSampler(SDL_GPUDevice* device)
{
    const SDL_GPUSamplerCreateInfo info{
        .min_filter        = SDL_GPU_FILTER_LINEAR,
        .mag_filter        = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode       = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u    = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_v    = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_w    = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .max_anisotropy    = 8.0F,
        .max_lod           = 16.0F,
        .enable_anisotropy = true,
    };
    GpuSampler sampler(device, SDL_CreateGPUSampler(device, &info));
    if (!sampler.valid())
    {
        throw std::runtime_error(std::format("Cannot create a sampler: {}", SDL_GetError()));
    }
    return sampler;
}

GpuTexture createStones(SDL_GPUDevice* device, bool drawn)
{
    static constexpr std::array<std::uint8_t, 4> kFlat{128, 128, 128, 128};
    if (!drawn)
    {
        return createSolidTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                  std::as_bytes(std::span(kFlat)));
    }
    const StoneRelief& relief = stoneRelief();
    return createTexture(device, {.width  = relief.size,
                                  .height = relief.size,
                                  .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                  .pixels = std::as_bytes(std::span(relief.pixels))});
}

/// A stretch of track turned end for end where it lies, which makes another scatter of its stones.
TransitInstance turnedAbout(const TransitInstance& bay)
{
    const Vec4f&    q    = bay.rotation;
    TransitInstance back = bay;
    // It reaches from its sleeper to the next one, so it is turned about its own middle.
    const Vec3f ahead(2.0F * ((q.x * q.z) + (q.w * q.y)), 2.0F * ((q.y * q.z) - (q.w * q.x)),
                      1.0F - (2.0F * ((q.x * q.x) + (q.y * q.y))));
    back.position += ahead * static_cast<float>(kSleeperStepM);
    back.rotation = {-q.z, q.w, q.x, -q.y};  // half a turn about its own y, then q
    return back;
}

/// Whether it is a car of a train, not a tram or a lift.
bool isOfTrain(const Tram& car)
{
    return car.kind == CarKind::DRIVING || car.kind == CarKind::COACH;
}

}  // namespace

GpuTransit::GpuTransit(SDL_GPUDevice* device, const std::vector<TrackChunk>& track)
  : stones_(createStones(
        device, std::ranges::any_of(
                    track, [](const TrackChunk& piece) { return !piece.sleepers.empty(); }))),
    stoneSampler_(createStoneSampler(device)),
    instances_(device, SDL_GPU_BUFFERUSAGE_VERTEX, kMaxTransitInstances * sizeof(TransitInstance)),
    shades_(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, kMaxShades * sizeof(TransitShade))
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
        Chunk chunk    = append(piece.mesh);
        chunk.origin   = piece.origin;
        chunk.centre   = piece.origin + piece.centre;
        chunk.radius   = piece.radius;
        chunk.nearM    = piece.nearM;
        chunk.farM     = piece.farM;
        chunk.wires    = piece.wires;
        chunk.scatter  = piece.scatter;
        chunk.repeats  = piece.repeats;
        chunk.sleepers = piece.sleepers;
        chunks_.push_back(std::move(chunk));
    }
    tram_ = append(buildTramMesh());
    lift_ = append(buildLiftMesh());

    drivingCar_    = append(buildDrivingCar());
    coach_         = append(buildCoach());
    bogie_         = append(buildBogie(true));
    farBogie_      = append(buildBogie(false));
    farCar_        = append(buildFarCar());
    insideDriving_ = append(buildCarInside(true));
    insideCoach_   = append(buildCarInside(false));
    for (const bool driving : {false, true})
    {
        const std::size_t kind = driving ? 1 : 0;
        doorsShut_.at(kind)    = append(buildDoors(driving));
        for (std::size_t leaf = 0; leaf < kDoorLeaves.size(); ++leaf)
        {
            const auto& [side, way]       = kDoorLeaves.at(leaf);
            doorLeaves_.at(kind).at(leaf) = append(buildDoorLeaves(driving, side, way));
        }
    }
    sleeper_    = append(buildSleeper(true));
    farSleeper_ = append(buildSleeper(false));
    fastenings_ = append(buildFastenings());
    railJoint_  = append(buildRailJoint());
    for (int variant = 0; variant < kStoneVariants; ++variant)
    {
        cribStones_.push_back(append(buildCribStones(variant)));
        shoulderStones_.push_back(append(buildShoulderStones(variant)));
    }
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
                         std::span<const Tram> trams, double range, QualityLevel quality)
{
    reach_ = trackReach(quality);
    staging_.clear();
    draws_.clear();
    shadowDraws_.clear();
    wireDraws_.clear();
    addTrack(camera, frustum, range);
    addSleepers(camera, frustum, range);
    // The trams, then a torus's lifts, then the trains.
    addCars(CarKind::TRAM, tram_, trams, camera, range);
    addCars(CarKind::LIFT, lift_, trams, camera, range);
    for (const Tram& tram : trams)
    {
        if (isOfTrain(tram) && staging_.size() + 7 <= kMaxTransitInstances &&
            glm::distance(tram.position, camera) < range)
        {
            addTrainCar(tram, camera, frustum);
        }
    }
    if (!staging_.empty())
    {
        instances_.upload(copy, std::as_bytes(std::span(staging_)));
    }
    nearCars_.assign(1, TransitShade{});
    for (const Tram& tram : trams)
    {
        if (isOfTrain(tram) && nearCars_.size() < kMaxShades &&
            glm::distance(tram.position, camera) < kShadeReachM)
        {
            nearCars_.push_back({.position    = Vec3f(tram.position - camera),
                                 .forward     = Vec3f(glm::normalize(tram.forward)),
                                 .halfLengthM = static_cast<float>(0.5 * kCarBodyLengthM)});
        }
    }
    nearCars_.front().count = static_cast<float>(nearCars_.size() - 1);
    shades_.upload(copy, std::as_bytes(std::span(nearCars_)));
}

void GpuTransit::addTrack(const Vec3d& camera, const Frustum& frustum, double range)
{
    for (const Chunk& chunk : chunks_)
    {
        if (staging_.size() >= kMaxTransitInstances)
        {
            break;
        }
        const Vec3d  relative = chunk.centre - camera;
        const double distance = glm::length(relative);
        if (!trackShows(chunk.nearM, chunk.farM, chunk.radius, chunk.wires, distance, range))
        {
            continue;
        }
        const bool inView =
            frustum.intersects(relative - Vec3d(chunk.radius), relative + Vec3d(chunk.radius));
        const bool shades =
            !chunk.wires && !chunk.scatter && distance < kShadowReachM + chunk.radius;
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
        staging_.push_back(
            {.position = Vec3f(chunk.origin - camera),
             .tint     = chunk.wires ? static_cast<std::uint32_t>(chunk.farM) : chunk.repeats});
    }
}

void GpuTransit::addCars(CarKind kind, const Chunk& mesh, std::span<const Tram> trams,
                         const Vec3d& camera, double range)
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
        draw(draws_, mesh, first, drawn);
        draw(shadowDraws_, mesh, first, drawn);
    }
}

void GpuTransit::findNearSleepers(const Vec3d& camera, const Frustum& frustum, double range)
{
    constexpr double kReach = 2.6;  // of one sleeper's worth of track, stones and all
    nearSleepers_.clear();
    for (const Chunk& chunk : chunks_)
    {
        if (chunk.sleepers.empty() ||
            !trackShows(chunk.nearM, chunk.farM, chunk.radius, chunk.wires,
                        glm::distance(chunk.centre, camera), range))
        {
            continue;
        }
        const Vec3d origin = chunk.origin - camera;
        for (const TrackSpot& spot : chunk.sleepers)
        {
            const Vec3d  relative = origin + Vec3d(spot.position);
            const double distance = glm::length(relative);
            const bool   inView =
                frustum.intersects(relative - Vec3d(kReach), relative + Vec3d(kReach));
            if (inView || distance < kSleeperShadeM)
            {
                nearSleepers_.push_back({.instance = {.position = Vec3f(relative),
                                                      .tint     = spot.number << 8U,
                                                      .rotation = spot.rotation},
                                         .distance = distance,
                                         .lies     = spot.lies,
                                         .inView   = inView});
            }
        }
    }
}

void GpuTransit::addSleepers(const Vec3d& camera, const Frustum& frustum, double range)
{
    // Every sleeper near the camera, sorted by what is drawn of it: whatever is on the list of a
    // mesh follows the last of the one before it, so each mesh takes one draw.
    findNearSleepers(camera, frustum, range);
    // `shownTo`: how far off the last of them is seen (m), for those that sink before they go.
    const auto list = [&](std::vector<TransitDraw>& into, const Chunk& mesh, bool turned,
                          double shownTo, const auto& wanted) {
        const auto first = static_cast<std::uint32_t>(staging_.size());
        for (const NearSleeper& one : nearSleepers_)
        {
            if (staging_.size() < kMaxTransitInstances && wanted(one))
            {
                const bool about = turned && ((one.instance.tint >> 8U) & 1U) != 0U;
                staging_.push_back(about ? turnedAbout(one.instance) : one.instance);
                staging_.back().tint |= static_cast<std::uint32_t>(shownTo);
            }
        }
        const auto count = static_cast<std::uint32_t>(staging_.size()) - first;
        if (count > 0)
        {
            draw(into, mesh, first, count);
        }
    };
    list(draws_, sleeper_, false, 0.0,
         [&](const NearSleeper& one) { return one.inView && one.distance < reach_.sleeperShapeM; });
    list(draws_, farSleeper_, false, 0.0, [&](const NearSleeper& one) {
        return one.inView && one.distance >= reach_.sleeperShapeM;
    });
    list(draws_, fastenings_, false, reach_.fasteningsM,
         [&](const NearSleeper& one) { return one.inView && one.distance < reach_.fasteningsM; });
    list(draws_, railJoint_, false, reach_.fasteningsM, [&](const NearSleeper& one) {
        return one.inView && one.distance < reach_.fasteningsM &&
               (one.lies & TrackSpot::kJoint) != 0U;
    });
    for (std::uint32_t variant = 0; variant < cribStones_.size(); ++variant)
    {
        const auto mine = [&](const NearSleeper& one, std::uint32_t what) {
            return one.inView && one.distance < reach_.looseStonesM && (one.lies & what) != 0U &&
                   (one.instance.tint >> 9U) % cribStones_.size() == variant;
        };
        list(draws_, cribStones_[variant], true, reach_.looseStonesM,
             [&](const NearSleeper& one) { return mine(one, TrackSpot::kStones); });
        list(draws_, shoulderStones_[variant], true, reach_.looseStonesM,
             [&](const NearSleeper& one) { return mine(one, TrackSpot::kShoulders); });
    }
    list(shadowDraws_, farSleeper_, false, 0.0,
         [](const NearSleeper& one) { return one.distance < kSleeperShadeM; });
}

void GpuTransit::addDoors(const Tram& car, const TransitInstance& body, std::uint32_t first,
                          bool inView, bool shades)
{
    const std::size_t kind = car.kind == CarKind::DRIVING ? 1 : 0;
    const auto        both = [&](const Chunk& mesh, std::uint32_t instance) {
        if (inView)
        {
            draw(draws_, mesh, instance);
        }
        if (shades)
        {
            draw(shadowDraws_, mesh, instance);
        }
    };
    if (car.doorsOpen <= 0.0)
    {
        both(doorsShut_.at(kind), first);
        return;
    }
    const Quatd     turn  = onRails(car.position, car.forward);
    const DoorSlide slide = doorSlide(car.doorsOpen);
    for (std::size_t leaf = 0; leaf < kDoorLeaves.size(); ++leaf)
    {
        const auto& [side, way] = kDoorLeaves.at(leaf);
        const auto instance     = static_cast<std::uint32_t>(staging_.size());
        staging_.push_back(body);
        if (side * car.doorSide > 0.0)
        {
            staging_.back().position +=
                Vec3f(turn * Vec3d(side * slide.outM, 0.0, way * slide.alongM));
            staging_.back().tint |= kDoorAway;
        }
        both(doorLeaves_.at(kind).at(leaf), instance);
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
                               (static_cast<std::uint32_t>((car.train * 16) + car.car + 1) << 8U);
    const auto          first = static_cast<std::uint32_t>(staging_.size());
    staging_.push_back({.position = Vec3f(relative), .tint = tint, .rotation = packed(turn)});
    const Chunk& nearBody = driving ? drivingCar_ : coach_;
    const Chunk& body     = distance > kFarCarM ? farCar_ : nearBody;
    if (inView)
    {
        draw(draws_, body, first);
    }
    if (shades)
    {
        draw(shadowDraws_, body, first);
    }
    if (distance <= kFarCarM)
    {
        addDoors(car, TransitInstance(staging_[first]), first, inView, shades);
    }

    // From inside it one sees its walls and seats, and so one does through an open door; its shell
    // only shows from outside.
    const Vec3d eye    = glm::inverse(turn) * -relative;
    const bool  within = std::abs(eye.x) < 0.5 * kCarWidthM &&
                         std::abs(eye.z) < 0.5 * kCarBodyLengthM && eye.y > 0.8 && eye.y < 3.3;
    if (within || (inView && car.doorsOpen > 0.0 && distance < kInsideM))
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
        draw(draws_, distance < reach_.trueBogiesM ? bogie_ : farBogie_, bogies, 2);
    }
    if (shades)
    {
        draw(shadowDraws_, farBogie_, bogies, 2);
    }
}

}  // namespace StarshipSimulator
