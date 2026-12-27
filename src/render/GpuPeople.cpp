#include "StarshipSimulator/render/GpuPeople.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

#include <SDL3/SDL_gpu.h>
#include <glm/ext/vector_uint4.hpp>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/people.h"
#include "StarshipSimulator/core/procgen/person_figure.h"
#include "StarshipSimulator/render/upload.h"

namespace StarshipSimulator
{

namespace
{

constexpr std::uint32_t kMaxPeople = 1024;

// How tall in the picture somebody is who gets the finest mesh, and the next.
constexpr std::array<double, kPersonDetails - 1> kTallPixels{105.0, 34.0};

Vec4f packed(const LegPose& leg)
{
    return Vec4f(Vec4d(leg.hip, leg.knee, leg.ankle, leg.out));
}

Vec4f packed(const ArmPose& arm)
{
    return Vec4f(Vec4d(arm.swing, arm.out, arm.elbow, arm.twist));
}

/// A linear albedo in 24 bits, as square roots: the dark colours are the ones that need the steps.
std::uint32_t packed(const Vec3f& colour)
{
    const auto step = [](float c) {
        return static_cast<std::uint32_t>(
            std::lround(std::sqrt(std::clamp(c, 0.0F, 1.0F)) * 255.0F));
    };
    return step(colour.x) | (step(colour.y) << 8U) | (step(colour.z) << 16U);
}

PersonInstance instanceOf(const Person& person, const Vec3d& camera)
{
    const PersonLook look = lookOf(person);
    const PersonPose pose = poseOf(person, look);
    const auto       flag = [](bool set, unsigned at) { return set ? 1U << at : 0U; };
    return {
        .place   = Vec4f(Vec4d(person.position - camera, person.heightM / kPersonHeightM)),
        .forward = Vec4f(Vec4d(person.forward, pose.shift.y)),
        .legL    = packed(pose.legs[0]),
        .legR    = packed(pose.legs[1]),
        .armL    = packed(pose.arms[0]),
        .armR    = packed(pose.arms[1]),
        .hips    = Vec4f(Vec4d(pose.shift.x, pose.roll, pose.yaw, pose.headNod)),
        .back    = Vec4f(Vec4d(pose.lean, pose.side, pose.twist, pose.headYaw)),
        .build   = Vec4f(look.stout, look.shoulders, look.hips, look.hem),
        .look = glm::uvec4(look.pieces | (static_cast<std::uint32_t>(look.sleeves) << 22U) |
                               (static_cast<std::uint32_t>(person.doing) << 24U),
                           packed(look.top) | (static_cast<std::uint32_t>(person.skin) << 24U) |
                               (static_cast<std::uint32_t>(look.hair) << 27U),
                           packed(look.bottom) | (static_cast<std::uint32_t>(look.pattern) << 24U) |
                               flag(look.open, 28) | flag(look.beard, 29) | flag(look.woman, 30) |
                               flag(look.elder, 31),
                           packed(look.accent) | ((person.self & 0xFFU) << 24U)),
    };
}

}  // namespace

GpuPeople::GpuPeople(SDL_GPUDevice* device)
  : instances_(device, SDL_GPU_BUFFERUSAGE_VERTEX, kMaxPeople * sizeof(PersonInstance))
{
    CpuMesh all;
    for (std::size_t i = 0; i < draws_.size(); ++i)
    {
        const CpuMesh mesh = buildPersonMesh(static_cast<int>(i));
        draws_.at(i)       = {.firstIndex   = static_cast<std::uint32_t>(all.indices.size()),
                              .indexCount   = static_cast<std::uint32_t>(mesh.indices.size()),
                              .vertexOffset = static_cast<std::int32_t>(all.vertices.size())};
        all.vertices.insert(all.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
        all.indices.insert(all.indices.end(), mesh.indices.begin(), mesh.indices.end());
    }
    vertices_ = createBufferWithData(device, SDL_GPU_BUFFERUSAGE_VERTEX,
                                     std::as_bytes(std::span(all.vertices)));
    indices_  = createBufferWithData(device, SDL_GPU_BUFFERUSAGE_INDEX,
                                     std::as_bytes(std::span(all.indices)));
    staging_.reserve(kMaxPeople);
}

void GpuPeople::prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, std::span<const Person> people,
                        double pixelsPerRadian)
{
    const auto finenessOf = [&](const Person& person) {
        const double tall = person.heightM * pixelsPerRadian /
                            std::max(glm::distance(person.position, camera), 0.1);
        return static_cast<std::size_t>(
            std::ranges::count_if(kTallPixels, [tall](double least) { return tall < least; }));
    };
    staging_.clear();
    people = people.first(std::min<std::size_t>(people.size(), kMaxPeople));
    for (std::size_t i = 0; i < draws_.size(); ++i)
    {
        Draw& draw         = draws_.at(i);
        draw.firstInstance = static_cast<std::uint32_t>(staging_.size());
        for (const Person& person : people)
        {
            if (finenessOf(person) == i)
            {
                staging_.push_back(instanceOf(person, camera));
            }
        }
        draw.instanceCount = static_cast<std::uint32_t>(staging_.size()) - draw.firstInstance;
    }
    count_ = static_cast<std::uint32_t>(staging_.size());
    if (count_ > 0)
    {
        instances_.upload(copy, std::as_bytes(std::span(staging_)));
    }
}

}  // namespace StarshipSimulator
