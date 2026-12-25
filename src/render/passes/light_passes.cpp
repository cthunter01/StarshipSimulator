#include "StarshipSimulator/render/passes/light_passes.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string_view>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_stdinc.h>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/GpuLandscape.h"
#include "StarshipSimulator/render/RenderTargets.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/ShadowMap.h"
#include "StarshipSimulator/render/passes/habitat_passes.h"
#include "StarshipSimulator/render/pipeline.h"

namespace StarshipSimulator
{

namespace
{

constexpr SDL_GPUTextureFormat kDistanceFormat  = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
constexpr SDL_GPUTextureFormat kOcclusionFormat = SDL_GPU_TEXTUREFORMAT_R8_UNORM;

// How far away things still shade each other, and between which distances that fades out: beyond,
// a house is a few pixels and there is more haze than shade.
constexpr float kReachM    = 12.0F;
constexpr float kFadeFromM = 900.0F;
constexpr float kFadeToM   = 2200.0F;

/// Must match the block "HillShadow" in shaders/hill_shadow.frag and hill_reach.frag.
struct alignas(16) HillShadowUniforms
{
    // x: the beam, y: the radius stored as 1, z: a texel's size on the floor (m; for the reach)
    Vec4f params{0.0F};
};

/// Must match the block "Occlusion" in shaders/ao.frag.
struct alignas(16) OcclusionUniforms
{
    Vec4f params{0.0F};  // x: strength, y: reach, z, w: fades out between
};

GpuTexture createPicture(SDL_GPUDevice* device, SDL_GPUTextureFormat format, std::uint32_t width,
                         std::uint32_t height)
{
    const SDL_GPUTextureCreateInfo info{
        .type                 = SDL_GPU_TEXTURETYPE_2D,
        .format               = format,
        .usage                = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width                = width,
        .height               = height,
        .layer_count_or_depth = 1,
        .num_levels           = 1,
        .sample_count         = SDL_GPU_SAMPLECOUNT_1,
    };
    return {device, SDL_CreateGPUTexture(device, &info)};
}

}  // namespace

HillShadowPass::HillShadowPass(SDL_GPUDevice* device, const ShaderLibrary& shaders)
{
    const GpuShader     vertex   = shaders.load("fullscreen.vert");
    const GpuShader     fragment = shaders.load("hill_shadow.frag");
    PipelineDescription description;
    description.vertexShader   = vertex.get();
    description.fragmentShader = fragment.get();
    description.depth          = DepthMode::ALWAYS_WRITE;
    description.depthFormat    = ShadowMap::kFormat;
    pipeline_                  = createPipeline(device, description, "hill shadow");
    const GpuShader reach      = shaders.load("hill_reach.frag");
    description.fragmentShader = reach.get();
    reach_                     = createPipeline(device, description, "hill reach");
}

void HillShadowPass::draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                          const GpuLandscape& landscape, const gpu::HabitatUniforms& habitat,
                          int beam) const
{
    drawWith(commands, pass, pipeline_, landscape, habitat,
             Vec4f(static_cast<float>(beam), 2.0F * habitat.shape.x, 0.0F, 0.0F));
}

void HillShadowPass::drawReach(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                               const GpuLandscape& landscape, const gpu::HabitatUniforms& habitat,
                               int beam, std::uint32_t across) const
{
    const Vec4f& extent = landscape.uniforms().extent;  // the range of z in x and y
    const float  round  = 2.0F * static_cast<float>(kPi) * habitat.shape.x;
    const float  texelM = std::max(round, extent.y - extent.x) / static_cast<float>(across);
    drawWith(commands, pass, reach_, landscape, habitat,
             Vec4f(static_cast<float>(beam), 0.0F, texelM, 0.0F));
}

void HillShadowPass::drawWith(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                              const GpuGraphicsPipeline& pipeline, const GpuLandscape& landscape,
                              const gpu::HabitatUniforms& habitat, const Vec4f& params)
{
    const gpu::FrameUniforms                          unused;
    const HillShadowUniforms                          uniforms{.params = params};
    const std::array<SDL_GPUTextureSamplerBinding, 3> samplers{{
        {.texture = landscape.heights(), .sampler = landscape.surfaceSampler()},
        {.texture = landscape.profile(), .sampler = landscape.profileSampler()},
        {.texture = landscape.arcByZ(), .sampler = landscape.profileSampler()},
    }};
    SDL_BindGPUGraphicsPipeline(pass, pipeline.get());
    SDL_BindGPUFragmentSamplers(pass, 0, samplers.data(), static_cast<Uint32>(samplers.size()));
    SDL_PushGPUFragmentUniformData(commands, 0, &unused, sizeof(unused));
    SDL_PushGPUFragmentUniformData(commands, 1, &habitat, sizeof(habitat));
    SDL_PushGPUFragmentUniformData(commands, 2, &landscape.uniforms(),
                                   sizeof(gpu::LandscapeUniforms));
    SDL_PushGPUFragmentUniformData(commands, 3, &uniforms, sizeof(uniforms));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
}

ShadowBoundsPass::ShadowBoundsPass(SDL_GPUDevice* device, const ShaderLibrary& shaders)
{
    const GpuShader     vertex   = shaders.load("fullscreen.vert");
    const GpuShader     fragment = shaders.load("shadow_bounds.frag");
    PipelineDescription description;
    description.vertexShader   = vertex.get();
    description.fragmentShader = fragment.get();
    description.depth          = DepthMode::ALWAYS_WRITE;
    description.depthFormat    = ShadowMap::kFormat;
    pipeline_                  = createPipeline(device, description, "shadow bounds");
}

