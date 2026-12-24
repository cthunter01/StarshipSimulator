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
    description.meshVertices = true;
    {
        const GpuShader vertex   = shaders.load("plant.vert");
        description.vertexShader = vertex.get();
        plants_                  = createPipeline(device, description, "plant");
    }
    const GpuShader vertex     = shaders.load("stone.vert");
    const GpuShader fragment   = shaders.load("stone.frag");
    description.vertexShader   = vertex.get();
    description.fragmentShader = fragment.get();
    description.cull           = SDL_GPU_CULLMODE_BACK;
    stones_                    = createPipeline(device, description, "stone");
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
    const SDL_GPUBufferBinding          vertices{.buffer = cover.vertices(), .offset = 0};
    const SDL_GPUBufferBinding          indices{.buffer = cover.indices(), .offset = 0};
    SDL_PushGPUVertexUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_PushGPUVertexUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    SDL_PushGPUVertexUniformData(commands, 2, &landscape.uniforms(),
                                 sizeof(gpu::LandscapeUniforms));
    SDL_PushGPUFragmentUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_PushGPUFragmentUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    SDL_PushGPUFragmentUniformData(commands, 2, view.shadow, sizeof(gpu::ShadowUniforms));

    const GroundCover&       land     = cover.cover();
    const CoverSettings&     settings = cover.settings();
    SDL_GPUGraphicsPipeline* bound    = nullptr;
    for (const CoverBatch& batch : cover.batches())
    {
        const bool               grass    = batch.kind == CoverKind::GRASS;
        SDL_GPUGraphicsPipeline* pipeline = grass                 ? grass_.get()
                                            : isStone(batch.kind) ? stones_.get()
                                                                  : plants_.get();
        if (pipeline != bound)
        {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            if (!grass)
            {
                SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
            }
            SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            SDL_BindGPUVertexSamplers(pass, 0, maps.data(), static_cast<Uint32>(maps.size()));
            SDL_BindGPUVertexStorageBuffers(pass, 0, buffers.data(),
                                            static_cast<Uint32>(buffers.size()));
            SDL_BindGPUFragmentSamplers(pass, 0, &shadow, 1);
            bound = pipeline;
        }
        const CoverRecipe& recipe = coverRecipe(batch.kind);
        const CoverTiling& tiling = land.tiling(recipe.coarse);
        for (std::uint32_t variant = 0; variant < recipe.variants; ++variant)
        {
            // The kind's instances take turns with its meshes.
            const std::uint32_t perTile =
                (batch.instancesPerTile + recipe.variants - 1 - variant) / recipe.variants;
            if (perTile == 0)
            {
                continue;
            }
            const gpu::CoverUniforms uniforms{
                .tile = Vec4f(Vec4d(tiling.roundM, tiling.alongM, perTile, batch.firstTile)),
                .thin = Vec4f(Vec4d(land.fullTile(batch.kind), recipe.fullOutToM, recipe.thinPower,
                                    recipe.reachM)),
                .variant =
                    Vec4f(Vec4d(variant, recipe.variants, static_cast<std::uint32_t>(batch.kind),
                                std::min(settings.density, 1.0))),
                .wind  = Vec4f(kWindWay, static_cast<float>(settings.windMS), 0.0F),
                .extra = Vec4f(static_cast<float>(bladeSegments(batch.detail)),
                               land.hasShorePath() ? 1.0F : 0.0F, 0.0F, 0.0F)};
            SDL_PushGPUVertexUniformData(commands, 3, &uniforms, sizeof(uniforms));
            const GpuGroundCover::MeshRange& mesh = cover.mesh(batch.kind, variant, batch.detail);
            const std::uint32_t              instances = perTile * batch.tileCount;
            SDL_DrawGPUIndexedPrimitives(pass, mesh.indexCount, instances, mesh.firstIndex,
                                         mesh.vertexOffset, 0);
            stats.chunks += 1;
            stats.triangles += static_cast<std::uint64_t>(mesh.indexCount / 3) * instances;
        }
    }
    return stats;
}

}  // namespace StarshipSimulator
