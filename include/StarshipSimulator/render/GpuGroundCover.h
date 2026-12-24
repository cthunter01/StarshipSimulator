#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/render/DynamicBuffer.h"
#include "StarshipSimulator/render/GpuHandle.h"

namespace StarshipSimulator
{

/// The grass, reeds, flowers, stones and driftwood round the camera: their meshes, and the tiles of
/// land picked for this frame. What stands on a tile is worked out in the vertex shaders.
class GpuGroundCover
{
public:
    struct MeshRange
    {
        std::uint32_t firstIndex   = 0;
        std::uint32_t indexCount   = 0;
        std::int32_t  vertexOffset = 0;
    };

    GpuGroundCover(SDL_GPUDevice* device, GroundCover cover);

    /// Picks the tiles for a camera (habitat frame) and camera-relative frustum and uploads them.
    /// Call in a copy pass before the render pass that draws them.
    void prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, const Frustum& frustum,
                 const CoverSettings& settings);

    [[nodiscard]] const GroundCover&          cover() const { return cover_; }
    [[nodiscard]] const CoverSettings&        settings() const { return settings_; }
    [[nodiscard]] std::span<const CoverBatch> batches() const { return selection_.batches; }
    [[nodiscard]] SDL_GPUBuffer*              tiles() const { return tiles_.get(); }
    /// Meshes of the plants (PlantVertex) and of the stones (Vertex). Blades of grass have no
    /// vertices of their own, only triangles.
    [[nodiscard]] SDL_GPUBuffer*   plantVertices() const { return plantVertices_.get(); }
    [[nodiscard]] SDL_GPUBuffer*   stoneVertices() const { return stoneVertices_.get(); }
    [[nodiscard]] SDL_GPUBuffer*   indices() const { return indices_.get(); }
    [[nodiscard]] const MeshRange& mesh(CoverKind kind, std::uint32_t variant,
                                        std::uint32_t detail) const;

private:
    static constexpr std::uint32_t kDetails      = 3;
    static constexpr std::uint32_t kMostVariants = 6;

    GroundCover                                                                  cover_;
    CoverSettings                                                                settings_;
    CoverSelection                                                               selection_;
    std::array<std::array<MeshRange, kMostVariants * kDetails>, kCoverKindCount> meshes_{};
    GpuBuffer                                                                    plantVertices_;
    GpuBuffer                                                                    stoneVertices_;
    GpuBuffer                                                                    indices_;
    DynamicBuffer                                                                tiles_;
};

}  // namespace StarshipSimulator
