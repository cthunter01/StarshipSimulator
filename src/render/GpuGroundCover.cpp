#include "StarshipSimulator/render/GpuGroundCover.h"

#include <array>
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
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/cover_meshes.h"
#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/render/DynamicBuffer.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/upload.h"

namespace StarshipSimulator
{

namespace
{

constexpr std::uint32_t kMostTiles = 32768;
constexpr std::uint32_t kKindDraws = GpuGroundCover::kMostVariants * GpuGroundCover::kDetails;
constexpr std::uint32_t kDraws     = 1 + (kCoverKindCount * (kKindDraws + 1));

GpuBuffer createWritable(SDL_GPUDevice* device, std::uint32_t bytes)
{
    const SDL_GPUBufferCreateInfo info{.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE |
                                                SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
                                       .size  = bytes,
                                       .props = 0};
    GpuBuffer                     buffer(device, SDL_CreateGPUBuffer(device, &info));
    if (!buffer.valid())
    {
        throw std::runtime_error(
            std::format("Cannot create a buffer of {} bytes: {}", bytes, SDL_GetError()));
    }
    return buffer;
}

}  // namespace

std::uint32_t GpuGroundCover::drawSlot(CoverKind kind, std::uint32_t variant, std::uint32_t detail)
{
    return 1 + (static_cast<std::uint32_t>(kind) * kKindDraws) + (variant * kDetails) + detail;
}

std::uint32_t GpuGroundCover::contactSlot(CoverKind kind)
{
    return 1 + (static_cast<std::uint32_t>(kCoverKindCount) * kKindDraws) +
           static_cast<std::uint32_t>(kind);
}

GpuGroundCover::GpuGroundCover(SDL_GPUDevice* device, GroundCover cover)
  : device_(device),
    cover_(std::move(cover)),
    emptyDraws_(kDraws),
    tiles_(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,
           static_cast<std::uint32_t>(kMostTiles * sizeof(Vec4f))),
    arguments_(device, SDL_GPU_BUFFERUSAGE_INDIRECT | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,
               static_cast<std::uint32_t>(kDraws * sizeof(SDL_GPUIndexedIndirectDrawCommand)))
{
    makeRoom(QualityLevel::STANDARD);
    std::vector<PlantVertex>   plants;
    std::vector<Vertex>        stones;
    std::vector<std::uint32_t> indices;
    const auto                 append = [&](auto& all, const auto& mesh) {
        const auto base = static_cast<std::int32_t>(all.size());
        all.insert(all.end(), mesh.vertices.begin(), mesh.vertices.end());
        indices.insert(indices.end(), mesh.indices.begin(), mesh.indices.end());
        return base;
    };
    for (std::size_t k = 0; k < kCoverKindCount; ++k)
    {
        const auto kind = static_cast<CoverKind>(k);
        for (std::uint32_t variant = 0; variant < coverRecipe(kind).variants; ++variant)
        {
            for (std::uint32_t detail = 0; detail < kDetails; ++detail)
            {
                SDL_GPUIndexedIndirectDrawCommand& draw =
                    emptyDraws_.at(drawSlot(kind, variant, detail));
                draw.first_index = static_cast<std::uint32_t>(indices.size());
                if (kind == CoverKind::GRASS)
                {
                    const auto tuft = makeTuftIndices(kBladesPerTuft, bladeSegments(detail));
                    indices.insert(indices.end(), tuft.begin(), tuft.end());
                }
                else if (kind == CoverKind::DRIFTWOOD)
                {
                    draw.vertex_offset = append(stones, makeDriftwoodMesh(variant, detail));
                }
                else if (isStone(kind))
                {
                    draw.vertex_offset = append(stones, makeStoneMesh(kind, variant, detail));
                }
                else
                {
                    draw.vertex_offset = append(plants, makePlantMesh(kind, variant, detail));
                }
                draw.num_indices = static_cast<std::uint32_t>(indices.size()) - draw.first_index;
            }
        }
        // A stone's shade is one square on the ground.
        SDL_GPUIndexedIndirectDrawCommand& contact = emptyDraws_.at(contactSlot(kind));
        contact.first_index                        = static_cast<std::uint32_t>(indices.size());
        contact.num_indices                        = 6;
    }
    // All the squares are the same six corners, at the end.
    const auto square = static_cast<std::uint32_t>(indices.size());
    indices.insert(indices.end(), {0, 1, 2, 2, 1, 3});
    for (std::size_t k = 0; k < kCoverKindCount; ++k)
    {
        emptyDraws_.at(contactSlot(static_cast<CoverKind>(k))).first_index = square;
    }
    plantVertices_ =
        createBufferWithData(device, SDL_GPU_BUFFERUSAGE_VERTEX, std::as_bytes(std::span(plants)));
    stoneVertices_ =
        createBufferWithData(device, SDL_GPU_BUFFERUSAGE_VERTEX, std::as_bytes(std::span(stones)));
    indices_ =
        createBufferWithData(device, SDL_GPU_BUFFERUSAGE_INDEX, std::as_bytes(std::span(indices)));
}

void GpuGroundCover::makeRoom(QualityLevel level)
{
    const CoverRoom wanted = coverRoom(level);
    if (wanted.placed == room_.placed && wanted.listed == room_.listed)
    {
        return;
    }
    instances_ =
        createWritable(device_, wanted.placed * static_cast<std::uint32_t>(kInstanceBytes));
    lists_ =
        createWritable(device_, wanted.listed * static_cast<std::uint32_t>(sizeof(std::uint32_t)));
    room_ = wanted;
}

void GpuGroundCover::prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, const Frustum& frustum,
                             const CoverSettings& settings)
{
    settings_ = settings;
    makeRoom(settings.level);
    cover_.select(camera, frustum, settings, selection_);

    // Room in the lists for every instance looked at, whichever detail it turns out to need. More
    // than there is room for does not happen; if it did, the last batches would go without.
    std::array<std::uint32_t, kCoverKindCount> candidates{};
    std::uint32_t                              room = room_.listed;
    std::erase_if(selection_.batches, [&](const CoverBatch& batch) {
        const std::uint32_t needed = coverListed(batch);
        if (batch.firstTile + batch.tileCount > kMostTiles || needed > room)
        {
            return true;
        }
        room -= needed;
        candidates.at(static_cast<std::size_t>(batch.kind)) += coverCandidates(batch);
        return false;
    });
    draws_              = emptyDraws_;
    std::uint32_t first = 0;
    for (std::size_t k = 0; k < kCoverKindCount; ++k)
    {
        const auto          kind     = static_cast<CoverKind>(k);
        const std::uint32_t variants = coverRecipe(kind).variants;
        present_.at(k)               = candidates.at(k) > 0;
        for (std::uint32_t draw = 0; draw < variants * kDetails; ++draw)
        {
            draws_.at(drawSlot(kind, 0, 0) + draw).first_instance = first;
            first += candidates.at(k);
        }
        draws_.at(contactSlot(kind)).first_instance = first;
        first += candidates.at(k) * variants;
    }
    tiles_.upload(copy, std::as_bytes(std::span(selection_.tiles)));
    arguments_.upload(copy, std::as_bytes(std::span(draws_)));
}

}  // namespace StarshipSimulator
