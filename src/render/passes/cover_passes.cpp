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
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/render/GpuGroundCover.h"
#include "StarshipSimulator/render/GpuHandle.h"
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
constexpr Vec2d kWindWay(0.45, 0.893);  // as WIND_WAY in cover_draw.glsl

constexpr double kNever = 1e6;  // m

constexpr std::uint32_t kGroup = 64;  // cover.comp's local size

/// What a draw of the cover reads: the frame and the light, and what has been placed.
void bindCommon(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                SDL_GPUGraphicsPipeline* pipeline, const GpuGroundCover& cover,
                const HabitatFrame& view)
{
    const std::array<SDL_GPUBuffer*, 2> buffers{cover.instances(), cover.lists()};
    const SDL_GPUTextureSamplerBinding  shadow{.texture = view.shadowMap,
                                               .sampler = view.shadowSampler};
    const SDL_GPUBufferBinding          indices{.buffer = cover.indices(), .offset = 0};
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUVertexStorageBuffers(pass, 0, buffers.data(), static_cast<Uint32>(buffers.size()));
    SDL_BindGPUFragmentSamplers(pass, 0, &shadow, 1);
    SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_PushGPUVertexUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_PushGPUVertexUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    SDL_PushGPUFragmentUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_PushGPUFragmentUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    SDL_PushGPUFragmentUniformData(commands, 2, view.shadow, sizeof(gpu::ShadowUniforms));
}

void drawSlot(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, const GpuGroundCover& cover,
              std::uint32_t slot, CoverKind kind, std::uint32_t variant, std::uint32_t detail)
{
    const gpu::CoverDrawUniforms uniforms{
        .what = Vec4f(Vec4d(static_cast<std::uint32_t>(kind), variant, bladeSegments(detail),
                            coverRecipe(kind, cover.settings().level).reachM))};
    SDL_PushGPUVertexUniformData(commands, 2, &uniforms, sizeof(uniforms));
    SDL_DrawGPUIndexedPrimitivesIndirect(
        pass, cover.arguments(),
        slot * static_cast<Uint32>(sizeof(SDL_GPUIndexedIndirectDrawCommand)), 1);
}

/// Stones whose shade on the ground shows: not gravel.
bool hasContact(CoverKind kind)
{
    return isStone(kind) && kind != CoverKind::GRAVEL;
}

}  // namespace

CoverPass::CoverPass(SDL_GPUDevice* device, const ShaderLibrary& shaders,
                     const SceneFormats& formats)
  : place_(shaders.loadCompute("cover.comp"))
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