void ShadowBoundsPass::draw(SDL_GPUCommandBuffer* commands, const ShadowMap& maps,
                            std::uint32_t cascades) const
{
    const auto                         tile = static_cast<int>(maps.boundsTile());
    const auto                         wide = static_cast<int>(cascades) * tile;
    const auto                         half = static_cast<int>(gpu::kShadowCascades) * tile;
    const SDL_GPUTextureSamplerBinding source{.texture = maps.texture(), .sampler = maps.sampler()};
    SDL_GPURenderPass*                 pass = maps.beginBounds(commands);
    SDL_BindGPUGraphicsPipeline(pass, pipeline_.get());
    SDL_BindGPUFragmentSamplers(pass, 0, &source, 1);
    for (const int left : {0, half})  // the nearest depths, and the farthest
    {
        const SDL_Rect tiles{.x = left, .y = 0, .w = wide, .h = tile};
        SDL_SetGPUScissor(pass, &tiles);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
    maps.placeBounds(commands);
}

AmbientOcclusionPass::AmbientOcclusionPass(SDL_GPUDevice* device, const ShaderLibrary& shaders,
                                           const SceneFormats& formats)
  : device_(device)
{
    const GpuShader vertex = shaders.load("fullscreen.vert");
    const auto      make   = [&](std::string_view name, SDL_GPUTextureFormat format) {
        const GpuShader     fragment = shaders.load(name);
        PipelineDescription description;
        description.vertexShader   = vertex.get();
        description.fragmentShader = fragment.get();
        description.colorFormat    = format;
        return createPipeline(device, description, name);
    };
    distancePipeline_ = make("ao_distance.frag", kDistanceFormat);
    searchPipeline_   = make("ao.frag", kOcclusionFormat);
    blurPipeline_     = make("ao_blur.frag", kOcclusionFormat);

    const GpuShader     fragment    = shaders.load("ao_apply.frag");
    PipelineDescription description = scenePipeline(formats);
    description.vertexShader        = vertex.get();
    description.fragmentShader      = fragment.get();
    description.blend               = BlendMode::MULTIPLY;
    applyPipeline_                  = createPipeline(device, description, "ambient occlusion");

    const SDL_GPUSamplerCreateInfo info{
        .min_filter     = SDL_GPU_FILTER_NEAREST,
        .mag_filter     = SDL_GPU_FILTER_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    nearest_ = GpuSampler(device, SDL_CreateGPUSampler(device, &info));
    if (!nearest_.valid())
    {
        throw std::runtime_error(std::format("Cannot create a sampler: {}", SDL_GetError()));
    }
}

bool AmbientOcclusionPass::resize(std::uint32_t width, std::uint32_t height)
{
    if (width != width_ || height != height_)
    {
        distances_ = createPicture(device_, kDistanceFormat, width, height);
        rough_     = createPicture(device_, kOcclusionFormat, width, height);
        occlusion_ = createPicture(device_, kOcclusionFormat, width, height);
        width_     = width;
        height_    = height;
    }
    return distances_.valid() && rough_.valid() && occlusion_.valid();
}

void AmbientOcclusionPass::drawInto(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target,
                                    const GpuGraphicsPipeline& pipeline, SDL_GPUTexture* first,
                                    const SDL_GPUTextureSamplerBinding* second) const
{
    const SDL_GPUColorTargetInfo color{
        .texture  = target,
        .load_op  = SDL_GPU_LOADOP_DONT_CARE,  // every pixel is written
        .store_op = SDL_GPU_STOREOP_STORE,
        .cycle    = true,
    };
    const SDL_GPUTextureSamplerBinding source{.texture = first, .sampler = nearest_.get()};
    SDL_GPURenderPass*                 pass = SDL_BeginGPURenderPass(commands, &color, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, pipeline.get());
    SDL_BindGPUFragmentSamplers(pass, 0, &source, 1);
    if (second != nullptr)
    {
        SDL_BindGPUFragmentSamplers(pass, 1, second, 1);
    }
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

bool AmbientOcclusionPass::prepare(SDL_GPUCommandBuffer* commands, const HabitatFrame& view,
                                   std::uint32_t width, std::uint32_t height, float strength)
{
    if (!resize(std::max(width / 2, 1U), std::max(height / 2, 1U)))
    {
        return false;
    }
    const OcclusionUniforms uniforms{.params = Vec4f(strength, kReachM, kFadeFromM, kFadeToM)};
    SDL_PushGPUFragmentUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_PushGPUFragmentUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    SDL_PushGPUFragmentUniformData(commands, 2, view.shadow, sizeof(gpu::ShadowUniforms));
    SDL_PushGPUFragmentUniformData(commands, 3, &uniforms, sizeof(uniforms));
    const SDL_GPUTextureSamplerBinding shadows{.texture = view.shadowMap,
                                               .sampler = view.shadowSampler};
    const SDL_GPUTextureSamplerBinding rough{.texture = rough_.get(), .sampler = nearest_.get()};
    drawInto(commands, distances_.get(), distancePipeline_, view.solid, nullptr);
    drawInto(commands, rough_.get(), searchPipeline_, distances_.get(), &shadows);
    drawInto(commands, occlusion_.get(), blurPipeline_, distances_.get(), &rough);
    return true;
}

void AmbientOcclusionPass::apply(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                                 const HabitatFrame& view) const
{
    const std::array<SDL_GPUTextureSamplerBinding, 3> samplers{{
        {.texture = distances_.get(), .sampler = nearest_.get()},
        {.texture = occlusion_.get(), .sampler = nearest_.get()},
        {.texture = view.solid, .sampler = nearest_.get()},
    }};
    SDL_PushGPUFragmentUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_BindGPUGraphicsPipeline(pass, applyPipeline_.get());
    SDL_BindGPUFragmentSamplers(pass, 0, samplers.data(), static_cast<Uint32>(samplers.size()));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
}

}  // namespace StarshipSimulator
