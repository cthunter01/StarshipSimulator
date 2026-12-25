#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/render/DynamicBuffer.h"
#include "StarshipSimulator/render/GpuHandle.h"

namespace StarshipSimulator
{

/// The grass, reeds, flowers, stones and driftwood round the camera: their meshes, the tiles of
/// land picked for this frame, and the buffers that a compute shader fills with what stands on them
/// (CoverPass::place): the instances, a list of them for each mesh, and each list's draw arguments.
class GpuGroundCover
{
public:
    static constexpr std::uint32_t kDetails       = kCoverDetails;
    static constexpr std::uint32_t kMostVariants  = 6;
    static constexpr std::size_t   kInstanceBytes = 80;  // CoverInstance in cover_instance.glsl

    GpuGroundCover(SDL_GPUDevice* device, GroundCover cover);

    /// Picks the tiles for a camera (habitat frame) and camera-relative frustum and uploads them.
    /// Call in a copy pass, before CoverPass::place.
    void prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, const Frustum& frustum,
                 const CoverSettings& settings);

    [[nodiscard]] const GroundCover&          cover() const { return cover_; }
    [[nodiscard]] const CoverSettings&        settings() const { return settings_; }
    [[nodiscard]] std::span<const CoverBatch> batches() const { return selection_.batches; }
    [[nodiscard]] SDL_GPUBuffer*              tiles() const { return tiles_.get(); }
    [[nodiscard]] SDL_GPUBuffer*              arguments() const { return arguments_.get(); }
    [[nodiscard]] SDL_GPUBuffer*              instances() const { return instances_.get(); }
    [[nodiscard]] SDL_GPUBuffer*              lists() const { return lists_.get(); }

    /// Which of the draw arguments (SDL_GPUIndexedIndirectDrawCommand) are a mesh's, and which are
    /// for the shade of a kind's stones on the ground. Slot 0 only counts all the instances.
    [[nodiscard]] static std::uint32_t drawSlot(CoverKind kind, std::uint32_t variant,
                                                std::uint32_t detail);
    [[nodiscard]] static std::uint32_t contactSlot(CoverKind kind);
    /// Whether any of a mesh's kind might be there this frame.
    [[nodiscard]] bool mayDraw(CoverKind kind) const
    {
        return present_.at(static_cast<std::size_t>(kind));
    }

    /// Meshes of the plants (PlantVertex) and of the stones (Vertex). Blades of grass have no
    /// vertices of their own, only triangles.
    [[nodiscard]] SDL_GPUBuffer* plantVertices() const { return plantVertices_.get(); }
    [[nodiscard]] SDL_GPUBuffer* stoneVertices() const { return stoneVertices_.get(); }
    [[nodiscard]] SDL_GPUBuffer* indices() const { return indices_.get(); }

private:
    /// Makes room in the instances and lists for all that a level of detail may draw.
    void makeRoom(QualityLevel level);

    SDL_GPUDevice* device_ = nullptr;
    CoverRoom      room_;
    GroundCover    cover_;
    CoverSettings  settings_;
    CoverSelection selection_;
    /// Every draw, with no instances yet, and the same with room set aside in the lists.
    std::vector<SDL_GPUIndexedIndirectDrawCommand> emptyDraws_;
    std::vector<SDL_GPUIndexedIndirectDrawCommand> draws_;
    std::array<bool, kCoverKindCount>              present_{};
    GpuBuffer                                      plantVertices_;
    GpuBuffer                                      stoneVertices_;
    GpuBuffer                                      indices_;
    GpuBuffer                                      instances_;
    GpuBuffer                                      lists_;
    DynamicBuffer                                  tiles_;
    DynamicBuffer                                  arguments_;
};

}  // namespace StarshipSimulator