void CoverPass::place(SDL_GPUCommandBuffer* commands, const GpuGroundCover& cover,
                      const GpuLandscape& landscape, const GpuSettlements& settlements,
                      const HabitatFrame& view) const
{
    if (cover.batches().empty())
    {
        return;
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
    const std::array<SDL_GPUBuffer*, 2> buffers{cover.tiles(), settlements.groundMaps()};
    // The draw arguments hold what prepare() has just uploaded; the others start afresh.
    const std::array<SDL_GPUStorageBufferReadWriteBinding, 3> written{{
        {.buffer = cover.arguments(), .cycle = false},
        {.buffer = cover.instances(), .cycle = true},
        {.buffer = cover.lists(), .cycle = true},
    }};
    SDL_PushGPUComputeUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_PushGPUComputeUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    SDL_PushGPUComputeUniformData(commands, 2, &landscape.uniforms(),
                                  sizeof(gpu::LandscapeUniforms));
    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(commands, nullptr, 0, written.data(),
                                                       static_cast<Uint32>(written.size()));
    SDL_BindGPUComputePipeline(pass, place_.get());
    SDL_BindGPUComputeSamplers(pass, 0, maps.data(), static_cast<Uint32>(maps.size()));
    SDL_BindGPUComputeStorageBuffers(pass, 0, buffers.data(), static_cast<Uint32>(buffers.size()));
    for (const CoverBatch& batch : cover.batches())
    {
        const QualityLevel       level  = cover.settings().level;
        const CoverRecipe&       recipe = coverRecipe(batch.kind, level);
        const CoverTiling&       tiling = cover.cover().tiling(recipe.coarse);
        const std::uint32_t      count  = batch.instancesPerTile * batch.tileCount;
        const gpu::CoverUniforms uniforms{
            .tile =
                Vec4f(Vec4d(tiling.roundM, tiling.alongM, batch.instancesPerTile, batch.firstTile)),
            .thin = Vec4f(Vec4d(cover.cover().fullTile(batch.kind, level), recipe.fullOutToM,
                                recipe.thinPower, recipe.reachM)),
            .kind = Vec4f(Vec4d(static_cast<std::uint32_t>(batch.kind), recipe.variants,
                                std::min(cover.settings().density, 1.0),
                                cover.cover().hasShorePath() ? 1.0 : 0.0)),
            .mesh =
                // A level that is never drawn begins out of reach.
            Vec4f(Vec4d(coverDetails(batch.kind, level) > 1 ? recipe.detailEndM[0] : kNever,
                        coverDetails(batch.kind, level) > 2 ? recipe.detailEndM[1] : kNever,
                        GpuGroundCover::drawSlot(batch.kind, 0, 0),
                        hasContact(batch.kind) ? GpuGroundCover::contactSlot(batch.kind) : 0U)),
            .wind = Vec4f(Vec4d(kWindWay.x, kWindWay.y, cover.settings().windMS, count))};
        SDL_PushGPUComputeUniformData(commands, 3, &uniforms, sizeof(uniforms));
        SDL_DispatchGPUCompute(pass, (count + kGroup - 1) / kGroup, 1, 1);
    }
    SDL_EndGPUComputePass(pass);
}

DrawStats CoverPass::draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                          const GpuGroundCover& cover, const HabitatFrame& view) const
{
    return drawKinds(commands, pass, cover, view, false);
}

/// The kinds whose shade on the ground is drawn too (hasContact), or all the others.
DrawStats CoverPass::drawKinds(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                               const GpuGroundCover& cover, const HabitatFrame& view,
                               bool withShade) const
{
    DrawStats                      stats;  // how many triangles there are, only the GPU knows
    SDL_GPUGraphicsPipeline const* bound = nullptr;
    for (std::size_t k = 0; k < kCoverKindCount; ++k)
    {
        const auto kind = static_cast<CoverKind>(k);
        if (hasContact(kind) != withShade || !cover.mayDraw(kind))
        {
            continue;
        }
        const bool               stone    = isStone(kind);
        SDL_GPUGraphicsPipeline* pipeline = kind == CoverKind::GRASS ? grass_.get()
                                            : stone                  ? stones_.get()
                                                                     : plants_.get();
        if (pipeline != bound)
        {
            bindCommon(commands, pass, pipeline, cover, view);
            if (kind != CoverKind::GRASS)
            {
                const SDL_GPUBufferBinding vertices{
                    .buffer = stone ? cover.stoneVertices() : cover.plantVertices(), .offset = 0};
                SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
            }
            bound = pipeline;
        }
        for (std::uint32_t variant = 0; variant < coverRecipe(kind).variants; ++variant)
        {
            for (std::uint32_t detail = 0; detail < coverDetails(kind, cover.settings().level);
                 ++detail)
            {
                drawSlot(commands, pass, cover, GpuGroundCover::drawSlot(kind, variant, detail),
                         kind, variant, detail);
                stats.chunks += 1;
            }
        }
    }
    return stats;
}

DrawStats CoverPass::drawStones(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                                const GpuGroundCover& cover, const HabitatFrame& view) const
{
    bool bound = false;
    for (std::size_t k = 0; k < kCoverKindCount; ++k)
    {
        const auto kind = static_cast<CoverKind>(k);
        if (!hasContact(kind) || !cover.mayDraw(kind))
        {
            continue;
        }
        if (!bound)
        {
            bindCommon(commands, pass, contacts_.get(), cover, view);
            bound = true;
        }
        drawSlot(commands, pass, cover, GpuGroundCover::contactSlot(kind), kind, 0, 0);
    }
    return drawKinds(commands, pass, cover, view, true);
}

}  // namespace StarshipSimulator
