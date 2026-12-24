#include "StarshipSimulator/render/passes/cover_passes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_stdinc.h>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/cover_meshes.h"
#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/render/GpuGroundCover.h"
#include "StarshipSimulator/render/GpuLandscape.h"
#include "StarshipSimulator/render/GpuSettlements.h"
#include "StarshipSimulator/render/RenderTargets.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/passes/habitat_passes.h"
#include "StarshipSimulator/render/pipeline.h"

namespace StarshipSimulator
{

namespace
{

/// The breeze blows mostly along the axis, as the clouds drift, and a little round it.
constexpr Vec2f kWindWay(0.45F, 0.893F);

bool isStone(CoverKind kind)
{
    return kind == CoverKind::GRAVEL || kind == CoverKind::COBBLES || kind == CoverKind::BOULDERS ||
           kind == CoverKind::DRIFTWOOD;
}

/// What all the cover's shaders read: the maps of the land, the tiles, the light.
void bindCommon(SDL_GPURenderPass* pass, const GpuGroundCover& cover, const GpuLandscape& landscape,
                const GpuSettlements& settlements, const HabitatFrame& view)
{
    const std::array<SDL_GPUTextureSamplerBinding, 7> maps{{
        {.texture = landscape.heights(), .sampler = landscape.surfaceSampler()},
        {.texture = landscape.profile(), .sampler = landscape.profileSampler()},
        {.texture = landscape.cover(), .sampler = landscape.surfaceSampler()},
        {.texture = landscape.shore(), .sampler = landscape.surfaceSampler()},
        {.texture = landscape.arcByZ(), .sampler = landscape.profileSampler()},
        {.texture = view.cloudMap, .sampler = view.cloudSampler},
        {.texture = settlements.groundAtlas(), .sampler = settlements.groundSampler()},
    }};
    const SDL_GPUTextureSamplerBinding                shadow{.texture = view.shadowMap,
                                                             .sampler = view.shadowSampler};
    const std::array<SDL_GPUBuffer*, 2> buffers{cover.tiles(), settlements.groundMaps()};
    SDL_BindGPUVertexSamplers(pass, 0, maps.data(), static_cast<Uint32>(maps.size()));
    SDL_BindGPUVertexStorageBuffers(pass, 0, buffers.data(), static_cast<Uint32>(buffers.size()));
    SDL_BindGPUFragmentSamplers(pass, 0, &shadow, 1);
}

void pushCommon(SDL_GPUCommandBuffer* commands, const GpuLandscape& landscape,
                const HabitatFrame& view)
{
    SDL_PushGPUVertexUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_PushGPUVertexUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    SDL_PushGPUVertexUniformData(commands, 2, &landscape.uniforms(),
                                 sizeof(gpu::LandscapeUniforms));
    SDL_PushGPUFragmentUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_PushGPUFragmentUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    SDL_PushGPUFragmentUniformData(commands, 2, view.shadow, sizeof(gpu::ShadowUniforms));
}

/// Pushes what one draw of a batch needs, for one of its kind's meshes: the kind's instances take
/// turns with them. Returns how many instances to draw.
std::uint32_t pushBatch(SDL_GPUCommandBuffer* commands, const GpuGroundCover& cover,
                        const CoverBatch& batch, std::uint32_t variant)
{
    const CoverRecipe&  recipe = coverRecipe(batch.kind);
    const CoverTiling&  tiling = cover.cover().tiling(recipe.coarse);
    const std::uint32_t perTile =
        (batch.instancesPerTile + recipe.variants - 1 - variant) / recipe.variants;
    const gpu::CoverUniforms uniforms{
        .tile = Vec4f(Vec4d(tiling.roundM, tiling.alongM, perTile, batch.firstTile)),
        .thin = Vec4f(Vec4d(cover.cover().fullTile(batch.kind), recipe.fullOutToM, recipe.thinPower,
                            recipe.reachM)),
        .variant = Vec4f(Vec4d(variant, recipe.variants, static_cast<std::uint32_t>(batch.kind),
                               std::min(cover.settings().density, 1.0))),
        .wind    = Vec4f(kWindWay, static_cast<float>(cover.settings().windMS), 0.0F),
        .extra   = Vec4f(static_cast<float>(bladeSegments(batch.detail)),
                         cover.cover().hasShorePath() ? 1.0F : 0.0F, 0.0F, 0.0F)};
    SDL_PushGPUVertexUniformData(commands, 3, &uniforms, sizeof(uniforms));
    return perTile * batch.tileCount;
}

}  // namespace

CoverPass::CoverPass(SDL_GPUDevice* device, const ShaderLibrary& shaders,
                     const SceneFormats& formats)
{
    const GpuShader     leaf        = shaders.load("leaf.frag");
    PipelineDescription description = scenePipeline(formats);
    description.depth               = DepthMode::TEST_WRITE;
    {
        const GpuShader vertex     = shaders.load("grass.vert");
        description.vertexShader   = vertex.get();
        description.fragmentShader = leaf.get();
        grass_                     = createPipeline(device, description, "grass");
    }
    {
        const SDL_GPUVertexBufferDescription buffer{
            .slot = 0, .pitch = sizeof(PlantVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX};
        const std::array<SDL_GPUVertexAttribute, 5> attributes{{
            {.location = 0,
             .format   = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
             .offset   = offsetof(PlantVertex, centre)},
            {.location = 1,
             .format   = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
             .offset   = offsetof(PlantVertex, offset)},
            {.location = 2,
             .format   = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
             .offset   = offsetof(PlantVertex, normal)},
            {.location = 3,
             .format   = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
             .offset   = offsetof(PlantVertex, uv)},
            {.location = 4,
             .format   = SDL_GPU_VERTEXELEMENTFORMAT_UINT,
             .offset   = offsetof(PlantVertex, material)},
        }};
        PipelineDescription                         plant  = description;
        const GpuShader                             vertex = shaders.load("plant.vert");
        plant.vertexShader                                 = vertex.get();
        plant.vertexBuffers                                = std::span(&buffer, 1);
        plant.vertexAttributes                             = attributes;
        plants_                                            = createPipeline(device, plant, "plant");
    }
    {
        const GpuShader vertex     = shaders.load("stone.vert");
        const GpuShader fragment   = shaders.load("stone.frag");
        description.meshVertices   = true;
        description.vertexShader   = vertex.get();
        description.fragmentShader = fragment.get();
        description.cull           = SDL_GPU_CULLMODE_BACK;
        stones_                    = createPipeline(device, description, "stone");
    }
    const GpuShader vertex     = shaders.load("contact.vert");
    const GpuShader fragment   = shaders.load("contact.frag");
    description.meshVertices   = false;
    description.vertexShader   = vertex.get();
    description.fragmentShader = fragment.get();
    description.cull           = SDL_GPU_CULLMODE_NONE;
    description.depth          = DepthMode::TEST_ONLY;
    description.blend          = BlendMode::MULTIPLY;
    contacts_                  = createPipeline(device, description, "contact shadow");
}

DrawStats CoverPass::draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                          const GpuGroundCover& cover, const GpuLandscape& landscape,
                          const GpuSettlements& settlements, const HabitatFrame& view) const
{
    DrawStats stats;
    if (cover.batches().empty())
    {
        return stats;
    }
    pushCommon(commands, landscape, view);
    const SDL_GPUBufferBinding indices{.buffer = cover.indices(), .offset = 0};
    SDL_GPUGraphicsPipeline*   bound = nullptr;
    for (const CoverBatch& batch : cover.batches())
    {
        const bool               stone    = isStone(batch.kind);
        SDL_GPUGraphicsPipeline* pipeline = batch.kind == CoverKind::GRASS ? grass_.get()
                                            : stone                        ? stones_.get()
                                                                           : plants_.get();
        if (pipeline != bound)
        {
            const SDL_GPUBufferBinding vertices{
                .buffer = stone ? cover.stoneVertices() : cover.plantVertices(), .offset = 0};
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
            SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            bindCommon(pass, cover, landscape, settlements, view);
            bound = pipeline;
        }
        for (std::uint32_t variant = 0; variant < coverRecipe(batch.kind).variants; ++variant)
        {
            const GpuGroundCover::MeshRange& mesh = cover.mesh(batch.kind, variant, batch.detail);
            const std::uint32_t              instances = pushBatch(commands, cover, batch, variant);
            if (instances == 0)
            {
                continue;
            }
            SDL_DrawGPUIndexedPrimitives(pass, mesh.indexCount, instances, mesh.firstIndex,
                                         mesh.vertexOffset, 0);
            stats.chunks += 1;
            stats.triangles += static_cast<std::uint64_t>(mesh.indexCount / 3) * instances;
        }
    }
    return stats;
}

void CoverPass::drawContacts(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                             const GpuGroundCover& cover, const GpuLandscape& landscape,
                             const GpuSettlements& settlements, const HabitatFrame& view) const
{
    constexpr Uint32 kCorners = 6;
    bool             bound    = false;
    for (const CoverBatch& batch : cover.batches())
    {
        if (!isStone(batch.kind) || batch.kind == CoverKind::GRAVEL)
        {
            continue;
        }
        if (!bound)
        {
            pushCommon(commands, landscape, view);
            SDL_BindGPUGraphicsPipeline(pass, contacts_.get());
            bindCommon(pass, cover, landscape, settlements, view);
            bound = true;
        }
        for (std::uint32_t variant = 0; variant < coverRecipe(batch.kind).variants; ++variant)
        {
            const std::uint32_t instances = pushBatch(commands, cover, batch, variant);
            if (instances > 0)
            {
                SDL_DrawGPUPrimitives(pass, kCorners, instances, 0, 0);
            }
        }
    }
}

}  // namespace StarshipSimulator
