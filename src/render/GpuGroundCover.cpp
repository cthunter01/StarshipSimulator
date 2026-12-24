#include "StarshipSimulator/render/GpuGroundCover.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/cover_meshes.h"
#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/render/DynamicBuffer.h"
#include "StarshipSimulator/render/upload.h"

namespace StarshipSimulator
{

namespace
{

constexpr std::uint32_t kMostTiles = 32768;

CpuMesh coverMesh(CoverKind kind, std::uint32_t variant, std::uint32_t detail)
{
    switch (kind)
    {
        case CoverKind::GRASS:
            return {.vertices = {},
                    .indices  = makeTuftIndices(kBladesPerTuft, bladeSegments(detail))};
        case CoverKind::GRAVEL:
        case CoverKind::COBBLES:
        case CoverKind::BOULDERS:
            return makeStoneMesh(kind, variant, detail);
        case CoverKind::DRIFTWOOD:
            return makeDriftwoodMesh(variant, detail);
        default:
            return makePlantMesh(kind, variant, detail);
    }
}

}  // namespace

GpuGroundCover::GpuGroundCover(SDL_GPUDevice* device, GroundCover cover)
  : cover_(std::move(cover)),
    tiles_(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
           static_cast<std::uint32_t>(kMostTiles * sizeof(Vec4f)))
{
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    for (std::size_t k = 0; k < kCoverKindCount; ++k)
    {
        const auto kind = static_cast<CoverKind>(k);
        for (std::uint32_t variant = 0; variant < coverRecipe(kind).variants; ++variant)
        {
            for (std::uint32_t detail = 0; detail < kDetails; ++detail)
            {
                const CpuMesh mesh                              = coverMesh(kind, variant, detail);
                meshes_.at(k).at((variant * kDetails) + detail) = {
                    .firstIndex = static_cast<std::uint32_t>(indices.size()),
                    .indexCount = static_cast<std::uint32_t>(mesh.indices.size()),
                    .vertexOffset =
                        kind == CoverKind::GRASS ? 0 : static_cast<std::int32_t>(vertices.size())};
                vertices.insert(vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
                indices.insert(indices.end(), mesh.indices.begin(), mesh.indices.end());
            }
        }
    }
    vertices_ = createBufferWithData(device, SDL_GPU_BUFFERUSAGE_VERTEX,
                                     std::as_bytes(std::span(vertices)));
    indices_ =
        createBufferWithData(device, SDL_GPU_BUFFERUSAGE_INDEX, std::as_bytes(std::span(indices)));
}

void GpuGroundCover::prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, const Frustum& frustum,
                             const CoverSettings& settings)
{
    settings_ = settings;
    cover_.select(camera, frustum, settings, selection_);
    tiles_.upload(copy, std::as_bytes(std::span(selection_.tiles)));
    // More tiles than there is room for (it does not happen on the ground): draw what fits.
    std::erase_if(selection_.batches, [](const CoverBatch& batch) {
        return batch.firstTile + batch.tileCount > kMostTiles;
    });
}

const GpuGroundCover::MeshRange& GpuGroundCover::mesh(CoverKind kind, std::uint32_t variant,
                                                      std::uint32_t detail) const
{
    return meshes_.at(static_cast<std::size_t>(kind))
        .at((variant * kDetails) + std::min(detail, kDetails - 1));
}

}  // namespace StarshipSimulator
