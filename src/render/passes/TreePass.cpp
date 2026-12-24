#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_stdinc.h>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/procgen/tree_models.h"
#include "StarshipSimulator/core/procgen/trees.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/GpuLandscape.h"
#include "StarshipSimulator/render/GpuTrees.h"
#include "StarshipSimulator/render/RenderTargets.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/ShadowMap.h"
#include "StarshipSimulator/render/passes/habitat_passes.h"
#include "StarshipSimulator/render/pipeline.h"

namespace StarshipSimulator
{

namespace
{

constexpr std::array<SDL_GPUVertexBufferDescription, 2> kModelBuffers{{
    {.slot = 0, .pitch = sizeof(TreeVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX},
    {.slot = 1, .pitch = sizeof(TreeInstance), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE},
}};
constexpr std::array<SDL_GPUVertexAttribute, 9>         kModelAttributes{{
    {.location    = 0,
     .buffer_slot = 0,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
     .offset      = offsetof(TreeVertex, position)},
    {.location    = 1,
     .buffer_slot = 0,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
     .offset      = offsetof(TreeVertex, anchor)},
    {.location    = 2,
     .buffer_slot = 0,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM,
     .offset      = offsetof(TreeVertex, normal)},
    {.location    = 3,
     .buffer_slot = 0,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM,
     .offset      = offsetof(TreeVertex, across)},
    {.location    = 4,
     .buffer_slot = 0,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM,
     .offset      = offsetof(TreeVertex, along)},
    {.location    = 5,
     .buffer_slot = 0,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
     .offset      = offsetof(TreeVertex, uv)},
    {.location    = 6,
     .buffer_slot = 0,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM,
     .offset      = offsetof(TreeVertex, traits)},
    {.location    = 7,
     .buffer_slot = 1,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
     .offset      = offsetof(TreeInstance, position)},
    {.location    = 8,
     .buffer_slot = 1,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_UINT,
     .offset      = offsetof(TreeInstance, packed)},
}};

constexpr SDL_GPUVertexBufferDescription kCanopyBuffer{
    .slot = 0, .pitch = sizeof(TreeInstance), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE};
constexpr std::array<SDL_GPUVertexAttribute, 2> kCanopyAttributes{{
    {.location    = 0,
     .buffer_slot = 0,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
     .offset      = offsetof(TreeInstance, position)},
    {.location    = 1,
     .buffer_slot = 0,
     .format      = SDL_GPU_VERTEXELEMENTFORMAT_UINT,
     .offset      = offsetof(TreeInstance, packed)},
}};

int sampleCount(SDL_GPUSampleCount samples)
{
    switch (samples)
    {
        case SDL_GPU_SAMPLECOUNT_1:
            return 1;
        case SDL_GPU_SAMPLECOUNT_2:
            return 2;
        case SDL_GPU_SAMPLECOUNT_4:
            return 4;
        case SDL_GPU_SAMPLECOUNT_8:
            return 8;
    }
    return 1;
}

/// Binds the near trees' models, and their instances as `prepare` left them.
void bindModels(SDL_GPURenderPass* pass, const GpuTrees& trees)
{
    const std::array<SDL_GPUBufferBinding, 2> buffers{{
        {.buffer = trees.vertices(), .offset = 0},
        {.buffer = trees.instances(), .offset = 0},
    }};
    const SDL_GPUBufferBinding                indices{.buffer = trees.indices(), .offset = 0};
    SDL_BindGPUVertexBuffers(pass, 0, buffers.data(), static_cast<Uint32>(buffers.size()));
    SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
}

}  // namespace

TreePass::TreePass(SDL_GPUDevice* device, const ShaderLibrary& shaders, const SceneFormats& formats)
  : samples_(sampleCount(formats.samples))
{
    const GpuShader vertex             = shaders.load("tree.vert");
    const GpuShader bark               = shaders.load("tree_bark.frag");
    const GpuShader leaves             = shaders.load("tree_leaves.frag");
    const GpuShader canopyVertex       = shaders.load("canopy.vert");
    const GpuShader canopy             = shaders.load("canopy.frag");
    const GpuShader canopyShadowVertex = shaders.load("canopy_shadow.vert");
    const GpuShader canopyShadow       = shaders.load("canopy_shadow.frag");
    const GpuShader shadowVertex       = shaders.load("tree_shadow.vert");
    const GpuShader shadowLeaves       = shaders.load("tree_shadow.frag");
    const GpuShader shadowBark         = shaders.load("shadow.frag");

    PipelineDescription description = scenePipeline(formats);
    description.vertexShader        = vertex.get();
    description.fragmentShader      = bark.get();
    description.vertexBuffers       = kModelBuffers;
    description.vertexAttributes    = kModelAttributes;
    description.cull                = SDL_GPU_CULLMODE_BACK;
    description.depth               = DepthMode::TEST_WRITE;
    bark_                           = createPipeline(device, description, "tree bark");
    description.fragmentShader      = leaves.get();
    description.cull                = SDL_GPU_CULLMODE_NONE;  // a leaf has two sides
    leaves_                         = createPipeline(device, description, "tree leaves");

    PipelineDescription far = scenePipeline(formats);
    far.vertexShader        = canopyVertex.get();
    far.fragmentShader      = canopy.get();
    far.vertexBuffers       = std::span(&kCanopyBuffer, 1);
    far.vertexAttributes    = kCanopyAttributes;
    far.depth               = DepthMode::TEST_WRITE;
    canopy_                 = createPipeline(device, far, "tree canopy");

    description.vertexShader      = shadowVertex.get();
    description.fragmentShader    = shadowBark.get();
    description.colorFormat       = SDL_GPU_TEXTUREFORMAT_INVALID;
    description.depthFormat       = ShadowMap::kFormat;
    description.samples           = SDL_GPU_SAMPLECOUNT_1;
    description.cull              = SDL_GPU_CULLMODE_NONE;
    description.depth             = DepthMode::SHADOW_WRITE;
    description.depthBiasConstant = 2.0F;
    description.depthBiasSlope    = 2.0F;
    shadowBark_                   = createPipeline(device, description, "tree shadow");
    description.fragmentShader    = shadowLeaves.get();
    shadowLeaves_                 = createPipeline(device, description, "leaf shadow");
    description.vertexShader      = canopyShadowVertex.get();
    description.fragmentShader    = canopyShadow.get();
    description.vertexBuffers     = std::span(&kCanopyBuffer, 1);
    description.vertexAttributes  = kCanopyAttributes;
    shadowCanopy_                 = createPipeline(device, description, "canopy shadow");
}

DrawStats TreePass::draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                         const GpuTrees& trees, const GpuLandscape& landscape,
                         const HabitatFrame& view) const
{
    DrawStats                    stats;
    const gpu::TreeUniforms      uniforms = trees.uniforms(samples_);
    const gpu::LandscapeUniforms land     = landscape.uniforms();
    // Hills and clouds shade whole trees: the vertex shaders look them up.
    const std::array<SDL_GPUTextureSamplerBinding, 4> shade{{
        {.texture = landscape.heights(), .sampler = landscape.surfaceSampler()},
        {.texture = landscape.profile(), .sampler = landscape.profileSampler()},
        {.texture = landscape.arcByZ(), .sampler = landscape.profileSampler()},
        {.texture = view.cloudMap, .sampler = view.cloudSampler},
    }};
    const std::array<SDL_GPUTextureSamplerBinding, 2> samplers{{
        {.texture = view.shadowMap, .sampler = view.shadowSampler},
        {.texture = trees.leaves(), .sampler = trees.leafSampler()},
    }};
    const auto begin = [&](SDL_GPUGraphicsPipeline* pipeline) {
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUVertexSamplers(pass, 0, shade.data(), static_cast<Uint32>(shade.size()));
        SDL_PushGPUVertexUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
        SDL_PushGPUVertexUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
        SDL_PushGPUVertexUniformData(commands, 2, &land, sizeof(land));
        SDL_PushGPUVertexUniformData(commands, 3, &uniforms, sizeof(uniforms));
        SDL_PushGPUFragmentUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
        SDL_PushGPUFragmentUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    };

    if (!trees.near().empty())
    {
        for (const bool leaves : {false, true})
        {
            begin(leaves ? leaves_.get() : bark_.get());
            bindModels(pass, trees);
            SDL_BindGPUFragmentSamplers(pass, 0, samplers.data(), leaves ? 2 : 1);
            SDL_PushGPUFragmentUniformData(commands, 2, view.shadow, sizeof(gpu::ShadowUniforms));
            SDL_PushGPUFragmentUniformData(commands, 3, &uniforms, sizeof(uniforms));
            for (const TreeDraw& d : trees.near())
            {
                if (d.leaves != leaves)
                {
                    continue;
                }
                SDL_DrawGPUIndexedPrimitives(pass, d.indexCount, d.instanceCount, d.firstIndex,
                                             d.vertexOffset, d.firstInstance);
                stats.chunks += 1;
                stats.triangles += static_cast<std::uint64_t>(d.indexCount / 3) * d.instanceCount;
            }
        }
    }
    if (!trees.canopy().empty())
    {
        begin(canopy_.get());
        const SDL_GPUBufferBinding instances{.buffer = trees.canopyInstances(), .offset = 0};
        SDL_BindGPUVertexBuffers(pass, 0, &instances, 1);
        SDL_PushGPUFragmentUniformData(commands, 2, &uniforms, sizeof(uniforms));
        for (const CanopyDraw& d : trees.canopy())
        {
            // A strip's corners by gl_VertexIndex, as two triangles.
            SDL_DrawGPUPrimitives(pass, 6, d.instanceCount, 0, d.firstInstance);
            stats.chunks += 1;
            stats.triangles += static_cast<std::uint64_t>(d.instanceCount) * 2;
        }
    }
    return stats;
}

void TreePass::drawShadow(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                          const GpuTrees& trees, const TreeCasters& casters,
                          const gpu::FrameUniforms& light) const
{
    const gpu::HabitatUniforms         unused;
    const gpu::TreeUniforms            uniforms = trees.shadowUniforms(casters);
    const SDL_GPUTextureSamplerBinding atlas{.texture = trees.leaves(),
                                             .sampler = trees.leafSampler()};
    const auto                         begin = [&](SDL_GPUGraphicsPipeline* pipeline) {
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_PushGPUVertexUniformData(commands, 0, &light, sizeof(light));
        SDL_PushGPUVertexUniformData(commands, 1, &unused, sizeof(unused));
        SDL_PushGPUVertexUniformData(commands, 2, &uniforms, sizeof(uniforms));
    };
    if (!casters.models.empty())
    {
        for (const bool leaves : {false, true})
        {
            begin(leaves ? shadowLeaves_.get() : shadowBark_.get());
            bindModels(pass, trees);
            if (leaves)
            {
                SDL_BindGPUFragmentSamplers(pass, 0, &atlas, 1);
            }
            for (const TreeDraw& d : casters.models)
            {
                if (d.leaves == leaves)
                {
                    SDL_DrawGPUIndexedPrimitives(pass, d.indexCount, d.instanceCount, d.firstIndex,
                                                 d.vertexOffset, d.firstInstance);
                }
            }
        }
    }
    if (!casters.canopy.empty())
    {
        begin(shadowCanopy_.get());
        const SDL_GPUBufferBinding instances{.buffer = trees.canopyInstances(), .offset = 0};
        SDL_BindGPUVertexBuffers(pass, 0, &instances, 1);
        for (const CanopyDraw& d : casters.canopy)
        {
            SDL_DrawGPUPrimitives(pass, 6, d.instanceCount, 0, d.firstInstance);
        }
    }
}

}  // namespace StarshipSimulator
