#include "StarshipSimulator/render/GpuSettlements.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
#include <span>
#include <stdexcept>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/gpu_abi/ground_atlas.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/buildings.h"
#include "StarshipSimulator/core/procgen/facade_record.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/night_lights.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/town_mesh.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/texture.h"
#include "StarshipSimulator/render/upload.h"

namespace StarshipSimulator
{

GpuSettlements::GpuSettlements(SDL_GPUDevice* device, std::span<const SettlementMesh> meshes,
                               const Settlements& settlements)
  : buildings_(settlements.buildings.size())
{
    std::size_t               vertexCount = 0;
    std::size_t               indexCount  = 0;
    std::vector<FacadeRecord> facades;
    for (const SettlementMesh& m : meshes)
    {
        detailed_ = detailed_ || m.detailed;
        facades.insert(facades.end(), m.facades.begin(), m.facades.end());
        draws_.push_back({.origin     = m.origin,
                          .boundsMin  = m.boundsMin,
                          .boundsMax  = m.boundsMax,
                          .firstIndex = static_cast<std::uint32_t>(indexCount),
                          .indexCount = static_cast<std::uint32_t>(m.mesh.indices.size()),
                          .nearM      = m.nearM,
                          .farM       = m.farM,
                          .lodCentre  = m.lodCentre});
        vertexCount += m.mesh.vertices.size();
        indexCount += m.mesh.indices.size();
    }
    if (indexCount > 0)
    {
        vertices_ = createBufferFilledBy(
            device, SDL_GPU_BUFFERUSAGE_VERTEX,
            static_cast<std::uint32_t>(vertexCount * sizeof(Vertex)),
            [&](std::span<std::byte> target) {
                std::size_t   offset    = 0;
                std::uint32_t firstWall = 0;
                for (const SettlementMesh& m : meshes)
                {
                    // Each mesh numbers its walls from 0; here they are all in one buffer.
                    std::vector<Vertex> vertices = m.mesh.vertices;
                    for (Vertex& v : vertices)
                    {
                        if (m.detailed && (v.material & 0xFU) == town_material::kFacade)
                        {
                            v.material += firstWall << 4U;
                        }
                    }
                    firstWall += static_cast<std::uint32_t>(m.facades.size());
                    const auto bytes = std::as_bytes(std::span(vertices));
                    std::memcpy(target.subspan(offset).data(), bytes.data(), bytes.size());
                    offset += bytes.size();
                }
            });
        if (detailed_)
        {
            facades.resize(std::max<std::size_t>(facades.size(), 1));
            facades_ = createBufferWithData(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
                                            std::as_bytes(std::span(facades)));
        }
        indices_ = createBufferFilledBy(
            device, SDL_GPU_BUFFERUSAGE_INDEX,
            static_cast<std::uint32_t>(indexCount * sizeof(std::uint32_t)),
            [&](std::span<std::byte> target) {
                std::size_t offset      = 0;
                std::size_t firstVertex = 0;
                for (const SettlementMesh& m : meshes)
                {
                    std::vector<std::uint32_t> indices;
                    appendIndices(indices, m.mesh.indices, firstVertex);
                    const auto bytes = std::as_bytes(std::span(indices));
                    std::memcpy(target.subspan(offset).data(), bytes.data(), bytes.size());
                    offset += bytes.size();
                    firstVertex += m.mesh.vertices.size();
                }
            });
    }

    const std::vector<NightLight> lights = nightLights(settlements);
    if (!lights.empty())
    {
        lightCount_ = static_cast<std::uint32_t>(lights.size());
        lights_     = createBufferWithData(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
                                           std::as_bytes(std::span(lights)));
    }

    const gpu::GroundAtlas atlas = gpu::packGroundAtlas(settlements);
    atlas_   = createTexture(device, {.width   = atlas.width,
                                      .height  = atlas.height,
                                      .format  = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                      .pixels  = std::as_bytes(std::span(atlas.pixels)),
                                      .mipmaps = true});
    records_ = createBufferWithData(
        device,
        SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,
        std::as_bytes(std::span(atlas.records)));
    const SDL_GPUSamplerCreateInfo info{
        .min_filter     = SDL_GPU_FILTER_LINEAR,
        .mag_filter     = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode    = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .max_lod        = 1000.0F,
    };
    sampler_ = GpuSampler(device, SDL_CreateGPUSampler(device, &info));
    if (!sampler_.valid())
    {
        throw std::runtime_error(std::format("Cannot create a sampler: {}", SDL_GetError()));
    }
    memoryBytes_ = (vertexCount * sizeof(Vertex)) + (indexCount * sizeof(std::uint32_t)) +
                   (atlas.pixels.size() * 4 / 3) + (atlas.records.size() * sizeof(Vec4f)) +
                   (facades.size() * sizeof(FacadeRecord));
}

void GpuSettlements::forEachVisible(const Frustum& frustum, const Vec3d& camera, double range,
                                    double                                            zoom,
                                    const std::function<void(const SettlementDraw&)>& draw) const
{
    for (const SettlementDraw& d : draws_)
    {
        const Vec3d  low     = d.origin + Vec3d(d.boundsMin) - camera;
        const Vec3d  high    = d.origin + Vec3d(d.boundsMax) - camera;
        const Vec3d  nearest = glm::clamp(Vec3d(0.0), low, high);
        const double away =
            glm::length(d.origin + Vec3d(d.lodCentre) - camera) / std::max(zoom, 0.1);
        if (away >= d.nearM && away < d.farM && glm::length(nearest) <= range &&
            frustum.intersects(low, high))
        {
            draw(d);
        }
    }
}

}  // namespace StarshipSimulator
