#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <SDL3/SDL_gpu.h>
#include <glm/ext/vector_uint4.hpp>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/people.h"
#include "StarshipSimulator/core/procgen/person_figure.h"
#include "StarshipSimulator/render/DynamicBuffer.h"
#include "StarshipSimulator/render/GpuHandle.h"

namespace StarshipSimulator
{

/// One person as the GPU draws them (160 bytes); must match the instance inputs of
/// shaders/person.vert.
struct PersonInstance
{
    Vec4f      place{0.0F};    // their feet, relative to the camera; their height over the mesh's
    Vec4f      forward{0.0F};  // the way they face; how far up the hips are
    Vec4f      legL{0.0F};     // hip, knee, ankle, out to the side
    Vec4f      legR{0.0F};
    Vec4f      armL{0.0F};  // swing, out to the side, elbow, the forearm's twist
    Vec4f      armR{0.0F};
    Vec4f      hips{0.0F};   // across, roll, yaw; the head's nod
    Vec4f      back{0.0F};   // lean, to the side, twist; the head's yaw
    Vec4f      build{1.0F};  // stout, shoulders, hips, hem
    glm::uvec4 look{0U};     // shaders/include/people.glsl
};
static_assert(sizeof(PersonInstance) == 160);

/// The person mesh at each fineness, and the people near the camera uploaded fresh every frame.
class GpuPeople
{
public:
    /// Everybody drawn with one fineness of the mesh.
    struct Draw
    {
        std::uint32_t firstIndex    = 0;
        std::uint32_t indexCount    = 0;
        std::int32_t  vertexOffset  = 0;
        std::uint32_t firstInstance = 0;
        std::uint32_t instanceCount = 0;
    };

    explicit GpuPeople(SDL_GPUDevice* device);

    /// Uploads the people; call in a copy pass before the pass that draws them. `pixelsPerRadian`
    /// is how large things are in the picture, by which their fineness is chosen.
    void prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, std::span<const Person> people,
                 double pixelsPerRadian);

    [[nodiscard]] SDL_GPUBuffer*        vertices() const { return vertices_.get(); }
    [[nodiscard]] SDL_GPUBuffer*        indices() const { return indices_.get(); }
    [[nodiscard]] SDL_GPUBuffer*        instances() const { return instances_.get(); }
    [[nodiscard]] std::span<const Draw> draws() const { return draws_; }
    [[nodiscard]] std::uint32_t         count() const { return count_; }

private:
    GpuBuffer                        vertices_;
    GpuBuffer                        indices_;
    std::array<Draw, kPersonDetails> draws_{};
    DynamicBuffer                    instances_;
    std::uint32_t                    count_ = 0;
    std::vector<PersonInstance>      staging_;
};

}  // namespace StarshipSimulator
